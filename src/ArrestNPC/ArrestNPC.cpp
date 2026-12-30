// ============================================================================
// ArrestNPC.asi (v2.0.4) — GTA VI v1.0.2.1 (PE TimeDateStamp 1794606036)
//   - Intercepts wanted / standoff non-firearm NPCs: wakes downed suspects,
//     aligns facing/spacing, runs native paired cuffing (Task 0x89 / CTaskArrestPed
//     with C4A redirects), clears wanted state, and escorts suspects to own,
//     nearby, or backup police cruisers.
//   - Suspends cleanly during missions/cutscenes/protagonist swaps (MissionGuard).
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
#include "../common/ArrestCoordination.h"
#include "../common/MissionGuard.h"
#include "../common/NpcWantedReport.h"
#include "../common/EntityScriptGuard.h"
#include "../common/PeoSettingsCoord.h"
#include "../common/SafeEntityRelease.h"

// ============================================================================
// Compile-time JOAAT Hash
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
static constexpr uint32_t  EXPECTED_PE_TIMESTAMP = 1794606036u;

static constexpr uintptr_t RVA_PED_POOL          = 0x0ABB6918;
static constexpr uintptr_t RVA_C4A_POOL          = 0x099AB248;
static constexpr uintptr_t RVA_PED_ECS_MGR       = 0x0AB56E30;
static constexpr uintptr_t RVA_RESOLVE_ENTITY    = 0x0526E340;
static constexpr uintptr_t RVA_BUILD_ENTITY_REF  = 0x0512AEA0; // mode=2
static constexpr uintptr_t RVA_GET_PED_LAW_COMP  = 0x04E59150;
static constexpr uintptr_t RVA_GET_CUFF_COMP     = 0x04EDA820;
static constexpr uintptr_t RVA_GET_PED_FLAGS_COMP = 0x04FA1860; // ECS flags comp; +0xE5D bit 0x40 = writhe
static constexpr uintptr_t RVA_GET_PED_BB_COMP   = 0x04E6EA40; // ECS slot 0x0C -> comp + 0x40 = MoVE blackboard
static constexpr uintptr_t RVA_SET_BB_BOOL       = 0x00264AC0; // void(void* bb, uint64_t keyHash, const uint8_t* valPtr, uint16_t priority)
static constexpr uintptr_t RVA_CLEAR_BB_KEY      = 0x002191E0; // void(void* bb, uint64_t keyHash)
static constexpr uintptr_t RVA_IS_PED_A_COP      = 0x04EF62D0;
static constexpr uintptr_t RVA_IS_LOCAL_PLAYER   = 0x04DA28F0;
static constexpr uintptr_t RVA_IS_PLAYER_COMPANION = 0x05226D60;
static constexpr uintptr_t RVA_HAS_PED_C4A       = 0x04FD55E0;
static constexpr uintptr_t RVA_GET_PED_C4A       = 0x00D01E10;
static constexpr uintptr_t RVA_GET_ECS_4A        = 0x04F68B80;
static constexpr uintptr_t RVA_CHECK_C4A_CC84    = 0x01FEE9B0;
static constexpr uintptr_t RVA_CAN_ARREST_PRE    = 0x01147520;
static constexpr uintptr_t RVA_CAN_ARREST_TARGET = 0x0467C050;
static constexpr uintptr_t RVA_COP_CAN_ARREST    = 0x016DEAF0;
static constexpr uintptr_t RVA_RAISE_THREAT_STATE = 0x00E4F3F0;
static constexpr uintptr_t RVA_REPORT_PED_THREAT  = 0x0156DCF0;
static constexpr uintptr_t RVA_RESOLVE_PED_BY_RAW = 0x051AD2B0;
static constexpr uintptr_t RVA_HAS_PED_C40       = 0x050EA240;
static constexpr uintptr_t RVA_ATTACH_PED_C4A    = 0x05D0E400;
static constexpr uintptr_t RVA_ATTACH_PED_C40    = 0x05DC3530;
static constexpr uintptr_t RVA_CLEAR_WANTED      = 0x02367780; // void(void* pedObj)
static constexpr uintptr_t RVA_VEH_SPATIAL_MGR   = 0x0A9EC940;
static constexpr uintptr_t RVA_VEH_SPATIAL_QUERY = 0x04F8D270;
static constexpr uintptr_t RVA_VEH_RESOLVE_ENTRY = 0x05310CD0;
static constexpr uintptr_t RVA_RESOLVE_VEHICLE   = 0x00D35050; // NULL-safe vehicle EntityRef resolver (RTTI 0xF820AAA9)
static constexpr uintptr_t RVA_IS_POLICE_VEH     = 0x0506C670;
static constexpr uintptr_t RVA_BUILD_VEH_REF     = 0x01FBBAC0; // mode=2
static constexpr uintptr_t RVA_NATIVE_MUTEX            = 0x0AAD44E0;
static constexpr uintptr_t RVA_LOCK_MUTEX              = 0x00004B40;
static constexpr uintptr_t RVA_UNLOCK_MUTEX            = 0x04D9DAB0;
static constexpr uintptr_t RVA_TASK_POOL               = 0x0AB56668;
static constexpr uintptr_t RVA_TASK_POOL_COMMIT        = 0x0004C030;
static constexpr uintptr_t RVA_CTOR_TASK_PAIRED_ARREST = 0x04669700; // CTaskMelee (Task 0x89)
static constexpr uintptr_t RVA_SET_GRAPPLE_ALLOW       = 0x018A7BE0;
static constexpr uintptr_t RVA_GIVE_PED_TASK           = 0x01A5F680;
static constexpr uintptr_t RVA_HAS_RAGDOLL_COMP        = 0x0506D5A0;
static constexpr uintptr_t RVA_POST_EVENT_127_FORCED   = 0x03BB5ED0;
static constexpr uintptr_t RVA_GET_PED_LAW_ORDER       = 0x04EF6310; // void*(uint32_t pedHandle)
static constexpr uintptr_t RVA_GET_LAW_SQUAD           = 0x04FCE000; // void*(uint32_t squadId)
static constexpr uintptr_t RVA_GET_LAW_INCIDENT        = 0x00F371E0; // void*(uint32_t incHandle)
static constexpr uintptr_t RVA_WANTED_THRESHOLD        = 0x009B1520; // int(int stars)
static constexpr uintptr_t RVA_CRIME_DESC_HASH         = 0x00886630; // void(uint32_t*, const uint32_t*)
static constexpr uintptr_t RVA_CRIME_REPORT_INIT       = 0x05834D60; // void*(void*)
static constexpr uintptr_t RVA_CRIME_REPORT_SETUP      = 0x05750F80; // void*(void*, uint32_t, void*, void*, void*, void*)
static constexpr uintptr_t RVA_CAPTURE_PED_DESC        = 0x04FD5630; // void(void*, void*, int, uint8_t, uint8_t)
static constexpr uintptr_t RVA_CAPTURE_VEH_DESC        = 0x05BB3250; // void(void*, void*, int)
static constexpr uintptr_t RVA_CRIME_REPORT_FIN        = 0x05CB85F0; // void(void*)
static constexpr uintptr_t RVA_LAW_REPORT_CRIME        = 0x01DD72B0; // void(void*, void*)
static constexpr uintptr_t RVA_GET_PED_INJURY_COMP     = 0x04DB7B80; // void*(uint32_t pedHandle)

static constexpr int       MAX_SUSPECTS_PER_CRUISER    = 2; // Rear seats 1 & 2 ONLY; 3rd+ suspect calls another cruiser
static constexpr int       TASK_ID_KNOCKED_OUT         = 0x7;         // CTaskKnockedOut
static constexpr int       TASK_ID_PAIRED_ARREST       = 0x89;        // CTaskMelee paired arrest action
static constexpr uint32_t  ACTION_HASH_ARREST_STANDING = 0x5AC5EE48u; // CTaskArrestPed 0x14474768C & CTaskMelee 0x14468197C
static constexpr uint32_t  ACTION_HASH_ARREST_CLOSE    = 0xDFAEE7DEu; // CTaskArrestPed [0x14666F428] close-range fallback
static constexpr uint32_t  ACTION_HASH_ARREST_ALT      = 0xAD611243u; // CTaskArrestPed [0x14666F42C] alternate action (v14 experiment)

static constexpr float     NATIVE_ARREST_MIN_DIST       = 0.88f; // <0.88m (e.g. 0.50m chest-to-chest) blocks Task 0x89 grapple pairing
static constexpr float     NATIVE_ARREST_STEPBACK_DIST  = 1.22f; // crisp step-back target when cop walked too close (<0.88m)
static constexpr float     NATIVE_ARREST_IDEAL_DIST     = 1.35f; // CTaskArrestPed standing paired-arrest sweet spot (~1.3m)
static constexpr float     WAKEUP_APPROACH_STOP_DIST    = 1.75f; // stop slightly back before native get-up so suspect doesn't stand up at 0.8m
static constexpr DWORD     NATIVE_ARREST_SPACING_MAX_MS = 750u;  // max time to step back from <0.88m before dispatching Task 0x89

// MoVE animation blackboard keys (must be zero-extended uint64_t hashes)
static constexpr uint64_t BB_KEY_HANDCUFFED = 0xB009AA47ULL;
static constexpr uint64_t BB_KEY_HANDS_UP_1 = 0x7066E9F8ULL;
static constexpr uint64_t BB_KEY_HANDS_UP_2 = 0x3EE9B973ULL;

// ============================================================================
// Verified GTA VI Native Hashes (disassembly-verified against game binary)
// ============================================================================
static constexpr uint64_t N_PLAYER_PED_ID                      = 0x6471F11FF69D8A77ULL;
static constexpr uint64_t N_SECONDARY_PLAYER_PED               = 0xDA47D31E9BE29968ULL;
static constexpr uint64_t N_DOES_ENTITY_EXIST                  = 0xD1F0E9882BD42914ULL;
static constexpr uint64_t N_IS_ENTITY_DEAD                     = 0x18AFB44582A4E077ULL;
static constexpr uint64_t N_GET_ENTITY_MODEL                   = 0x6DEF2C9A2589560CULL;
static constexpr uint64_t N_GET_ENTITY_COORDS                  = 0x6C660BB25792A0F9ULL;
static constexpr uint64_t N_GET_ENTITY_FORWARD_VECTOR          = 0xA44F6468DBED263FULL; // h->v3
static constexpr uint64_t N_GET_ENTITY_SPEED                   = 0x5ACC207E04945AEFULL;
static constexpr uint64_t N_SET_ENTITY_VISIBLE                 = 0x37B27ED0E86B4B03ULL;
static constexpr uint64_t N_SET_ENTITY_ALPHA                   = 0xE2618458F20896D4ULL;
static constexpr uint64_t N_SET_ENTITY_COLLISION               = 0xF6BAC47309907DF6ULL;
static constexpr uint64_t N_SET_ENTITY_COMPLETELY_DISABLE_COLL = 0xB7EC78A51FA7F137ULL;
static constexpr uint64_t N_SET_ENTITY_INVINCIBLE              = 0x3BD903475A3C78C9ULL;
static constexpr uint64_t N_FREEZE_ENTITY_POSITION             = 0x294E68AB82610485ULL;
static constexpr uint64_t N_SET_ENTITY_AS_MISSION_ENTITY       = 0xF7D1A79123E63D77ULL;
static constexpr uint64_t N_DELETE_PED                         = 0x066C9A3A33F10EBFULL;
static constexpr uint64_t N_DELETE_ENTITY                      = 0x42E65B68B32C7387ULL;
static constexpr uint64_t N_SET_PED_AS_NO_LONGER_NEEDED        = 0xC9AB631CDA6A22BDULL;
static constexpr uint64_t N_SET_VEHICLE_AS_NO_LONGER_NEEDED    = 0xBE729DC69D64058BULL;
static constexpr uint64_t N_IS_PED_DEAD_OR_DYING               = 0x7736AFC7CCE82124ULL;
static constexpr uint64_t N_IS_PED_FATALLY_INJURED             = 0xA912A57F27C6BAF8ULL;
static constexpr uint64_t N_IS_PED_RAGDOLL                     = 0xA7E3A4AAB81B1688ULL;
static constexpr uint64_t N_WAS_PED_KNOCKED_OUT                = 0x153112DE9E89808CULL;
static constexpr uint64_t N_IS_PED_BEING_STUNNED               = 0x4BEC7117B045331CULL; // h,i32->b
static constexpr uint64_t N_IS_PED_GETTING_UP                  = 0x0D0FF113D58B1E2AULL; // h->b
static constexpr uint64_t N_TASK_KNOCKED_OUT_SET_DURATION      = 0x1E908484004ADF5CULL; // h,i32->void
static constexpr uint64_t N_REQUEST_PED_GET_UP                 = 0x24871E0CADE84849ULL; // h,i32,i32,i32,f32->void (Event 0x127)
static constexpr uint64_t N_CLEAR_PED_TASKS_IMMEDIATELY        = 0x834CDF67555CB075ULL; // h,b,b-> (p2 resets locomotion)
static constexpr uint64_t N_IS_PED_A_PLAYER                    = 0x73934974EDACB3CBULL;
static constexpr uint64_t N_ARE_BOTH_PEDS_IN_SAME_BUDDY_GROUP  = 0xAB7822DC01A10F2DULL;
static constexpr uint64_t N_IS_PED_A_COP                       = 0xCC532654BF7AE433ULL;
static constexpr uint64_t N_IS_PED_HUMAN                       = 0x566D8862467FF9E2ULL;
static constexpr uint64_t N_IS_PED_SHOOTING                    = 0x32F80E5ECB9E97D7ULL;
static constexpr uint64_t N_IS_PED_ARMED                       = 0xF5C1568E3496F097ULL;
static constexpr uint64_t N_GET_DEFAULT_UNARMED_WEAPON_HASH    = 0x12D191DEF700EF66ULL; // 0x144A82C80 -> 0x14213CCB0
static constexpr uint64_t N_SET_CURRENT_PED_WEAPON             = 0xAB6883F352096D4DULL; // 0x144A8ECA0 -> 0x144AA2E50 (NULL-safe)
static constexpr uint64_t N_HAS_PED_GOT_WEAPON                 = 0x770BD74372134FD0ULL; // h,u32,i32,b->b
static constexpr uint32_t WEAPON_UNARMED_FALLBACK              = 0xA2719263u;
static constexpr uint32_t WEAPON_TASER                         = 0xF591E1D5u; // weaponspec_special_stungun_default
static constexpr uint64_t N_IS_PED_IN_COMBAT                   = 0x9959D871B7A60E03ULL;
static constexpr uint64_t N_IS_PED_IN_MELEE_COMBAT             = 0xE152AEA6B1DF64D3ULL;
static constexpr uint64_t N_GET_MELEE_TARGET_FOR_PED           = 0xED6802C6E75C1611ULL;
static constexpr uint64_t N_HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY  = 0xEEBC537984918413ULL;
static constexpr uint64_t N_CLEAR_ENTITY_LAST_DAMAGE_ENTITY    = 0xB23102F044E65382ULL;
static constexpr uint64_t N_IS_PED_IN_ANY_VEHICLE              = 0xE2DA35F466854298ULL;
static constexpr uint64_t N_IS_PED_SITTING_IN_VEHICLE          = 0x86DCF03D57F755E2ULL;
static constexpr uint64_t N_SET_PED_INTO_VEHICLE               = 0x61E3F9C208A4F29DULL;
static constexpr uint64_t N_SET_ENABLE_HANDCUFFS               = 0x2A9ABD0520E5074AULL;
static constexpr uint64_t N_IS_PED_CUFFED                      = 0x436EF97A8B1AA64CULL;
static constexpr uint64_t N_SET_PED_FLEE_ATTRIBUTES            = 0x837128368F5D2EECULL;
static constexpr uint64_t N_SET_PED_COMBAT_ATTRIBUTES          = 0xF86A1FE660886B8CULL;
static constexpr uint64_t N_SET_PED_COMBAT_ABILITY             = 0xC94D0257389DD3F2ULL;
static constexpr uint64_t N_GET_PED_RELATIONSHIP_GROUP_HASH    = 0x9D26A0FB82422FB7ULL;
static constexpr uint64_t N_SET_PED_RELATIONSHIP_GROUP_HASH    = 0x7D62226D37F58B53ULL;
static constexpr uint64_t N_SET_BLOCKING_NON_TEMP_EVENTS       = 0x9268240B607556B2ULL;
static constexpr uint64_t N_SET_PED_KEEP_TASK                  = 0xF043FD1068E2C789ULL;
static constexpr uint64_t N_GET_PLAYER_WANTED_LEVEL            = 0xF6740262543ACD06ULL;
static constexpr uint64_t N_IS_LAW_INCIDENT_ACTIVE             = 0xEA75345552BFE39CULL;
static constexpr uint64_t N_SET_CAN_LAW_ARREST_PED             = 0x3F4D07D3293F5738ULL; // h,b->
static constexpr uint64_t N_CREATE_LAW_DISPATCH_RESPONSE_FOR_COORDS = 0x5B81B0768A340DF4ULL;
static constexpr uint64_t N_DELETE_INCIDENT                    = 0x9551F511A302F0F2ULL;
static constexpr uint64_t N_IS_INCIDENT_VALID                  = 0x2BEDDB95C60D4E45ULL;
static constexpr uint64_t N_SET_INCIDENT_DISPATCH_ENABLED      = 0x37C62CA51CFFFBFFULL;
static constexpr uint64_t N_CREATE_INCIDENT_WITH_PED           = 0x4E6568CC610F8304ULL;
static constexpr uint64_t N_SET_ENTITY_HEALTH                  = 0x742054EA53D89812ULL;
static constexpr uint64_t N_TASK_STAND_STILL                   = 0x126CE6A66E641EC1ULL;
static constexpr uint64_t N_TASK_TURN_PED_TO_FACE_ENTITY       = 0xEEACAC53A52DC2BFULL;
static constexpr uint64_t N_TASK_ACHIEVE_HEADING               = 0x6780E0C26C46C5C8ULL; // h,f32(rad),i32(ms)->
static constexpr uint64_t N_TASK_GO_TO_ENTITY                  = 0x14F2E77D95F8EDBAULL;
static constexpr uint64_t N_TASK_GO_STRAIGHT_TO_COORD          = 0xB0E190742894A84BULL; // VISE §5.3: Ped(16B) + 80B packed struct
static constexpr uint64_t N_TASK_ENTER_VEHICLE                 = 0xB92F63573DF1AF55ULL;
static constexpr uint64_t N_TASK_VEHICLE_DRIVE_TO_COORD          = 0x9A6288581D5D55D0ULL;
static constexpr uint64_t N_TASK_VEHICLE_DRIVE_TO_COORD_LONGRANGE = 0x69A0F5D6F7600D04ULL;
static constexpr uint64_t N_TASK_VEHICLE_DRIVE_WANDER            = 0x62CC82FFB7FEBD6AULL;
static constexpr uint64_t N_TASK_VEHICLE_TEMP_ACTION             = 0x4CC61ED63BD62311ULL; // 0x1444CA420 -> 0x1444D61F0
static constexpr uint64_t N_TASK_WANDER_STANDARD                 = 0xD8B095E444631F88ULL; // 0x1444CA780 -> 0x145E52770
static constexpr uint64_t N_CLEAR_PED_TASKS                    = 0xE9500D321E10C3EDULL;
static constexpr uint64_t N_GET_IS_TASK_ACTIVE                 = 0x3855BEAA4F89FCCEULL; // bool(EntityRef ped, int taskId)
static constexpr uint64_t N_GET_VEHICLE_PED_IS_IN              = 0xE5D157829F6B52FEULL; // GET_VEHICLE_PED_IS_USING; 0x144BF5050 -> 0x1409AD450
static constexpr uint64_t N_BRING_VEHICLE_TO_HALT              = 0x61CD95DFD9F4170FULL; // 0x144A7F340 -> 0x144ABC990
static constexpr uint64_t N_STOP_BRINGING_VEHICLE_TO_HALT      = 0x0225E7D183F9CCF4ULL; // 0x144A958C0 -> 0x144A9A8B0
static constexpr uint64_t N_IS_VEHICLE_SEAT_FREE               = 0x355B131B1FAD3E4EULL;
static constexpr uint64_t N_GET_PED_IN_VEHICLE_SEAT            = 0x8F49AC9944BF22DDULL;
static constexpr uint64_t N_GET_VEHICLE_MODEL_NUMBER_OF_SEATS  = 0x00C5E83C65A878C9ULL;
static constexpr uint64_t N_SET_VEHICLE_DOORS_LOCKED           = 0xF8A2AA2669087595ULL;
static constexpr uint64_t N_SET_VEHICLE_ACT_AS_IF_SIREN_ON     = 0x313396396BBC68B5ULL;
static constexpr uint64_t N_GET_CLOSEST_VEHICLE_NODE_HEADING   = 0x34DBCCABDC3002B3ULL;
static constexpr uint64_t N_GET_CURRENT_PED_WEAPON             = 0x465FE2ABC5781BB4ULL; // h,u64(ptr),b,b->b
static constexpr uint64_t N_GET_WANTED_INCIDENT_FOR_PED        = 0xC6083B9EAAA46238ULL; // h,u32,b->i32
static constexpr uint64_t N_SET_WANTED_AI_COMBAT_INFO          = 0xC359E06DA2A87B62ULL; // i32,u32->
static constexpr uint64_t N_LAW_REPORT_CRIME                   = 0xF787567009FC7988ULL; // ptr(buf+8)->
static constexpr uint64_t N_SET_PED_COMBAT_STYLE               = 0x8BC575A37533FAF9ULL; // h,u32,i32,f32->
static constexpr uint64_t N_SET_PED_COMBAT_STYLE_MOD           = 0x5917EB1574E171CAULL; // h,u32,f32->
static constexpr uint64_t N_CLEAR_PED_COMBAT_STYLE             = 0xD7CD496F877EA03AULL; // h,i32->
static constexpr uint64_t N_CLEAR_PED_COMBAT_STYLE_MOD         = 0x32834DC6E05ECD34ULL; // h,u32->
static constexpr uint64_t N_TASK_ARREST_PED                    = 0xE87A8D4E0C465875ULL; // h,h->
static constexpr uint64_t N_IS_PED_ARRESTING_ANY_PED           = 0x2AD242DA563387A9ULL; // h->b
static constexpr uint64_t N_IS_PED_BEING_ARRESTED              = 0xBA0129776F5F60C5ULL; // h->b
static constexpr uint64_t N_SET_PED_CONFIG_FLAG                = 0x40BE3B9CE6EC01B3ULL; // h,i32,b->
static constexpr uint64_t N_REQUEST_MODEL                      = 0x9DB903CF05D701C5ULL; // u64->
static constexpr uint64_t N_HAS_MODEL_LOADED                   = 0x622A2E49ED7C4747ULL; // u64->b
static constexpr uint64_t N_SET_MODEL_AS_NO_LONGER_NEEDED      = 0xD742B065B5269106ULL; // u64->

static constexpr uint32_t HASH_LAW_COMBAT_LETHAL               = 0x11CA4541u; // "LAW"
static constexpr uint32_t HASH_LAW_COMBAT_NONLETHAL            = 0xD09FF217u; // non-lethal response
static constexpr uint32_t HASH_CRIME_UNARMED_ASSAULT           = 0x5098CC5Au; // CRIME_UNARMED_ASSAULT
static constexpr uint32_t HASH_COMBAT_STYLE_NONLETHAL          = 0x17530809u; // slot 2, dur -1.0f
static constexpr uint32_t HASH_COMBAT_STYLE_MODS[2]            = { 0xCCB0F9C3u, 0x11B9829Bu };
static constexpr uint32_t DEADLY_MELEE_WEAPONS[12]             = {
    0x8D6185FCu, 0x98E79C22u, 0xD5B28DE0u, 0x4969611Cu,
    0xEC26DA4Au, 0xBB98E9A9u, 0x1F1A340Cu, 0x6B992EEEu,
    0xED6E6008u, 0xA17B7528u, 0x3DEF9F33u, 0x8A545EC9u
};

static constexpr uint64_t N_GET_ENTITY_HEALTH                  = 0x158C3F087DC97878ULL; // h->i32
static constexpr uint64_t N_GET_PED_MAX_HEALTH                 = 0x17CDB10CB8FF5BE9ULL; // h->i32
static constexpr uint64_t N_SET_PED_MAX_HEALTH                 = 0xB0CBE62C0A09C873ULL; // h,i32->
static constexpr uint64_t N_SET_ENTITY_MAX_HEALTH              = 0x7A68274AE9918309ULL; // h,i32->
static constexpr uint64_t N_SET_PED_HEADSHOT_DAMAGE_MULTIPLIER = 0xDC4745A9D456E737ULL; // h,f32->
static constexpr uint64_t N_SET_PED_DIES_WHEN_INJURED          = 0x3AF3ADE13DC2D490ULL; // h,b->
static constexpr uint64_t N_DISABLE_PED_INJURED_ON_GROUND_BEHAVIOUR = 0x31DD415D8CC3782BULL; // h->
static constexpr uint64_t N_SET_PED_CAN_RAGDOLL                = 0xA95AB1D54ED7C88FULL; // h,b->
static constexpr uint64_t N_SET_PED_TO_DISABLE_RAGDOLL         = 0xAA6EFD3E734DAAC3ULL; // h,b->
static constexpr uint64_t N_SET_RAGDOLL_BLOCKING_FLAGS         = 0x988D727BD996A138ULL; // h,i32->
static constexpr uint64_t N_SET_BLOCK_PED_REACTIONS            = 0xB60F8316E79B116DULL; // h,b->
static constexpr uint64_t N_SET_PED_INFINITE_AMMO_ALL          = 0xB97496400434A90CULL; // h,b->
static constexpr uint64_t N_SET_PED_INFINITE_AMMO_CLIP         = 0x494358BE0455E1F9ULL; // h,b->
static constexpr uint64_t N_ADD_RELATIONSHIP_GROUP             = 0xD6A6DBC9C781CF9AULL; // u32,u32*->b
static constexpr uint64_t N_SET_RELATIONSHIP_BETWEEN_GROUPS    = 0xC8A5C85240DA1476ULL; // i32,u32,u32->
static constexpr uint64_t N_TASK_COMBAT_HATED_TARGETS          = 0x5D642A687E7D4A9EULL; // 10-slot
static constexpr uint64_t N_VISE_GIVE_ITEM                     = 0x5649534547495631ULL; // VISEGIV1

static constexpr uint32_t kTestAssaultRifles[6] = {
    0x298D4E30u, // Duke 556
    0x1CDD313Eu, // Hillinger Heathen
    0x01B42DD9u, // Kozlov Hind
    0x5DD5E66Du, // Kozlov KZ-59
    0xB371B958u, // Vom Feuer VF-G1
    0xE685E32Fu, // Hawk & Little Mediator
};

static constexpr uint32_t HASH_REL_CIVMALE = Joaat("CIVMALE");

// Driving flags: obey traffic lights/lanes moderately (786603 = standard GTA normal driving)
// Emergency flags: 787004 (0xC023C = avoid cars/peds/objects + shortest path + ignore traffic lights)
static constexpr uint32_t DRIVING_STYLE_NORMAL    = 786603u;
static constexpr uint32_t DRIVING_STYLE_EMERGENCY = 787004u;

// ============================================================================
// Data Structures & ViceHook Imports
// ============================================================================
struct EntityRef {
    uint64_t lo;
    uint64_t hi;
    bool valid() const { return lo != 0 || hi != 0; }
    bool operator==(const EntityRef& o) const { return lo == o.lo && hi == o.hi; }
    bool operator!=(const EntityRef& o) const { return !(*this == o); }
};

struct Vec3 {
    float x, y, z;
};

static inline float DistSq(const Vec3& a, const Vec3& b) {
    float dx = a.x - b.x;
    float dy = a.y - b.y;
    float dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

static inline float Dist(const Vec3& a, const Vec3& b) {
    return sqrtf(DistSq(a, b));
}

namespace vh {
    using ScriptRegisterFn   = void (*)(HMODULE, void (*)());
    using ScriptUnregisterFn = void (*)(HMODULE);
    using ScriptWaitFn       = void (*)(DWORD);
    using NativeInitFn       = void (*)(uint64_t);
    using NativePush64Fn     = void (*)(uint64_t);
    using NativeCallFn       = uint64_t* (*)();
    using NativeExistsFn     = int (*)(uint64_t);
    using GetGameBaseFn      = uintptr_t (*)();
    using SpawnPedFn         = int (*)(uint64_t modelKey, const float* pos4, float heading, EntityRef* outPed);
    using GiveItemFn         = int (*)(const EntityRef* ped, uint32_t itemKey, uint32_t count);
    using ShowNotifFn        = void (*)(const char* text);

    static ScriptRegisterFn   scriptRegister   = nullptr;
    static ScriptUnregisterFn scriptUnregister = nullptr;
    static ScriptWaitFn       scriptWait       = nullptr;
    static NativeInitFn       nativeInit       = nullptr;
    static NativePush64Fn     nativePush64     = nullptr;
    static NativeCallFn       nativeCall       = nullptr;
    static NativeExistsFn     nativeExists     = nullptr;
    static GetGameBaseFn      getGameBase      = nullptr;
    static SpawnPedFn         spawnPed         = nullptr;
    static GiveItemFn         giveItem         = nullptr;
    static ShowNotifFn        showNotification = nullptr;

    static bool Init() {
        HMODULE h = GetModuleHandleA("ViceHook.dll");
        if (!h) h = LoadLibraryA("ViceHook.dll");
        if (!h) return false;
        scriptRegister   = reinterpret_cast<ScriptRegisterFn>(reinterpret_cast<void*>(GetProcAddress(h, "scriptRegister")));
        scriptUnregister = reinterpret_cast<ScriptUnregisterFn>(reinterpret_cast<void*>(GetProcAddress(h, "scriptUnregister")));
        scriptWait       = reinterpret_cast<ScriptWaitFn>(reinterpret_cast<void*>(GetProcAddress(h, "scriptWait")));
        nativeInit       = reinterpret_cast<NativeInitFn>(reinterpret_cast<void*>(GetProcAddress(h, "nativeInit")));
        nativePush64     = reinterpret_cast<NativePush64Fn>(reinterpret_cast<void*>(GetProcAddress(h, "nativePush64")));
        nativeCall       = reinterpret_cast<NativeCallFn>(reinterpret_cast<void*>(GetProcAddress(h, "nativeCall")));
        nativeExists     = reinterpret_cast<NativeExistsFn>(reinterpret_cast<void*>(GetProcAddress(h, "nativeExists")));
        getGameBase      = reinterpret_cast<GetGameBaseFn>(reinterpret_cast<void*>(GetProcAddress(h, "getGameBase")));
        spawnPed         = reinterpret_cast<SpawnPedFn>(reinterpret_cast<void*>(GetProcAddress(h, "spawnPed")));
        giveItem         = reinterpret_cast<GiveItemFn>(reinterpret_cast<void*>(GetProcAddress(h, "giveItem")));
        showNotification = reinterpret_cast<ShowNotifFn>(reinterpret_cast<void*>(GetProcAddress(h, "showNotification")));
        return scriptRegister && scriptUnregister && scriptWait &&
               nativeInit && nativePush64 && nativeCall && getGameBase;
    }
}

using FnResolveEntity   = uintptr_t (*)(EntityRef*);
using FnBuildEntityRef  = EntityRef* (*)(void*, EntityRef*, int);
using FnSlotPtr         = void* (*)(uint32_t);
using FnSlotBool        = uint8_t (*)(uint32_t);
using FnIsPedACopEng    = bool (*)(void*, uint8_t);
using FnAttachPedComp   = void* (*)(void*, void*);
using FnSetBBBool       = void (*)(void* bb, uint64_t keyHash, const uint8_t* valPtr, uint16_t priority);
using FnClearBBKey      = void (*)(void* bb, uint64_t keyHash);
using FnClearWanted     = void (*)(void* pedObj);
using FnVehSpatialQuery = int (*)(void* mgr, const float* pos4, float radius, void* outEntries, int maxCount, bool unk);
using FnVehResolveEntry = void* (*)(uintptr_t key);
using FnIsPoliceVeh          = bool (*)(void* modelInfo, uint32_t vehHandle);
using FnBuildVehRef          = void (*)(void* vehObj, EntityRef* outRef, int mode);
using FnMutexOp              = void (*)(void*);
using FnTaskPoolCommit       = void (*)(void* pool, void* slotPtr);
using FnCtorPairedArrest     = void (*)(void* taskObj, void* targetPedObj);
using FnSetGrappleAllow      = void (*)(void* pedObj, int bitIndex, uint8_t attachIfMissing);
using FnGivePedTask          = void (*)(const EntityRef* pedRef, void* taskObj, int scriptTaskType,
                                        float p3, float p4, uint8_t p5, uint8_t p6, uint8_t p7, uint8_t p8);
using FnHasRagdollComp       = uint8_t (*)(uint32_t rawSlot);
using FnPostEvent127Forced   = void (*)(void* pedObj, const int32_t* pGetUpSet, const int32_t* pClipSet,
                                        const int32_t* pClip, const uint8_t* pForce);
using FnCanArrestPre         = uint8_t (*)(void* targetPed, uint8_t flag);
using FnCanArrestTarget      = uint8_t (*)(void* copPed, void* targetPed);
using FnCopCanArrest         = uint8_t (*)(void* copPed, uint32_t targetHandle);
using FnWantedThreshold      = int   (*)(int);
using FnResolveCrimeHash     = void  (*)(uint32_t*, const uint32_t*);
using FnCrimeReportInit      = void* (*)(void*);
using FnCrimeReportSetup     = void* (*)(void*, uint32_t, void*, void*, void*, void*);
using FnCapturePedDesc       = void  (*)(void*, void*, int, uint8_t, uint8_t);
using FnCaptureVehDesc       = void  (*)(void*, void*, int);
using FnCrimeReportFin       = void  (*)(void*);
using FnLawReportCrime       = void  (*)(void*, void*);

static FnResolveEntity   g_fnResolve         = nullptr;
static FnBuildEntityRef  g_fnBuildRef        = nullptr;
static FnSlotPtr         g_fnGetLawComp      = nullptr;
static FnSlotPtr         g_fnGetCuffComp     = nullptr;
static FnSlotPtr         g_fnGetPedFlagsComp = nullptr;
static FnSlotPtr         g_fnGetPedBBComp    = nullptr;
static FnSetBBBool       g_fnSetBBBool       = nullptr;
static FnClearBBKey      g_fnClearBBKey      = nullptr;
static FnIsPedACopEng    g_fnIsPedACop       = nullptr;
static FnSlotBool        g_fnIsLocalPlayer   = nullptr;
static FnSlotBool        g_fnIsPlayerCompanion = nullptr;
static FnSlotBool        g_fnHasC4A          = nullptr;
static FnSlotPtr         g_fnGetC4A          = nullptr;
static FnSlotBool        g_fnHasC40          = nullptr;
static FnAttachPedComp   g_fnAttachC4A       = nullptr;
static FnAttachPedComp   g_fnAttachC40       = nullptr;
static FnClearWanted     g_fnClearWanted     = nullptr;
static FnVehSpatialQuery g_fnVehSpatialQuery = nullptr;
static FnVehResolveEntry g_fnVehResolveEntry = nullptr;
static FnResolveEntity   g_fnResolveVeh      = nullptr;
static FnIsPoliceVeh          g_fnIsPoliceVeh          = nullptr;
static FnBuildVehRef          g_fnBuildVehRef          = nullptr;
static FnMutexOp              g_fnLockMutex            = nullptr;
static FnMutexOp              g_fnUnlockMutex          = nullptr;
static FnTaskPoolCommit       g_fnTaskPoolCommit       = nullptr;
static FnCtorPairedArrest     g_fnCtorPairedArrest     = nullptr;
static FnSetGrappleAllow      g_fnSetGrappleAllow      = nullptr;
static FnGivePedTask          g_fnGivePedTask          = nullptr;
static FnHasRagdollComp       g_fnHasRagdollComp       = nullptr;
static FnPostEvent127Forced   g_fnPostEvent127Forced   = nullptr;
static FnSlotPtr              g_fnGetECS4A             = nullptr;
static FnSlotBool             g_fnCheckC4ACC84         = nullptr;
static FnCanArrestPre         g_fnCanArrestPre         = nullptr;
static FnCanArrestTarget      g_fnCanArrestTarget      = nullptr;
static FnCopCanArrest         g_fnCopCanArrest         = nullptr;
static FnSlotPtr              g_fnGetLawOrder          = nullptr;
static FnSlotPtr              g_fnGetLawSquad          = nullptr;
static FnSlotPtr              g_fnGetLawIncident       = nullptr;
static FnWantedThreshold      g_fnThreshold            = nullptr;
static FnResolveCrimeHash     g_fnCrimeDescHash        = nullptr;
static FnCrimeReportInit      g_fnReportInit           = nullptr;
static FnCrimeReportSetup     g_fnReportSetup          = nullptr;
static FnCapturePedDesc       g_fnCapturePedDesc       = nullptr;
static FnCaptureVehDesc       g_fnCaptureVehDesc       = nullptr;
static FnCrimeReportFin       g_fnReportFin            = nullptr;
static FnLawReportCrime       g_fnReportCrime          = nullptr;
static FnSlotPtr              g_fnGetPedInjuryComp     = nullptr;
using FnFindIncById = void* (*)(int32_t);
static constexpr uintptr_t RVA_FIND_INCIDENT_BY_ID     = 0x01397390;
static FnFindIncById          g_fnFindIncById          = nullptr;

static HMODULE           g_hModule       = nullptr;
static uintptr_t         g_gameBase      = 0;
static bool              g_buildVerified = false;
static std::atomic<bool> g_shutdown{false};

// ============================================================================
// Safe Memory Read Helper
// ============================================================================
template <typename T>
static bool SafeRead(uintptr_t addr, T* out) {
    return fast_mem::SafeReadPtr(addr, out);
}

// ============================================================================
// Configuration & Logging (ArrestNPC.ini / %TEMP%\ArrestNPC.log)
// ============================================================================
struct Config {
    bool  enabled               = true;
    int   maxConcurrentArrests  = 2;
    float copDetectRadius       = 5.0f;     // v16: minimum allowed (5m) — police must be very close
    int   standoffConfirmMs     = 2500;
    int   arrestTimeoutMs       = 14000;
    float searchCruiserRadius   = 55.0f;
    bool  callBackupVehicle     = true;
    float backupSpawnDistance   = 65.0f;
    float backupDriveSpeed      = 15.0f;
    float departDriveSpeed      = 14.0f;
    bool  ignoreWhenPlayerWanted = true;
    bool  useNativeArrestAnim    = true;
    int   nativeArrestAnimCapMs  = 6000;
    int   nativeArrestPairWaitMs = 2200;
    float nativeArrestStartDist  = 1.35f;
    bool  allowCloseArrestFallback = false;
    bool  grappleAllowSuspect    = true;
    bool  unblockSuspectForGrapple = true;
    uint32_t nativeArrestHash    = ACTION_HASH_ARREST_STANDING;
    bool  patchArrestIsLocalPlayer = true;  // redirect CTaskArrestPed IsLocalPlayer -> HasPedC4A
    bool  diagThreatStateHook      = true;  // hook RaiseThreatState & ReportPedThreat for diagnostics
    bool  clamp1StarNpcThreatState = true;  // clamp 1-star arrestable NPC m_threatState 3 -> 2
    bool  nativeNonLethalForce     = true;  // use native combat-style & incident combat-info control
    bool  nativeTaskArrestMode     = true;  // use native TASK::TASK_ARREST_PED for standing non-lethal suspects
    bool  nativeArrestHandToEscort = true;  // hand off natively cuffed suspects to ArrestNPC escort/transport
    float nativeNonLethalRadius    = 80.0f; // radius to apply non-lethal combat style to nearby cops
    bool  missionGuardEnabled    = true;    // suspend all ArrestNPC features while SET_MISSION_FLAG is active
    int   missionGuardResumeDelayMs = 2000;
    bool  filterPop7Peds         = false;   // 1=strictly skip popType==7 (POPTYPE_MISSION), 0=allow freeroam popType==7
    bool  testSpawnKeyEnabled    = true;    // PageDown spawns non-wanted armed rampage NPC for crime-report testing
    bool  testSpawnUseNativeReportCrime = false; // legacy key kept for config compatibility
    int   testSpawnKeyVk         = VK_NEXT; // 0x22 = PageDown
    bool  debugLog               = true;
};

static Config g_cfg;
static mission_guard::Guard g_missionGuard;
static std::atomic<bool>    g_missionSuspended{false};

// Whitelist handles created by ArrestNPC's own PageDown test hotkey (read from engine-thread hooks too)
static constexpr int kTestArrestWhitelistCap = 8;
static std::atomic<uint32_t> g_testArrestHandles[kTestArrestWhitelistCap] = {};
static int                   g_testArrestHandleNext = 0;

[[maybe_unused]] static void RecordOwnTestArrestHandle(uint32_t handle) {
    if (handle == 0) return;
    for (int i = 0; i < kTestArrestWhitelistCap; ++i) {
        if (g_testArrestHandles[i].load(std::memory_order_relaxed) == handle) return;
    }
    g_testArrestHandles[g_testArrestHandleNext % kTestArrestWhitelistCap].store(handle, std::memory_order_release);
    g_testArrestHandleNext = (g_testArrestHandleNext + 1) % kTestArrestWhitelistCap;
}

static bool IsOwnTestArrestHandle(uint32_t handle) {
    if (handle == 0) return false;
    for (int i = 0; i < kTestArrestWhitelistCap; ++i) {
        if (g_testArrestHandles[i].load(std::memory_order_acquire) == handle) return true;
    }
    return false;
}
static char   g_iniPath[MAX_PATH] = {};
static char   g_logPath[MAX_PATH] = {};
static FILE*  g_logFile           = nullptr;
static CRITICAL_SECTION g_logCs{};
static bool   g_logCsInit         = false;

static void LogMsg(const char* fmt, ...) {
    if (!g_cfg.debugLog || !g_logFile) return;
    if (g_logCsInit) EnterCriticalSection(&g_logCs);
    if (g_logFile) {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        fprintf(g_logFile, "[%02u:%02u:%02u.%03u] ",
                st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
        va_list ap;
        va_start(ap, fmt);
        vfprintf(g_logFile, fmt, ap);
        va_end(ap);
        fputc('\n', g_logFile);
        fflush(g_logFile);
    }
    if (g_logCsInit) LeaveCriticalSection(&g_logCs);
}

static void InitPathsAndConfig() {
    GetModuleFileNameA(g_hModule, g_iniPath, MAX_PATH);
    char* dot = strrchr(g_iniPath, '.');
    if (dot) strcpy(dot, ".ini");
    else strcat(g_iniPath, ".ini");

    char tempDir[MAX_PATH] = {};
    if (GetTempPathA(MAX_PATH, tempDir) > 0) {
        snprintf(g_logPath, MAX_PATH, "%sArrestNPC.log", tempDir);
    } else {
        strcpy(g_logPath, "ArrestNPC.log");
    }

    auto rdInt = [](const char* key, int defVal) -> int {
        return GetPrivateProfileIntA("Settings", key, defVal, g_iniPath);
    };
    auto rdFloat = [](const char* key, float defVal) -> float {
        char buf[64] = {}, defBuf[64] = {};
        snprintf(defBuf, sizeof(defBuf), "%.2f", defVal);
        GetPrivateProfileStringA("Settings", key, defBuf, buf, sizeof(buf), g_iniPath);
        char* end = nullptr;
        float v = strtof(buf, &end);
        return (end != buf && std::isfinite(v)) ? v : defVal;
    };

    g_cfg.enabled                = rdInt("enabled", 1) != 0;
    g_cfg.maxConcurrentArrests   = rdInt("max_concurrent_arrests", 2);
    g_cfg.copDetectRadius        = rdFloat("cop_detect_radius", 5.0f);
    g_cfg.standoffConfirmMs      = rdInt("standoff_confirm_ms", 2500);
    g_cfg.arrestTimeoutMs        = rdInt("arrest_timeout_ms", 14000);
    g_cfg.searchCruiserRadius    = rdFloat("search_cruiser_radius", 55.0f);
    g_cfg.callBackupVehicle      = rdInt("call_backup_vehicle", 1) != 0;
    g_cfg.backupSpawnDistance    = rdFloat("backup_spawn_distance", 65.0f);
    g_cfg.backupDriveSpeed       = rdFloat("backup_drive_speed", 15.0f);
    g_cfg.departDriveSpeed       = rdFloat("depart_drive_speed", 14.0f);
    g_cfg.ignoreWhenPlayerWanted = rdInt("ignore_when_player_wanted", 1) != 0;
    g_cfg.useNativeArrestAnim    = rdInt("use_native_arrest_anim", 1) != 0;
    g_cfg.nativeArrestAnimCapMs  = rdInt("native_arrest_anim_cap_ms", 6000);
    g_cfg.nativeArrestPairWaitMs = rdInt("native_arrest_pair_wait_ms", 2200);
    g_cfg.nativeArrestStartDist  = rdFloat("native_arrest_start_dist", 1.35f);
    g_cfg.allowCloseArrestFallback = rdInt("allow_close_arrest_fallback", 0) != 0;
    g_cfg.grappleAllowSuspect      = rdInt("grapple_allow_suspect", 1) != 0;
    g_cfg.unblockSuspectForGrapple = rdInt("unblock_suspect_for_grapple", 1) != 0;
    {
        char hashBuf[64] = {};
        GetPrivateProfileStringA("Settings", "native_arrest_action_hash", "0x5AC5EE48", hashBuf, sizeof(hashBuf), g_iniPath);
        char* end = nullptr;
        unsigned long parsed = strtoul(hashBuf, &end, 0);
        g_cfg.nativeArrestHash = (end != hashBuf && parsed != 0) ? static_cast<uint32_t>(parsed) : ACTION_HASH_ARREST_STANDING;
    }
    g_cfg.patchArrestIsLocalPlayer = rdInt("patch_arrest_is_local_player", 1) != 0;
    g_cfg.diagThreatStateHook      = rdInt("diag_threat_state_hook", 1) != 0;
    g_cfg.clamp1StarNpcThreatState = rdInt("clamp_1star_npc_threat_state", 1) != 0;
    g_cfg.nativeNonLethalForce     = rdInt("native_nonlethal_force", 1) != 0;
    g_cfg.nativeTaskArrestMode     = rdInt("native_task_arrest_mode", 1) != 0;
    g_cfg.nativeArrestHandToEscort = rdInt("native_arrest_hand_to_escort", 1) != 0;
    g_cfg.nativeNonLethalRadius    = rdFloat("native_nonlethal_radius", 80.0f);
    g_cfg.missionGuardEnabled = rdInt("mission_guard_enabled", 1) != 0;
    g_cfg.missionGuardResumeDelayMs = rdInt("mission_guard_resume_delay_ms", 2000);
    g_cfg.filterPop7Peds         = rdInt("filter_pop7_peds", 0) != 0;
    g_cfg.testSpawnKeyEnabled    = rdInt("test_spawn_key_enabled", 1) != 0;
    g_cfg.testSpawnUseNativeReportCrime = rdInt("test_spawn_use_native_report_crime", 0) != 0;
    {
        char vkBuf[64] = {};
        GetPrivateProfileStringA("Settings", "test_spawn_key_vk", "0x22", vkBuf, sizeof(vkBuf), g_iniPath);
        char* end = nullptr;
        long parsed = strtol(vkBuf, &end, 0);
        g_cfg.testSpawnKeyVk = (end != vkBuf && parsed > 0 && parsed < 256) ? static_cast<int>(parsed) : VK_NEXT;
    }
    g_cfg.debugLog               = rdInt("debug_log", 1) != 0;

    if (g_cfg.maxConcurrentArrests < 1) g_cfg.maxConcurrentArrests = 1;
    if (g_cfg.maxConcurrentArrests > 4) g_cfg.maxConcurrentArrests = 4;
    if (g_cfg.copDetectRadius < 1.5f)   g_cfg.copDetectRadius = 1.5f;
    if (g_cfg.standoffConfirmMs < 500)  g_cfg.standoffConfirmMs = 500;
    if (g_cfg.arrestTimeoutMs < 5000)   g_cfg.arrestTimeoutMs = 5000;
    if (g_cfg.nativeArrestAnimCapMs < 2000)  g_cfg.nativeArrestAnimCapMs = 2000;
    if (g_cfg.nativeArrestAnimCapMs > 25000) g_cfg.nativeArrestAnimCapMs = 25000;
    if (g_cfg.nativeArrestPairWaitMs < 800)  g_cfg.nativeArrestPairWaitMs = 800;
    if (g_cfg.nativeArrestPairWaitMs > 6000) g_cfg.nativeArrestPairWaitMs = 6000;
    if (g_cfg.nativeArrestStartDist < 0.8f)  g_cfg.nativeArrestStartDist = 0.8f;
    if (g_cfg.nativeArrestStartDist > 2.5f)  g_cfg.nativeArrestStartDist = 2.5f;
    if (g_cfg.searchCruiserRadius < 15.0f) g_cfg.searchCruiserRadius = 15.0f;
    if (g_cfg.backupSpawnDistance < 35.0f) g_cfg.backupSpawnDistance = 35.0f;
    if (g_cfg.backupDriveSpeed < 6.0f)  g_cfg.backupDriveSpeed = 6.0f;
    if (g_cfg.departDriveSpeed < 6.0f)  g_cfg.departDriveSpeed = 6.0f;
    if (g_cfg.nativeNonLethalRadius < 20.0f)  g_cfg.nativeNonLethalRadius = 20.0f;
    if (g_cfg.nativeNonLethalRadius > 140.0f) g_cfg.nativeNonLethalRadius = 140.0f;
    if (g_cfg.missionGuardResumeDelayMs < 0) g_cfg.missionGuardResumeDelayMs = 0;
    if (g_cfg.missionGuardResumeDelayMs > 10000) g_cfg.missionGuardResumeDelayMs = 10000;
    g_missionGuard.enabled = g_cfg.missionGuardEnabled;
    g_missionGuard.resumeDelayMs = static_cast<DWORD>(g_cfg.missionGuardResumeDelayMs);

    if (g_cfg.debugLog) {
        g_logFile = fopen(g_logPath, "w");
    }
}

// ============================================================================
// Native Invocation Wrappers (Verified Parameter Layouts)
// ============================================================================
static inline void PushEntity(const EntityRef& e) {
    vh::nativePush64(e.lo);
    vh::nativePush64(e.hi);
}

static inline void PushInt(int v) {
    vh::nativePush64(static_cast<uint64_t>(static_cast<int64_t>(v)));
}

static inline void PushFloat(float f) {
    uint32_t u = 0;
    memcpy(&u, &f, sizeof(u));
    vh::nativePush64(static_cast<uint64_t>(u));
}

static inline void PushVec3(const Vec3& v) {
    uint32_t ux = 0, uy = 0, uz = 0;
    memcpy(&ux, &v.x, 4);
    memcpy(&uy, &v.y, 4);
    memcpy(&uz, &v.z, 4);
    vh::nativePush64((static_cast<uint64_t>(uy) << 32) | static_cast<uint64_t>(ux));
    vh::nativePush64(static_cast<uint64_t>(uz));
}

static inline EntityRef CallEntity0(uint64_t h) {
    vh::nativeInit(h);
    uint64_t* r = vh::nativeCall();
    return r ? EntityRef{r[0], r[1]} : EntityRef{0, 0};
}

static inline EntityRef CallEntityE(uint64_t h, const EntityRef& e) {
    vh::nativeInit(h);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r ? EntityRef{r[0], r[1]} : EntityRef{0, 0};
}

static inline bool CallBoolE(uint64_t h, const EntityRef& e) {
    vh::nativeInit(h);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r && (static_cast<uint8_t>(r[0] & 0xFF) != 0);
}

static inline bool CallBoolEE(uint64_t h, const EntityRef& e0, const EntityRef& e1) {
    vh::nativeInit(h);
    PushEntity(e0);
    PushEntity(e1);
    uint64_t* r = vh::nativeCall();
    return r && (static_cast<uint8_t>(r[0] & 0xFF) != 0);
}

static inline bool CallBoolEI(uint64_t h, const EntityRef& e, int p1) {
    vh::nativeInit(h);
    PushEntity(e);
    PushInt(p1);
    uint64_t* r = vh::nativeCall();
    return r && (static_cast<uint8_t>(r[0] & 0xFF) != 0);
}

static inline int CallIntE(uint64_t h, const EntityRef& e) {
    vh::nativeInit(h);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int>(static_cast<int32_t>(r[0])) : 0;
}

static inline uint32_t CallU32E(uint64_t h, const EntityRef& e) {
    vh::nativeInit(h);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<uint32_t>(r[0] & 0xFFFFFFFFULL) : 0u;
}

static inline uint64_t CallU64E(uint64_t h, const EntityRef& e) {
    vh::nativeInit(h);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r ? r[0] : 0ULL;
}

static inline float CallFloatE(uint64_t h, const EntityRef& e) {
    vh::nativeInit(h);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    if (!r) return 0.0f;
    uint32_t u = static_cast<uint32_t>(r[0]);
    float f = 0.0f;
    memcpy(&f, &u, 4);
    return f;
}

static inline Vec3 Native_GetEntityCoords(const EntityRef& e) {
    vh::nativeInit(N_GET_ENTITY_COORDS);
    PushEntity(e);
    vh::nativePush64(1ULL);
    uint64_t* r = vh::nativeCall();
    Vec3 out{0.0f, 0.0f, 0.0f};
    if (!r) return out;
    uint32_t ux = static_cast<uint32_t>(r[0] & 0xFFFFFFFFULL);
    uint32_t uy = static_cast<uint32_t>(r[0] >> 32);
    uint32_t uz = static_cast<uint32_t>(r[1] & 0xFFFFFFFFULL);
    memcpy(&out.x, &ux, 4);
    memcpy(&out.y, &uy, 4);
    memcpy(&out.z, &uz, 4);
    return out;
}

static inline Vec3 Native_GetEntityForwardVector(const EntityRef& e) {
    vh::nativeInit(N_GET_ENTITY_FORWARD_VECTOR);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    Vec3 out{0.0f, 1.0f, 0.0f};
    if (!r) return out;
    uint32_t ux = static_cast<uint32_t>(r[0] & 0xFFFFFFFFULL);
    uint32_t uy = static_cast<uint32_t>(r[0] >> 32);
    uint32_t uz = static_cast<uint32_t>(r[1] & 0xFFFFFFFFULL);
    memcpy(&out.x, &ux, 4);
    memcpy(&out.y, &uy, 4);
    memcpy(&out.z, &uz, 4);
    return out;
}

static inline void Native_SetCanLawArrest(const EntityRef& ped, bool canArrest) {
    if (!ped.valid()) return;
    vh::nativeInit(N_SET_CAN_LAW_ARREST_PED);
    PushEntity(ped);
    vh::nativePush64(canArrest ? 1ULL : 0ULL);
    vh::nativeCall();
}

static inline void Native_SetEntityVisible(const EntityRef& e, bool visible) {
    if (!e.valid()) return;
    vh::nativeInit(N_SET_ENTITY_VISIBLE);
    PushEntity(e);
    vh::nativePush64(visible ? 1ULL : 0ULL);
    vh::nativeCall();
}

static inline void Native_SetEntityAlpha(const EntityRef& e, int alpha, bool skin = false) {
    if (!e.valid()) return;
    vh::nativeInit(N_SET_ENTITY_ALPHA);
    PushEntity(e);
    PushInt(alpha);
    vh::nativePush64(skin ? 1ULL : 0ULL);
    vh::nativeCall();
}

static inline void Native_RequestModel(uint64_t modelKey) {
    if (modelKey == 0ULL) return;
    vh::nativeInit(N_REQUEST_MODEL);
    vh::nativePush64(modelKey);
    vh::nativeCall();
}

static inline bool Native_HasModelLoaded(uint64_t modelKey) {
    if (modelKey == 0ULL) return false;
    vh::nativeInit(N_HAS_MODEL_LOADED);
    vh::nativePush64(modelKey);
    uint64_t* r = vh::nativeCall();
    return r && ((r[0] & 0xFF) != 0);
}

static inline void Native_SetModelAsNoLongerNeeded(uint64_t modelKey) {
    if (modelKey == 0ULL) return;
    vh::nativeInit(N_SET_MODEL_AS_NO_LONGER_NEEDED);
    vh::nativePush64(modelKey);
    vh::nativeCall();
}

[[maybe_unused]] static bool EnsureModelLoaded(uint64_t modelKey, DWORD maxWaitMs, bool& outRequested) {
    outRequested = false;
    if (modelKey == 0ULL) return false;
    if (Native_HasModelLoaded(modelKey)) return true;
    Native_RequestModel(modelKey);
    outRequested = true;
    DWORD startMs = GetTickCount();
    while (!g_shutdown.load(std::memory_order_acquire) &&
           (GetTickCount() - startMs) < maxWaitMs) {
        vh::scriptWait(50);
        if (Native_HasModelLoaded(modelKey)) return true;
    }
    return Native_HasModelLoaded(modelKey);
}

static inline bool Native_HasEntityBeenDamagedByEntity(const EntityRef& victim, const EntityRef& attacker) {
    vh::nativeInit(N_HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY);
    PushEntity(victim);
    PushEntity(attacker);
    vh::nativePush64(1ULL);
    vh::nativePush64(1ULL);
    uint64_t* r = vh::nativeCall();
    return r && ((r[0] & 0xFF) != 0);
}

static inline void Native_ClearEntityLastDamageEntity(const EntityRef& e) {
    vh::nativeInit(N_CLEAR_ENTITY_LAST_DAMAGE_ENTITY);
    PushEntity(e);
    vh::nativeCall();
}

static inline bool Native_IsPedInAnyVehicle(const EntityRef& ped, bool atGetIn) {
    vh::nativeInit(N_IS_PED_IN_ANY_VEHICLE);
    PushEntity(ped);
    vh::nativePush64(atGetIn ? 1ULL : 0ULL);
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall();
    return r && ((r[0] & 0xFF) != 0);
}

static inline bool Native_IsLawIncidentActive(const EntityRef& e) {
    vh::nativeInit(N_IS_LAW_INCIDENT_ACTIVE);
    PushEntity(e);
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall();
    return r && ((r[0] & 0xFF) != 0);
}

static bool IsNativeAvailable(uint64_t hash) {
    static uint64_t s_keys[64] = {};
    static uint8_t  s_vals[64] = {};
    static int      s_count    = 0;
    for (int i = 0; i < s_count; ++i) {
        if (s_keys[i] == hash) return s_vals[i] != 0;
    }
    bool avail = vh::nativeExists ? (vh::nativeExists(hash) != 0) : true;
    if (s_count < 64) {
        s_keys[s_count] = hash;
        s_vals[s_count] = avail ? 1u : 0u;
        ++s_count;
    }
    return avail;
}

static inline uint32_t Native_GetCurrentPedWeapon(const EntityRef& ped) {
    if (!IsNativeAvailable(N_GET_CURRENT_PED_WEAPON)) return 0u;
    uint64_t outWeapon = 0ULL;
    vh::nativeInit(N_GET_CURRENT_PED_WEAPON);
    PushEntity(ped);
    vh::nativePush64(reinterpret_cast<uint64_t>(&outWeapon));
    PushInt(0);
    PushInt(0);
    vh::nativeCall();
    return static_cast<uint32_t>(outWeapon);
}

static inline bool Native_HasPedGotWeapon(const EntityRef& ped, uint32_t weaponHash) {
    if (!ped.valid() || weaponHash == 0u || !IsNativeAvailable(N_HAS_PED_GOT_WEAPON)) return false;
    vh::nativeInit(N_HAS_PED_GOT_WEAPON);
    PushEntity(ped);
    vh::nativePush64(static_cast<uint64_t>(weaponHash));
    PushInt(0);
    vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall();
    return r && (static_cast<uint32_t>(r[0]) != 0u);
}

static bool IsHoldingDeadlyMelee(const EntityRef& ped) {
    uint32_t w = Native_GetCurrentPedWeapon(ped);
    if (w == 0u) return false;
    for (int i = 0; i < 12; ++i) {
        if (w == DEADLY_MELEE_WEAPONS[i]) return true;
    }
    return false;
}

static inline int32_t Native_GetWantedIncidentForPed(const EntityRef& ped, uint32_t factionHash, bool unk) {
    if (!IsNativeAvailable(N_GET_WANTED_INCIDENT_FOR_PED)) return -1;
    vh::nativeInit(N_GET_WANTED_INCIDENT_FOR_PED);
    PushEntity(ped);
    PushInt(static_cast<int>(factionHash));
    PushInt(unk ? 1 : 0);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int32_t>(r[0]) : -1;
}

static inline void Native_SetWantedAiCombatInfo(int32_t incidentId, uint32_t combatHash) {
    if (!IsNativeAvailable(N_SET_WANTED_AI_COMBAT_INFO)) return;
    vh::nativeInit(N_SET_WANTED_AI_COMBAT_INFO);
    PushInt(incidentId);
    PushInt(static_cast<int>(combatHash));
    vh::nativeCall();
}

static inline void Native_SetPedCombatStyle(const EntityRef& cop, uint32_t styleHash, int slot, float duration) {
    if (!IsNativeAvailable(N_SET_PED_COMBAT_STYLE)) return;
    vh::nativeInit(N_SET_PED_COMBAT_STYLE);
    PushEntity(cop);
    PushInt(static_cast<int>(styleHash));
    PushInt(slot);
    PushFloat(duration);
    vh::nativeCall();
}

static inline void Native_ClearPedCombatStyle(const EntityRef& cop, int slot) {
    if (!IsNativeAvailable(N_CLEAR_PED_COMBAT_STYLE)) return;
    vh::nativeInit(N_CLEAR_PED_COMBAT_STYLE);
    PushEntity(cop);
    PushInt(slot);
    vh::nativeCall();
}

static inline void Native_SetPedCombatStyleMod(const EntityRef& cop, uint32_t modHash, float duration) {
    if (!IsNativeAvailable(N_SET_PED_COMBAT_STYLE_MOD)) return;
    vh::nativeInit(N_SET_PED_COMBAT_STYLE_MOD);
    PushEntity(cop);
    PushInt(static_cast<int>(modHash));
    PushFloat(duration);
    vh::nativeCall();
}

static inline void Native_ClearPedCombatStyleMod(const EntityRef& cop, uint32_t modHash) {
    if (!IsNativeAvailable(N_CLEAR_PED_COMBAT_STYLE_MOD)) return;
    vh::nativeInit(N_CLEAR_PED_COMBAT_STYLE_MOD);
    PushEntity(cop);
    PushInt(static_cast<int>(modHash));
    vh::nativeCall();
}

static inline void Native_TaskArrestPed(const EntityRef& cop, const EntityRef& sus) {
    if (!IsNativeAvailable(N_TASK_ARREST_PED)) return;
    vh::nativeInit(N_TASK_ARREST_PED);
    PushEntity(cop);
    PushEntity(sus);
    vh::nativeCall();
}

static inline void Native_ReportCrime(const EntityRef& susRef, const Vec3& coords, uint32_t crimeHash) {
    if (!susRef.valid() || !IsNativeAvailable(N_LAW_REPORT_CRIME)) return;
    alignas(16) uint8_t buf[0x110] = {};
    memcpy(buf + 0x20, &coords.x, sizeof(float));
    memcpy(buf + 0x24, &coords.y, sizeof(float));
    memcpy(buf + 0x28, &coords.z, sizeof(float));
    memcpy(buf + 0x30, &crimeHash, sizeof(uint32_t));
    memcpy(buf + 0x34, &susRef, sizeof(susRef));
    int32_t mode = 2;
    memcpy(buf + 0x94, &mode, sizeof(int32_t));
    buf[0x9A] = 1;
    buf[0x9F] = 1;
    buf[0xA2] = 1;
    buf[0xA5] = 1;
    vh::nativeInit(N_LAW_REPORT_CRIME);
    vh::nativePush64(reinterpret_cast<uint64_t>(buf + 0x08));
    vh::nativeCall();
}

static inline int32_t Native_CreateLawDispatch(const EntityRef& susRef, const Vec3& coords, uint32_t combatHash) {
    if (!susRef.valid() || !IsNativeAvailable(N_CREATE_LAW_DISPATCH_RESPONSE_FOR_COORDS)) return -1;
    uint64_t xy = 0, z0 = 0;
    memcpy(&xy, &coords.x, sizeof(float));
    memcpy(reinterpret_cast<uint8_t*>(&xy) + 4, &coords.y, sizeof(float));
    memcpy(&z0, &coords.z, sizeof(float));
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

static inline void Native_SetPedConfigFlag(const EntityRef& ped, int flagId, bool val) {
    if (!IsNativeAvailable(N_SET_PED_CONFIG_FLAG)) return;
    vh::nativeInit(N_SET_PED_CONFIG_FLAG);
    PushEntity(ped);
    PushInt(flagId);
    PushInt(val ? 1 : 0);
    vh::nativeCall();
}

static inline void Native_SetPedNoLongerNeeded(EntityRef ref) {
    if (!ref.valid()) return;
    EntityRef copy = ref;
    vh::nativeInit(N_SET_PED_AS_NO_LONGER_NEEDED);
    vh::nativePush64(reinterpret_cast<uint64_t>(&copy));
    vh::nativeCall();
    if ((copy.lo | copy.hi) != 0ULL && g_buildVerified && g_gameBase > 0x10000ULL) {
        safe_entity_release::ReleaseIfStillMission(g_gameBase, ref.lo, ref.hi);
    }
}

static inline void Native_SetVehicleNoLongerNeeded(EntityRef ref) {
    if (!ref.valid()) return;
    EntityRef copy = ref;
    vh::nativeInit(N_SET_VEHICLE_AS_NO_LONGER_NEEDED);
    vh::nativePush64(reinterpret_cast<uint64_t>(&copy));
    vh::nativeCall();
    if ((copy.lo | copy.hi) != 0ULL && g_buildVerified && g_gameBase > 0x10000ULL) {
        safe_entity_release::ReleaseIfStillMission(g_gameBase, ref.lo, ref.hi);
    }
}

static inline void Native_SetEnableHandcuffs(const EntityRef& ped, bool enable, bool p2 = false) {
    vh::nativeInit(N_SET_ENABLE_HANDCUFFS);
    PushEntity(ped);
    vh::nativePush64(enable ? 1ULL : 0ULL);
    vh::nativePush64(p2 ? 1ULL : 0ULL);
    vh::nativeCall();
}

static inline void Native_SetPedFleeAttributes(const EntityRef& ped, int attr, bool val) {
    vh::nativeInit(N_SET_PED_FLEE_ATTRIBUTES);
    PushEntity(ped);
    PushInt(attr);
    vh::nativePush64(val ? 1ULL : 0ULL);
    vh::nativeCall();
}

static inline void Native_SetPedCombatAttributes(const EntityRef& ped, int attrId, bool enable) {
    if (!ped.valid() || !IsNativeAvailable(N_SET_PED_COMBAT_ATTRIBUTES)) return;
    vh::nativeInit(N_SET_PED_COMBAT_ATTRIBUTES);
    PushEntity(ped);
    PushInt(attrId);
    vh::nativePush64(enable ? 1ULL : 0ULL);
    vh::nativeCall();
}

static inline void Native_SetPedCombatAbility(const EntityRef& ped, int level) {
    if (!ped.valid() || !IsNativeAvailable(N_SET_PED_COMBAT_ABILITY)) return;
    vh::nativeInit(N_SET_PED_COMBAT_ABILITY);
    PushEntity(ped);
    PushInt(level);
    vh::nativeCall();
}

static inline void Native_SetPedRelGroup(const EntityRef& ped, uint32_t groupHash) {
    vh::nativeInit(N_SET_PED_RELATIONSHIP_GROUP_HASH);
    PushEntity(ped);
    vh::nativePush64(static_cast<uint64_t>(groupHash));
    vh::nativeCall();
}

static inline void Native_SetBlockingNonTempEvents(const EntityRef& ped, bool val) {
    vh::nativeInit(N_SET_BLOCKING_NON_TEMP_EVENTS);
    PushEntity(ped);
    vh::nativePush64(val ? 1ULL : 0ULL);
    vh::nativeCall();
}

static inline void Native_SetPedKeepTask(const EntityRef& ped, bool val) {
    vh::nativeInit(N_SET_PED_KEEP_TASK);
    PushEntity(ped);
    vh::nativePush64(val ? 1ULL : 0ULL);
    vh::nativeCall();
}

static inline void Native_ClearPedTasks(const EntityRef& ped, bool immediately = false) {
    vh::nativeInit(N_CLEAR_PED_TASKS);
    PushEntity(ped);
    vh::nativePush64(immediately ? 1ULL : 0ULL);
    vh::nativeCall();
}

static inline void Native_ClearPedTasksImmediately(const EntityRef& ped, bool p1 = true, bool resetLocomotion = true) {
    if (!ped.valid()) return;
    vh::nativeInit(N_CLEAR_PED_TASKS_IMMEDIATELY);
    PushEntity(ped);
    vh::nativePush64(p1 ? 1ULL : 0ULL);
    vh::nativePush64(resetLocomotion ? 1ULL : 0ULL);
    vh::nativeCall();
}

static inline void Native_TaskKnockedOutSetDuration(const EntityRef& ped, int durationMs) {
    if (!ped.valid()) return;
    vh::nativeInit(N_TASK_KNOCKED_OUT_SET_DURATION);
    PushEntity(ped);
    PushInt(durationMs);
    vh::nativeCall();
}

static inline void Native_RequestPedGetUp(const EntityRef& ped, int getUpSetHash = 0,
                                          int clipSetHash = 0, int clipHash = 0,
                                          float blendDuration = 0.125f) {
    if (!ped.valid()) return;
    vh::nativeInit(N_REQUEST_PED_GET_UP);
    PushEntity(ped);
    PushInt(getUpSetHash);
    PushInt(clipSetHash);
    PushInt(clipHash);
    PushFloat(blendDuration);
    vh::nativeCall();
}

static inline void Native_SetEntityInvincible(const EntityRef& e, bool invincible) {
    if (!e.valid()) return;
    vh::nativeInit(N_SET_ENTITY_INVINCIBLE);
    PushEntity(e);
    vh::nativePush64(invincible ? 1ULL : 0ULL);
    vh::nativeCall();
}

static inline uint32_t Native_GetDefaultUnarmedWeaponHash(const EntityRef& ped) {
    if (!ped.valid()) return WEAPON_UNARMED_FALLBACK;
    vh::nativeInit(N_GET_DEFAULT_UNARMED_WEAPON_HASH);
    PushEntity(ped);
    uint64_t* r = vh::nativeCall();
    uint32_t h = r ? static_cast<uint32_t>(r[0]) : 0u;
    return (h != 0u) ? h : WEAPON_UNARMED_FALLBACK;
}

// Verified 8-slot layout at 0x144A8ECA0 -> 0x144AA2E50:
//   ped(2), weaponHash(u32), forceInHand(bool), attachPoint(int 0), p4(bool false), p5(bool false), p6(int 0)
static inline void Native_SetCurrentPedWeapon(const EntityRef& ped, uint32_t weaponHash, bool forceInHand) {
    if (!ped.valid() || weaponHash == 0u) return;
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

static inline uint32_t HolsterCopToUnarmed(const EntityRef& copRef) {
    uint32_t unarmedHash = Native_GetDefaultUnarmedWeaponHash(copRef);
    Native_SetCurrentPedWeapon(copRef, unarmedHash, true);
    return unarmedHash;
}

static inline void Native_TaskStandStill(const EntityRef& ped, int durationMs) {
    vh::nativeInit(N_TASK_STAND_STILL);
    PushEntity(ped);
    PushInt(durationMs);
    vh::nativeCall();
}

static inline void Native_TaskTurnToFaceEntity(const EntityRef& ped, const EntityRef& target, int durationMs) {
    vh::nativeInit(N_TASK_TURN_PED_TO_FACE_ENTITY);
    PushEntity(ped);
    PushEntity(target);
    PushInt(durationMs);
    PushInt(0);
    PushFloat(0.0f);
    vh::nativeCall();
}

static inline void Native_TaskAchieveHeading(const EntityRef& ped, float headingRad, int timeoutMs) {
    vh::nativeInit(N_TASK_ACHIEVE_HEADING);
    PushEntity(ped);
    PushFloat(headingRad);
    PushInt(timeoutMs);
    vh::nativeCall();
}

static inline void Native_TaskGoToEntity(const EntityRef& ped, const EntityRef& target,
                                         int timeoutMs, float stopRange, float speed) {
    vh::nativeInit(N_TASK_GO_TO_ENTITY);
    PushEntity(ped);
    PushEntity(target);
    PushInt(timeoutMs);
    PushFloat(stopRange);
    PushFloat(speed);
    vh::nativeCall();
}

// Verified 80-byte packed by-value struct (VISE-main ped-flags-anims-tasks-1.0.2.1.md §5.3)
struct GoStraightToCoordParams {
    float    x, y, z, pad0;          // +0x00 (args+0x10)
    float    moveBlendRatio;         // +0x10 (args+0x20): walk=1.0f, run=2.0f, sprint=3.0f
    int32_t  timeoutMs;              // +0x14 (args+0x24): MUST be -1 or > 0
    uint8_t  bStopAtEnd;             // +0x18 (args+0x28)
    uint8_t  pad1[3];                // +0x19..+0x1B
    float    distanceToSlide;        // +0x1C (args+0x2C)
    float    targetHeadingRad;       // +0x20 (args+0x30)
    uint32_t lookAtEnt[4];           // +0x24 (args+0x34): 16B EntityRef (lo, hi)
    uint8_t  pad2[12];               // +0x34..+0x3F
    float    lookAtX, lookAtY, lookAtZ, pad3; // +0x40 (args+0x50)
};
static_assert(sizeof(GoStraightToCoordParams) == 0x50, "GoStraightToCoordParams must be 80 bytes");

static inline void Native_TaskGoStraightToCoord(const EntityRef& ped, const Vec3& pos,
                                                float moveBlendRatio, int32_t timeoutMs,
                                                bool stopAtEnd, float distanceToSlide,
                                                const EntityRef& lookAtEnt) {
    GoStraightToCoordParams p{};
    p.x = pos.x;
    p.y = pos.y;
    p.z = pos.z;
    p.moveBlendRatio = moveBlendRatio;
    p.timeoutMs = (timeoutMs == 0) ? -1 : timeoutMs;
    p.bStopAtEnd = stopAtEnd ? 1 : 0;
    p.distanceToSlide = distanceToSlide;
    if (lookAtEnt.valid()) {
        memcpy(&p.lookAtEnt[0], &lookAtEnt.lo, 8);
        memcpy(&p.lookAtEnt[2], &lookAtEnt.hi, 8);
    }
    uint64_t cells[10] = {};
    memcpy(cells, &p, sizeof(p));
    vh::nativeInit(N_TASK_GO_STRAIGHT_TO_COORD);
    PushEntity(ped);
    for (int i = 0; i < 10; ++i) vh::nativePush64(cells[i]);
    vh::nativeCall();
}

static inline int Native_CreateLawDispatchResponseForCoords(const EntityRef& anchorPed, const Vec3& coords) {
    vh::nativeInit(N_CREATE_LAW_DISPATCH_RESPONSE_FOR_COORDS);
    PushEntity(anchorPed);
    PushVec3(coords);
    PushInt(0);
    PushInt(0);
    PushInt(0);
    PushInt(0);
    PushInt(0);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int>(static_cast<int32_t>(r[0])) : -1;
}

static inline void Native_DeleteIncident(int incidentId) {
    if (incidentId < 0) return;
    vh::nativeInit(N_DELETE_INCIDENT);
    PushInt(incidentId);
    vh::nativeCall();
}

static inline bool Native_IsIncidentValid(int32_t incId, int32_t includeEnded = 0) {
    if (incId < 0) return false;
    vh::nativeInit(N_IS_INCIDENT_VALID);
    PushInt(incId);
    PushInt(includeEnded);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static inline void Native_SetIncidentDispatchEnabled(int32_t incId, bool enable) {
    if (incId < 0) return;
    vh::nativeInit(N_SET_INCIDENT_DISPATCH_ENABLED);
    PushInt(incId);
    PushInt(enable ? 1 : 0);
    vh::nativeCall();
}

static inline int32_t Native_CreateIncidentWithPed(const EntityRef& ped) {
    if (!ped.valid()) return -1;
    vh::nativeInit(N_CREATE_INCIDENT_WITH_PED);
    PushEntity(ped);
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int32_t>(r[0]) : -1;
}

static inline void Native_SetEntityHealth(const EntityRef& e, int32_t hp) {
    if (!e.valid()) return;
    vh::nativeInit(N_SET_ENTITY_HEALTH);
    PushEntity(e);
    PushInt(hp);
    PushEntity(EntityRef{0, 0});
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    vh::nativeCall();
}

static inline int32_t Native_GetEntityHealth(const EntityRef& e) {
    if (!e.valid() || !IsNativeAvailable(N_GET_ENTITY_HEALTH)) return 0;
    return CallIntE(N_GET_ENTITY_HEALTH, e);
}

static inline int32_t Native_GetPedMaxHealth(const EntityRef& ped) {
    if (!ped.valid() || !IsNativeAvailable(N_GET_PED_MAX_HEALTH)) return 0;
    return CallIntE(N_GET_PED_MAX_HEALTH, ped);
}

[[maybe_unused]] static inline void Native_SetPedMaxHealth(const EntityRef& ped, int32_t maxHp) {
    if (!ped.valid() || !IsNativeAvailable(N_SET_PED_MAX_HEALTH)) return;
    vh::nativeInit(N_SET_PED_MAX_HEALTH);
    PushEntity(ped);
    PushInt(maxHp);
    vh::nativeCall();
}

[[maybe_unused]] static inline void Native_SetEntityMaxHealth(const EntityRef& e, int32_t maxHp) {
    if (!e.valid() || !IsNativeAvailable(N_SET_ENTITY_MAX_HEALTH)) return;
    vh::nativeInit(N_SET_ENTITY_MAX_HEALTH);
    PushEntity(e);
    PushInt(maxHp);
    vh::nativeCall();
}

static inline void Native_SetPedHeadshotDamageMultiplier(const EntityRef& ped, float mult) {
    if (!ped.valid() || !IsNativeAvailable(N_SET_PED_HEADSHOT_DAMAGE_MULTIPLIER)) return;
    vh::nativeInit(N_SET_PED_HEADSHOT_DAMAGE_MULTIPLIER);
    PushEntity(ped);
    PushFloat(mult);
    vh::nativeCall();
}

[[maybe_unused]] static inline void Native_SetPedDiesWhenInjured(const EntityRef& ped, bool dies) {
    if (!ped.valid() || !IsNativeAvailable(N_SET_PED_DIES_WHEN_INJURED)) return;
    vh::nativeInit(N_SET_PED_DIES_WHEN_INJURED);
    PushEntity(ped);
    vh::nativePush64(dies ? 1ULL : 0ULL);
    vh::nativeCall();
}

static inline void Native_DisablePedInjuredOnGroundBehaviour(const EntityRef& ped) {
    if (!ped.valid() || !IsNativeAvailable(N_DISABLE_PED_INJURED_ON_GROUND_BEHAVIOUR)) return;
    vh::nativeInit(N_DISABLE_PED_INJURED_ON_GROUND_BEHAVIOUR);
    PushEntity(ped);
    vh::nativeCall();
}

static inline void Native_SetPedCanRagdoll(const EntityRef& ped, bool canRagdoll) {
    if (!ped.valid() || !IsNativeAvailable(N_SET_PED_CAN_RAGDOLL)) return;
    vh::nativeInit(N_SET_PED_CAN_RAGDOLL);
    PushEntity(ped);
    vh::nativePush64(canRagdoll ? 1ULL : 0ULL);
    vh::nativeCall();
}

static inline void Native_SetPedToDisableRagdoll(const EntityRef& ped, bool disable) {
    if (!ped.valid() || !IsNativeAvailable(N_SET_PED_TO_DISABLE_RAGDOLL)) return;
    vh::nativeInit(N_SET_PED_TO_DISABLE_RAGDOLL);
    PushEntity(ped);
    vh::nativePush64(disable ? 1ULL : 0ULL);
    vh::nativeCall();
}

static inline void Native_SetRagdollBlockingFlags(const EntityRef& ped, int32_t flags) {
    if (!ped.valid() || !IsNativeAvailable(N_SET_RAGDOLL_BLOCKING_FLAGS)) return;
    vh::nativeInit(N_SET_RAGDOLL_BLOCKING_FLAGS);
    PushEntity(ped);
    PushInt(flags);
    vh::nativeCall();
}

[[maybe_unused]] static inline void Native_SetBlockPedReactions(const EntityRef& ped, bool block) {
    if (!ped.valid() || !IsNativeAvailable(N_SET_BLOCK_PED_REACTIONS)) return;
    vh::nativeInit(N_SET_BLOCK_PED_REACTIONS);
    PushEntity(ped);
    vh::nativePush64(block ? 1ULL : 0ULL);
    vh::nativeCall();
}

static inline void Native_SetPedInfiniteAmmoAll(const EntityRef& ped, bool enable) {
    if (!ped.valid() || !IsNativeAvailable(N_SET_PED_INFINITE_AMMO_ALL)) return;
    vh::nativeInit(N_SET_PED_INFINITE_AMMO_ALL);
    PushEntity(ped);
    vh::nativePush64(enable ? 1ULL : 0ULL);
    vh::nativeCall();
}

static inline void Native_SetPedInfiniteAmmoClip(const EntityRef& ped, bool enable) {
    if (!ped.valid() || !IsNativeAvailable(N_SET_PED_INFINITE_AMMO_CLIP)) return;
    vh::nativeInit(N_SET_PED_INFINITE_AMMO_CLIP);
    PushEntity(ped);
    vh::nativePush64(enable ? 1ULL : 0ULL);
    vh::nativeCall();
}

static inline bool Native_AddRelationshipGroup(uint32_t nameHash, uint32_t* outHash) {
    if (!outHash || !IsNativeAvailable(N_ADD_RELATIONSHIP_GROUP)) return false;
    vh::nativeInit(N_ADD_RELATIONSHIP_GROUP);
    vh::nativePush64(static_cast<uint64_t>(nameHash));
    vh::nativePush64(reinterpret_cast<uint64_t>(outHash));
    uint64_t* r = vh::nativeCall();
    return r && (static_cast<int32_t>(r[0]) != 0);
}

static inline void Native_SetRelationshipBetweenGroups(int rel, uint32_t g1, uint32_t g2) {
    if (!IsNativeAvailable(N_SET_RELATIONSHIP_BETWEEN_GROUPS)) return;
    vh::nativeInit(N_SET_RELATIONSHIP_BETWEEN_GROUPS);
    PushInt(rel);
    vh::nativePush64(static_cast<uint64_t>(g1));
    vh::nativePush64(static_cast<uint64_t>(g2));
    vh::nativeCall();
}

static inline void Native_TaskCombatHatedTargets(const EntityRef& ped, float radius) {
    if (!ped.valid() || !IsNativeAvailable(N_TASK_COMBAT_HATED_TARGETS)) return;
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

static inline bool GiveWeaponViaVise(const EntityRef& ped, uint32_t weaponHash, uint32_t ammoCount) {
    if (!ped.valid() || weaponHash == 0u) return false;
    bool ok = false;
    if (vh::giveItem) {
        EntityRef copy = ped;
        ok = (vh::giveItem(&copy, weaponHash, ammoCount) != 0);
    } else if (IsNativeAvailable(N_VISE_GIVE_ITEM)) {
        vh::nativeInit(N_VISE_GIVE_ITEM);
        PushEntity(ped);
        vh::nativePush64(static_cast<uint64_t>(weaponHash));
        vh::nativePush64(static_cast<uint64_t>(ammoCount));
        vh::nativePush64(2ULL);
        vh::nativeCall();
        ok = true;
    }
    Native_SetCurrentPedWeapon(ped, weaponHash, true);
    return ok;
}

static void MakeVirtualAnchorStealth(const EntityRef& e, bool invincible = true) {
    if (!e.valid() || !CallBoolE(N_DOES_ENTITY_EXIST, e)) return;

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

    Native_SetBlockingNonTempEvents(e, true);
}

static void DestroyVirtualAnchor(EntityRef& e) {
    if (!e.valid()) return;
    if (CallBoolE(N_DOES_ENTITY_EXIST, e)) {
        vh::nativeInit(N_SET_ENTITY_AS_MISSION_ENTITY);
        PushEntity(e);
        vh::nativePush64(1ULL);
        vh::nativePush64(1ULL);
        vh::nativeCall();

        EntityRef tmp = e;
        vh::nativeInit(N_DELETE_PED);
        vh::nativePush64(reinterpret_cast<uint64_t>(&tmp));
        vh::nativeCall();

        if (CallBoolE(N_DOES_ENTITY_EXIST, e)) {
            EntityRef tmp2 = e;
            vh::nativeInit(N_DELETE_ENTITY);
            vh::nativePush64(reinterpret_cast<uint64_t>(&tmp2));
            vh::nativeCall();
        }
        if (CallBoolE(N_DOES_ENTITY_EXIST, e) && g_buildVerified && g_gameBase > 0x10000ULL) {
            safe_entity_release::ReleaseIfStillMission(g_gameBase, e.lo, e.hi);
        }
    }
    e = EntityRef{0, 0};
}

static inline void Native_TaskEnterVehicle(const EntityRef& ped, const EntityRef& veh,
                                           int timeoutMs, int seat, float speed, int flag) {
    vh::nativeInit(N_TASK_ENTER_VEHICLE);
    PushEntity(ped);
    PushEntity(veh);
    PushInt(timeoutMs);
    PushInt(seat);
    PushFloat(speed);
    PushInt(flag);
    vh::nativeCall();
}

static inline void Native_SetPedIntoVehicle(const EntityRef& ped, const EntityRef& veh, int seat) {
    vh::nativeInit(N_SET_PED_INTO_VEHICLE);
    PushEntity(ped);
    PushEntity(veh);
    PushInt(seat);
    vh::nativeCall();
}

static inline void Native_TaskVehicleDriveToCoord(const EntityRef& ped, const EntityRef& veh,
                                                 const Vec3& coords, float speed,
                                                 uint32_t drivingStyle, float stopRange) {
    vh::nativeInit(N_TASK_VEHICLE_DRIVE_TO_COORD);
    PushEntity(ped);
    PushEntity(veh);
    PushVec3(coords);
    PushFloat(speed);
    PushInt(0);
    vh::nativePush64(0ULL);
    vh::nativePush64(static_cast<uint64_t>(drivingStyle));
    PushFloat(stopRange);
    PushFloat(1.0f);
    vh::nativeCall();
}

// Verified 10-slot layout at 0x1444C9390 -> 0x1444DA330:
//   ped(2), veh(2), coords(2), speed(1), stopRange(1), drivingStyle(1), useExistingNodes(bool,1)
static inline void Native_TaskVehicleDriveToCoordLongrange(const EntityRef& ped, const EntityRef& veh,
                                                          const Vec3& coords, float speed,
                                                          float stopRange, uint32_t drivingStyle) {
    vh::nativeInit(N_TASK_VEHICLE_DRIVE_TO_COORD_LONGRANGE);
    PushEntity(ped);
    PushEntity(veh);
    PushVec3(coords);
    PushFloat(speed);
    PushFloat(stopRange);
    PushInt(static_cast<int>(drivingStyle));
    vh::nativePush64(0ULL);
    vh::nativeCall();
}

static inline void Native_TaskVehicleDriveWander(const EntityRef& ped, const EntityRef& veh,
                                                float speed, uint32_t drivingStyle) {
    vh::nativeInit(N_TASK_VEHICLE_DRIVE_WANDER);
    PushEntity(ped);
    PushEntity(veh);
    PushFloat(speed);
    vh::nativePush64(static_cast<uint64_t>(drivingStyle));
    vh::nativePush64(0ULL);
    vh::nativeCall();
}

static inline EntityRef Native_GetVehiclePedIsIn(const EntityRef& ped, bool includeLastVehicle) {
    if (!ped.valid()) return EntityRef{0, 0};
    vh::nativeInit(N_GET_VEHICLE_PED_IS_IN);
    PushEntity(ped);
    vh::nativePush64(includeLastVehicle ? 1ULL : 0ULL);
    uint64_t* r = vh::nativeCall();
    return r ? EntityRef{r[0], r[1]} : EntityRef{0, 0};
}

static inline void Native_BringVehicleToHalt(const EntityRef& veh, float stopDist, int durationSec) {
    if (!veh.valid()) return;
    if (durationSec <= 0 && durationSec != -1) durationSec = 15;
    vh::nativeInit(N_BRING_VEHICLE_TO_HALT);
    PushEntity(veh);
    PushFloat(stopDist);
    PushInt(durationSec);
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    vh::nativeCall();
}

static inline void Native_StopBringingVehicleToHalt(const EntityRef& veh) {
    if (!veh.valid()) return;
    vh::nativeInit(N_STOP_BRINGING_VEHICLE_TO_HALT);
    PushEntity(veh);
    vh::nativeCall();
}

static inline void Native_TaskVehicleTempAction(const EntityRef& driver, const EntityRef& veh,
                                                int action, int timeMs) {
    if (!driver.valid() || !veh.valid()) return;
    if (timeMs <= 0 && timeMs != -1) timeMs = 15000;
    vh::nativeInit(N_TASK_VEHICLE_TEMP_ACTION);
    PushEntity(driver);
    PushEntity(veh);
    PushInt(action);
    PushInt(timeMs);
    vh::nativeCall();
}

static inline void Native_TaskWanderStandard(const EntityRef& ped, float p1 = 10.0f, int p2 = 10) {
    if (!ped.valid()) return;
    vh::nativeInit(N_TASK_WANDER_STANDARD);
    PushEntity(ped);
    PushFloat(p1);
    PushInt(p2);
    vh::nativeCall();
}

static inline EntityRef Native_GetPedInVehicleSeat(const EntityRef& veh, int seat) {
    vh::nativeInit(N_GET_PED_IN_VEHICLE_SEAT);
    PushEntity(veh);
    PushInt(seat);
    uint64_t* r = vh::nativeCall();
    return r ? EntityRef{r[0], r[1]} : EntityRef{0, 0};
}

static inline int Native_GetVehicleModelSeats(uint64_t modelKey) {
    if (modelKey == 0ULL) return 0;
    vh::nativeInit(N_GET_VEHICLE_MODEL_NUMBER_OF_SEATS);
    vh::nativePush64(modelKey);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int>(static_cast<int32_t>(r[0])) : 0;
}

static inline void Native_SetVehicleDoorsLocked(const EntityRef& veh, int lockState) {
    vh::nativeInit(N_SET_VEHICLE_DOORS_LOCKED);
    PushEntity(veh);
    PushInt(lockState);
    vh::nativeCall();
}

static inline void Native_SetVehicleSiren(const EntityRef& veh, bool on) {
    vh::nativeInit(N_SET_VEHICLE_ACT_AS_IF_SIREN_ON);
    PushEntity(veh);
    vh::nativePush64(on ? 1ULL : 0ULL);
    vh::nativeCall();
}

static inline bool Native_GetClosestVehicleNodeWithHeading(const Vec3& nearPos, Vec3& outPos,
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

// ============================================================================
// Engine Helpers (Cop Detection, ECS Law Attach, C4A Pool Safety)
// ============================================================================
static bool IsPedACopFast(uint32_t pedHandle, const EntityRef& ref) {
    if (g_fnGetLawComp && g_fnIsPedACop && pedHandle != 0) {
        void* lawComp = g_fnGetLawComp(pedHandle);
        if (lawComp) return g_fnIsPedACop(lawComp, 0);
    }
    return CallBoolE(N_IS_PED_A_COP, ref);
}

static bool ReadC4APoolHeadroom() {
    if (!g_buildVerified) return true;
    uintptr_t poolPtr = 0, flagsPtr = 0;
    uint32_t count = 0, mask = 0;
    if (!SafeRead(g_gameBase + RVA_C4A_POOL, &poolPtr) || poolPtr <= 0x10000) return true;
    if (!SafeRead(poolPtr + 0x0C, &count) || count == 0 || count > 4096) return true;
    if (!SafeRead(poolPtr + 0x28, &flagsPtr) || flagsPtr <= 0x10000) return true;
    SafeRead(poolPtr + 0x30, &mask);

    uint32_t used = 0;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t fl = 0;
        if (SafeRead(flagsPtr + static_cast<uintptr_t>(i) * 4, &fl)) {
            if ((~fl & mask) == 0) ++used;
        }
    }
    return (used + 4u) < count;
}

static void CopyAnchorJurisdictionFromPlayer(uint32_t anchorHandle, uint32_t playerHandle) {
    if (!g_fnGetC4A || anchorHandle == 0 || playerHandle == 0) return;
    uintptr_t anchorC4A = reinterpret_cast<uintptr_t>(g_fnGetC4A(anchorHandle));
    uintptr_t playerC4A = reinterpret_cast<uintptr_t>(g_fnGetC4A(playerHandle));
    if (anchorC4A <= 0x10000 || playerC4A <= 0x10000) return;

    uint32_t anchorJ0 = 0;
    SafeRead(anchorC4A + 0xCC00, &anchorJ0);
    if (anchorJ0 == 0) {
        uint32_t pj0 = 0, pj1 = 0;
        if (SafeRead(playerC4A + 0xCC00, &pj0) && pj0 != 0) {
            *reinterpret_cast<uint32_t*>(anchorC4A + 0xCC00) = pj0;
        }
        if (SafeRead(playerC4A + 0xCC04, &pj1) && pj1 != 0) {
            *reinterpret_cast<uint32_t*>(anchorC4A + 0xCC04) = pj1;
        }
    }
}

static bool EnsureAnchorLawComponents(uintptr_t anchorObj, uint32_t anchorHandle, uint32_t playerHandle) {
    if (!g_buildVerified || anchorObj <= 0x10000 || anchorHandle == 0) return false;
    if (!g_fnHasC4A || !g_fnGetC4A || !g_fnAttachC4A || !g_fnHasC40 || !g_fnAttachC40) return false;

    void* ecsMgr = nullptr;
    if (!SafeRead(g_gameBase + RVA_PED_ECS_MGR, &ecsMgr) || !ecsMgr) return false;

    if (!g_fnHasC4A(anchorHandle)) {
        if (!ReadC4APoolHeadroom()) {
            LogMsg("[DISPATCH] C4A pool near capacity, skipping anchor attach");
            return false;
        }
        void* c4a = g_fnAttachC4A(ecsMgr, reinterpret_cast<void*>(anchorObj));
        if (!c4a) return false;
        *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(c4a) + 0xCC64) |= 0x02;
    }
    if (!g_fnHasC40(anchorHandle)) {
        g_fnAttachC40(ecsMgr, reinterpret_cast<void*>(anchorObj));
    }
    CopyAnchorJurisdictionFromPlayer(anchorHandle, playerHandle);
    return g_fnGetC4A(anchorHandle) != nullptr;
}

static bool IsEntityAlivePed(const EntityRef& ref) {
    return ref.valid() &&
           CallBoolE(N_DOES_ENTITY_EXIST, ref) &&
           !CallBoolE(N_IS_ENTITY_DEAD, ref) &&
           !CallBoolEI(N_IS_PED_DEAD_OR_DYING, ref, 0);
}

static uint32_t ResolveEntityHandle(const EntityRef& ref);

static bool IsPedInWritheSafe(const EntityRef& ref, uint32_t pedHandle) {
    if (!g_fnGetPedFlagsComp) return false;
    if (pedHandle == 0 && ref.valid()) pedHandle = ResolveEntityHandle(ref);
    if (pedHandle == 0) return false;
    void* comp = g_fnGetPedFlagsComp(pedHandle);
    if (!comp) return false;
    uint8_t flagsByte = 0;
    return SafeRead(reinterpret_cast<uintptr_t>(comp) + 0xE5D, &flagsByte) && ((flagsByte & 0x40) != 0);
}

static bool IsPedLethallyDown(const EntityRef& ref, uint32_t pedHandle = 0) {
    return IsPedInWritheSafe(ref, pedHandle) ||
           CallBoolE(N_IS_PED_FATALLY_INJURED, ref);
}

static bool IsPedNonLethalDown(const EntityRef& ref, uint32_t pedHandle = 0) {
    if (!IsEntityAlivePed(ref)) return false;
    if (IsPedLethallyDown(ref, pedHandle)) return false;
    // Root rule: plain ragdoll must NEVER be treated as a knockout that clears wanted.
    return CallBoolE(N_WAS_PED_KNOCKED_OUT, ref) ||
           CallBoolEI(N_IS_PED_BEING_STUNNED, ref, 0) ||
           CallBoolEI(N_GET_IS_TASK_ACTIVE, ref, TASK_ID_KNOCKED_OUT);
}

static bool IsEntityAliveVehicle(const EntityRef& ref) {
    return ref.valid() &&
           CallBoolE(N_DOES_ENTITY_EXIST, ref) &&
           !CallBoolE(N_IS_ENTITY_DEAD, ref);
}

static void ReleaseCopToFootPatrol(const EntityRef& copRef) {
    if (!IsEntityAlivePed(copRef)) return;
    Native_SetPedKeepTask(copRef, false);
    Native_SetBlockingNonTempEvents(copRef, false);
    Native_ClearPedTasks(copRef, false);
    Native_TaskWanderStandard(copRef, 10.0f, 10);
}

// ============================================================================
// Ped Pool Snapshot + Standoff Tracker + Handled Suspect History
// ============================================================================
static constexpr int MAX_PEDS           = 384;
static constexpr int MAX_STANDOFFS      = 32;
static constexpr int MAX_HANDLED        = 32;
static constexpr int MAX_RECENT_GUNMEN  = 32;
static constexpr int MAX_COP_VEH_TRACK  = 64;
static constexpr int MAX_ARRESTS        = 4;
static constexpr DWORD RECENT_GUNMAN_MEMORY_MS     = 60000; // 60s: avoid misclassifying downed ex-gunmen during prolonged shootouts
static constexpr DWORD COP_VEH_MEMORY_MS           = 180000; // 3 minutes
static constexpr DWORD HANDLED_RELEASE_COOLDOWN_MS = 15000u; // uncuffed release cooldown before re-arrest allowed

struct HandledSuspect {
    uint32_t handle    = 0;
    DWORD    markedMs  = 0;
    bool     permanent = false;
};

struct CopVehTrack {
    uint32_t  copHandle  = 0;
    EntityRef vehRef{};
    uint32_t  vehHandle  = 0;
    int       seat       = -99; // -1 driver, 0 front passenger, -2 other
    DWORD     lastSeenMs = 0;
};

struct RecentGunman {
    uint32_t handle = 0;
    DWORD    lastSeenArmedMs = 0;
};

static constexpr int   MAX_RECENT_WANTED       = 32;
static constexpr DWORD RECENT_WANTED_MEMORY_MS = 10000u; // catch NPCs whose wanted cleared ~96ms after tase

struct RecentWantedEntry {
    uint32_t handle       = 0;
    DWORD    lastWantedMs = 0;
    int      wantedLevel  = 0;
};

struct PedSnap {
    uintptr_t obj;
    uint32_t  handle;
    EntityRef ref;
    Vec3      pos;
    bool      isCop;
    bool      inVehicle;
    bool      isArmedGun;
    bool      isDeadlyMelee;
    bool      isShooting;
    int       wantedLevel;
    bool      isAnyWanted;
    bool      hasWantedOrIncident;
    bool      isCuffed;
    bool      incapacitated;
    bool      isDownedNonLethal;
    bool      isStunnedOrKO;
};

struct StandoffEntry {
    uint32_t suspectHandle;
    uint32_t copHandle;
    DWORD    firstSeenMs;
    DWORD    lastSeenMs;
};

static PedSnap           g_peds[MAX_PEDS];
static StandoffEntry     g_standoffs[MAX_STANDOFFS];
static HandledSuspect    g_handledSuspects[MAX_HANDLED] = {};
static int               g_handledCursor = 0;
static RecentGunman      g_recentGunmen[MAX_RECENT_GUNMEN];
static int               g_recentGunmanCursor = 0;
static RecentWantedEntry g_recentWanted[MAX_RECENT_WANTED];
static int               g_recentWantedCursor = 0;
static CopVehTrack       g_copVehTracks[MAX_COP_VEH_TRACK];

static void RecordRecentWanted(uint32_t handle, int wantedLevel, DWORD nowMs) {
    if (handle == 0) return;
    for (int i = 0; i < MAX_RECENT_WANTED; ++i) {
        if (g_recentWanted[i].handle == handle) {
            g_recentWanted[i].lastWantedMs = nowMs;
            if (wantedLevel > g_recentWanted[i].wantedLevel) g_recentWanted[i].wantedLevel = wantedLevel;
            return;
        }
    }
    g_recentWanted[g_recentWantedCursor].handle       = handle;
    g_recentWanted[g_recentWantedCursor].lastWantedMs = nowMs;
    g_recentWanted[g_recentWantedCursor].wantedLevel  = wantedLevel;
    g_recentWantedCursor = (g_recentWantedCursor + 1) % MAX_RECENT_WANTED;
}

static bool IsRecentWanted(uint32_t handle, DWORD nowMs) {
    if (handle == 0) return false;
    for (int i = 0; i < MAX_RECENT_WANTED; ++i) {
        if (g_recentWanted[i].handle == handle) {
            if ((nowMs - g_recentWanted[i].lastWantedMs) <= RECENT_WANTED_MEMORY_MS) {
                return true;
            }
            g_recentWanted[i] = RecentWantedEntry{};
            return false;
        }
    }
    return false;
}

static void RecordCopVehicle(uint32_t copHandle, const EntityRef& vehRef,
                             uint32_t vehHandle, int seat, DWORD nowMs) {
    if (copHandle == 0 || !vehRef.valid()) return;
    int emptySlot  = -1;
    int oldestSlot = 0;
    DWORD oldestMs = g_copVehTracks[0].lastSeenMs;
    for (int i = 0; i < MAX_COP_VEH_TRACK; ++i) {
        if (g_copVehTracks[i].copHandle == copHandle) {
            g_copVehTracks[i].vehRef     = vehRef;
            g_copVehTracks[i].vehHandle  = vehHandle;
            g_copVehTracks[i].seat       = seat;
            g_copVehTracks[i].lastSeenMs = nowMs;
            return;
        }
        if (g_copVehTracks[i].copHandle == 0 && emptySlot < 0) {
            emptySlot = i;
        }
        if (g_copVehTracks[i].lastSeenMs < oldestMs) {
            oldestMs   = g_copVehTracks[i].lastSeenMs;
            oldestSlot = i;
        }
    }
    int slot = (emptySlot >= 0) ? emptySlot : oldestSlot;
    g_copVehTracks[slot].copHandle  = copHandle;
    g_copVehTracks[slot].vehRef     = vehRef;
    g_copVehTracks[slot].vehHandle  = vehHandle;
    g_copVehTracks[slot].seat       = seat;
    g_copVehTracks[slot].lastSeenMs = nowMs;
}

static bool LookupCopVehicleTrack(uint32_t copHandle, DWORD nowMs,
                                  EntityRef& outVeh, uint32_t& outVehHandle, int& outSeat) {
    if (copHandle == 0) return false;
    for (int i = 0; i < MAX_COP_VEH_TRACK; ++i) {
        const CopVehTrack& t = g_copVehTracks[i];
        if (t.copHandle == copHandle && (nowMs - t.lastSeenMs) <= COP_VEH_MEMORY_MS) {
            if (IsEntityAliveVehicle(t.vehRef)) {
                outVeh       = t.vehRef;
                outVehHandle = t.vehHandle;
                outSeat      = t.seat;
                return true;
            }
            return false;
        }
    }
    return false;
}

static uint32_t ResolveVehicleHandle(const EntityRef& vehRef) {
    if (!vehRef.valid() || !g_fnResolveVeh) return 0;
    EntityRef copy = vehRef;
    uintptr_t obj = g_fnResolveVeh(&copy);
    if (obj <= 0x10000) return 0;
    uint32_t handle = 0;
    SafeRead(obj + 0x9C, &handle);
    return handle;
}

static void RecordRecentGunman(uint32_t handle, DWORD nowMs) {
    if (handle == 0) return;
    for (int i = 0; i < MAX_RECENT_GUNMEN; ++i) {
        if (g_recentGunmen[i].handle == handle) {
            g_recentGunmen[i].lastSeenArmedMs = nowMs;
            return;
        }
    }
    g_recentGunmen[g_recentGunmanCursor].handle = handle;
    g_recentGunmen[g_recentGunmanCursor].lastSeenArmedMs = nowMs;
    g_recentGunmanCursor = (g_recentGunmanCursor + 1) % MAX_RECENT_GUNMEN;
}

static bool IsRecentGunman(uint32_t handle, DWORD nowMs) {
    if (handle == 0) return false;
    for (int i = 0; i < MAX_RECENT_GUNMEN; ++i) {
        if (g_recentGunmen[i].handle == handle &&
            (nowMs - g_recentGunmen[i].lastSeenArmedMs) <= RECENT_GUNMAN_MEMORY_MS) {
            return true;
        }
    }
    return false;
}

static uint32_t ResolveEntityHandle(const EntityRef& ref) {
    if (!ref.valid() || !g_fnResolve) return 0;
    EntityRef copy = ref;
    uintptr_t obj = g_fnResolve(&copy);
    if (obj <= 0x10000) return 0;
    uint32_t handle = 0;
    SafeRead(obj + 0x9C, &handle);
    return handle;
}

// Safely toggles handcuffs/wrist-binding without dereferencing a NULL ECS slot 0x20 component
// inside 0x145CD8570 (which otherwise faults under the global native mutex 0x14AAD44E0).
static bool SafeSetEnableHandcuffs(const EntityRef& ped, uint32_t pedHandle, bool enable) {
    if (!ped.valid()) return false;
    if (pedHandle == 0) pedHandle = ResolveEntityHandle(ped);
    bool hasCuffComp = (g_fnGetCuffComp != nullptr && pedHandle != 0 &&
                        g_fnGetCuffComp(pedHandle) != nullptr);
    Native_SetEnableHandcuffs(ped, enable, !hasCuffComp);
    return hasCuffComp;
}

// Drives GTA VI's native MoVE animation blackboard (ECS slot 0x0C + 0x40) for NPC hands-behind-back pose.
static bool ApplyCuffedPose(const EntityRef& ped, uint32_t pedHandle, bool enable) {
    if (pedHandle == 0 && ped.valid()) pedHandle = ResolveEntityHandle(ped);
    void* comp = (g_fnGetPedBBComp && pedHandle != 0) ? g_fnGetPedBBComp(pedHandle) : nullptr;
    if (comp && g_fnSetBBBool && g_fnClearBBKey) {
        void* bb = reinterpret_cast<uint8_t*>(comp) + 0x40;
        if (enable) {
            g_fnClearBBKey(bb, BB_KEY_HANDS_UP_1);
            g_fnClearBBKey(bb, BB_KEY_HANDS_UP_2);
            const uint8_t one = 1;
            g_fnSetBBBool(bb, BB_KEY_HANDCUFFED, &one, 0x8000u);
        } else {
            g_fnClearBBKey(bb, BB_KEY_HANDCUFFED);
        }
    }
    SafeSetEnableHandcuffs(ped, pedHandle, enable);
    return comp != nullptr;
}

// Dispatches GTA VI's native paired arrest/cuffing action (CTaskMelee Task 0x89)
// matching CTaskArrestPed @ 0x1447475F3..0x1447476F0 byte-for-byte.
// NEVER calls any vh::nativeCall() while holding RVA_NATIVE_MUTEX.
static bool StartNativePairedArrestAnim(const EntityRef& copRef, const EntityRef& suspectRef, uint32_t actionHash) {
    if (!g_buildVerified || !copRef.valid() || !suspectRef.valid()) return false;
    if (!g_fnResolve || !g_fnLockMutex || !g_fnUnlockMutex ||
        !g_fnCtorPairedArrest || !g_fnSetGrappleAllow || !g_fnGivePedTask) {
        return false;
    }

    void* mutex = reinterpret_cast<void*>(g_gameBase + RVA_NATIVE_MUTEX);
    g_fnLockMutex(mutex);

    bool ok = false;
    do {
        EntityRef copRefCopy = copRef;
        EntityRef susRefCopy = suspectRef;
        uintptr_t copObj = g_fnResolve(&copRefCopy);
        uintptr_t susObj = g_fnResolve(&susRefCopy);
        if (copObj <= 0x10000 || susObj <= 0x10000) break;

        uint8_t copType = 0, susType = 0;
        if (!SafeRead(copObj + 0x30, &copType) || copType != 3) break;
        if (!SafeRead(susObj + 0x30, &susType) || susType != 3) break;

        uintptr_t poolPtr = 0;
        if (!SafeRead(g_gameBase + RVA_TASK_POOL, &poolPtr) || poolPtr <= 0x10000) break;

        uintptr_t base       = 0;
        uint32_t  stride     = 0;
        uint32_t  count      = 0;
        uintptr_t commitInfo = 0;
        uintptr_t flagsPtr   = 0;
        uint32_t  allocMask  = 0;
        if (!SafeRead(poolPtr + 0x00, &base) || base <= 0x10000) break;
        if (!SafeRead(poolPtr + 0x08, &stride) || stride < 0x940u) break;
        if (!SafeRead(poolPtr + 0x0C, &count) || count == 0u || count > 0x1FFFEu) break;
        SafeRead(poolPtr + 0x18, &commitInfo);
        if (!SafeRead(poolPtr + 0x28, &flagsPtr) || flagsPtr <= 0x10000) break;
        SafeRead(poolPtr + 0x30, &allocMask);

        volatile int64_t* headPtr = reinterpret_cast<volatile int64_t*>(poolPtr + 0x20);
        uint32_t allocatedIdx = 0x1FFFEu;
        for (int tries = 0; tries < 64; ++tries) {
            uint64_t cur = static_cast<uint64_t>(*headPtr);
            uint32_t idx = static_cast<uint32_t>(cur & 0xFFFFFFFFULL);
            if (idx == 0x1FFFEu || idx >= count) break;

            uint32_t nextIdx = (*reinterpret_cast<uint32_t*>(flagsPtr + static_cast<uintptr_t>(idx) * 4)) & 0x1FFFFu;
            uint64_t nextVal = (cur & 0xFFFFFFFF00000000ULL) | static_cast<uint64_t>(nextIdx);
            if (InterlockedCompareExchange64(headPtr,
                                             static_cast<int64_t>(nextVal),
                                             static_cast<int64_t>(cur)) == static_cast<int64_t>(cur)) {
                allocatedIdx = idx;
                break;
            }
        }
        if (allocatedIdx == 0x1FFFEu) break;

        InterlockedIncrement(reinterpret_cast<volatile LONG*>(poolPtr + 0x10));
        *reinterpret_cast<uint32_t*>(flagsPtr + static_cast<uintptr_t>(allocatedIdx) * 4) |= allocMask;

        uintptr_t taskAddr = base + static_cast<uintptr_t>(allocatedIdx) * stride;
        if (commitInfo != 0 && g_fnTaskPoolCommit) {
            g_fnTaskPoolCommit(reinterpret_cast<void*>(poolPtr), reinterpret_cast<void*>(taskAddr));
        }

        g_fnCtorPairedArrest(reinterpret_cast<void*>(taskAddr), reinterpret_cast<void*>(susObj));
        *reinterpret_cast<uint32_t*>(taskAddr + 0x8D8) = actionHash;
        *reinterpret_cast<float*>(taskAddr + 0x8E4)    = 1.0f;
        *reinterpret_cast<uint8_t*>(taskAddr + 0x130) |= 0x01u;
        *reinterpret_cast<uint8_t*>(taskAddr + 0x133) |= 0x04u;

        g_fnSetGrappleAllow(reinterpret_cast<void*>(copObj), 2, 1);
        if (g_cfg.grappleAllowSuspect) {
            g_fnSetGrappleAllow(reinterpret_cast<void*>(susObj), 2, 1);
        }
        g_fnGivePedTask(&copRefCopy, reinterpret_cast<void*>(taskAddr), 0xC, 0.0f, 0.0f, 0, 0, 0, 0);
        ok = true;
    } while (false);

    g_fnUnlockMutex(mutex);
    return ok;
}

// Posts GTA VI's native Event 0x127 (CEventGetUp) with force=1 via 0x143BB5ED0.
// NEVER calls any vh::nativeCall() while holding RVA_NATIVE_MUTEX.
static bool PostForcedNativeGetUpEvent(const EntityRef& pedRef) {
    if (!g_buildVerified || !pedRef.valid()) return false;
    if (!g_fnResolve || !g_fnLockMutex || !g_fnUnlockMutex ||
        !g_fnHasRagdollComp || !g_fnPostEvent127Forced) {
        return false;
    }

    void* mutex = reinterpret_cast<void*>(g_gameBase + RVA_NATIVE_MUTEX);
    g_fnLockMutex(mutex);

    bool ok = false;
    do {
        EntityRef refCopy = pedRef;
        uintptr_t pedObj = g_fnResolve(&refCopy);
        if (pedObj <= 0x10000) break;

        uint8_t pedType = 0;
        if (!SafeRead(pedObj + 0x30, &pedType) || pedType != 3) break;

        uint32_t rawSlot = 0;
        if (!SafeRead(pedObj + 0x9C, &rawSlot) || rawSlot == 0) break;
        if (g_fnHasRagdollComp(rawSlot) == 0) break;

        const int32_t zero0 = 0;
        const int32_t zero1 = 0;
        const int32_t zero2 = 0;
        const uint8_t forceOne = 1;
        g_fnPostEvent127Forced(reinterpret_cast<void*>(pedObj), &zero0, &zero1, &zero2, &forceOne);
        ok = true;
    } while (false);

    g_fnUnlockMutex(mutex);
    return ok;
}

static void CalmSuspectHostility(const EntityRef& susRef) {
    if (!susRef.valid()) return;
    Native_SetPedRelGroup(susRef, HASH_REL_CIVMALE);
    Native_ClearEntityLastDamageEntity(susRef);
    Native_SetPedCombatAttributes(susRef, 46, false); // BF_AlwaysFight = false
    Native_SetPedCombatAttributes(susRef, 5, false);  // BF_CanFightArmedPedsWhenNotArmed = false
    Native_SetPedCombatAttributes(susRef, 17, false); // BF_AlwaysFlee = false
    Native_SetPedCombatAbility(susRef, 0);
}

static void ClearSuspectWantedAndHostility(const EntityRef& susRef) {
    if (!susRef.valid()) return;
    if (g_fnClearWanted && g_fnResolve) {
        EntityRef refCopy = susRef;
        uintptr_t suspectObj = g_fnResolve(&refCopy);
        if (suspectObj > 0x10000) {
            g_fnClearWanted(reinterpret_cast<void*>(suspectObj));
        }
    }
    CalmSuspectHostility(susRef);
}

static void MarkSuspectHandled(uint32_t handle, DWORD nowMs, bool permanent = false) {
    if (handle == 0) return;
    for (int i = 0; i < MAX_HANDLED; ++i) {
        if (g_handledSuspects[i].handle == handle) {
            g_handledSuspects[i].markedMs  = nowMs;
            g_handledSuspects[i].permanent = permanent;
            return;
        }
    }
    g_handledSuspects[g_handledCursor].handle    = handle;
    g_handledSuspects[g_handledCursor].markedMs  = nowMs;
    g_handledSuspects[g_handledCursor].permanent = permanent;
    g_handledCursor = (g_handledCursor + 1) % MAX_HANDLED;
}

static bool WasSuspectHandled(uint32_t handle, DWORD nowMs) {
    if (handle == 0) return false;
    for (int i = 0; i < MAX_HANDLED; ++i) {
        if (g_handledSuspects[i].handle == handle) {
            if (g_handledSuspects[i].permanent ||
                (nowMs - g_handledSuspects[i].markedMs) < HANDLED_RELEASE_COOLDOWN_MS) {
                return true;
            }
            g_handledSuspects[i] = HandledSuspect{};
            return false;
        }
    }
    return false;
}

// ============================================================================
// Arrest & Transport Session State Machine
// ============================================================================
enum ArrestState : uint8_t {
    STATE_NONE = 0,
    STATE_ARRESTING,
    STATE_FIND_OR_CALL_VEHICLE,
    STATE_WAIT_DISPATCH_SPAWN,
    STATE_WAIT_BACKUP_ARRIVE,
    STATE_ESCORT_TO_CAR,
    STATE_LOAD_SUSPECT,
    STATE_COP_BOARD_OWN_CAR,
    STATE_DEPARTING
};

enum VehicleMode : uint8_t {
    MODE_UNSET = 0,
    MODE_OWN_CAR,          // Arresting cop originally owned this cruiser (with optional partner)
    MODE_OTHER_EMPTY_CAR,  // Arresting cop had no own car; nearest nearby cruiser is unoccupied
    MODE_OTHER_MANNED_CAR, // Arresting cop had no own car; nearest nearby cruiser has another cop driver
    MODE_BACKUP_CAR        // Dispatched backup patrol cruiser
};

struct ArrestSession {
    bool        active = false;
    ArrestState state  = STATE_NONE;
    VehicleMode mode   = MODE_UNSET;

    EntityRef   copRef{};
    uint32_t    copHandle = 0;
    EntityRef   suspectRef{};
    uint32_t    suspectHandle = 0;

    EntityRef   vehRef{};
    EntityRef   preboundOwnVehRef{};
    EntityRef   ownCarPartnerRef{};
    uint32_t    ownCarPartnerHandle = 0;
    int         ownCarCopSeat       = -1;
    int         ownCarPartnerSeat   = 0;

    EntityRef   backupDriverRef{};
    uint32_t    backupDriverHandle = 0;
    EntityRef   backupPartnerRef{};
    uint32_t    backupPartnerHandle = 0;
    EntityRef   dispatchAnchorRef{};
    uint32_t    dispatchAnchorHandle = 0;
    int         dispatchIncidentId = -1;
    Vec3        pulloverPos{};

    int         rearSeat               = 2;
    bool        pacified               = false;
    bool        approachFallbackIssued = false;
    bool        escortTaskIssued       = false;
    bool        loadTaskIssued         = false;
    bool        boardTaskIssued        = false;
    bool        boardFallbackTried     = false;
    bool        partnerBoardIssued     = false;
    bool        copReleasedToFoot      = false;
    bool        departTaskIssued       = false;
    bool        driveRetried           = false;
    bool        longrangeRetried       = false;
    bool        dispatchRetried        = false;
    bool        copHolstered           = false;
    bool        nativeArrestDispatched = false;
    bool        nativeArrestActive     = false;
    bool        nativeArrestPaired     = false;
    int         nativeArrestRetryCount = 0;       // Retry ladder: standing -> alternate -> close
    bool        nativeArrestFailed     = false;
    bool        suspectTempInvincible  = false;
    bool        pendingWakeUp          = false;
    int         wakeUpApproachStalls   = 0;
    bool        wakeUpComplete         = false;
    bool        wakeUpForcedTried      = false;
    bool        wakeUpGettingUpSeen    = false;
    bool        wakeUpFallbackUsed     = false;
    bool        arrestTurnIssued       = false;
    uint32_t    nativeArrestHash       = 0;

    DWORD       arrestTurnStartMs      = 0;
    DWORD       wakeUpIssuedMs         = 0;
    DWORD       wakeUpLastRetryMs      = 0;
    DWORD       arrestSpacingStartMs   = 0;
    DWORD       nativeArrestStartMs    = 0;
    DWORD       nativeArrestLastLogMs  = 0;
    DWORD       stateEnteredMs         = 0;
    DWORD       closeInArrestSinceMs   = 0;
    DWORD       cuffBeatStartMs        = 0;
    DWORD       lastDistCheckMs        = 0;
    float       lastDist               = 999.0f;
    DWORD       lastEscortReassertMs   = 0;
    DWORD       lastHaltReassertMs     = 0;
    DWORD       loadIssuedMs           = 0;
    Vec3        lastSusEscortPos{};
    DWORD       lastSusProgressMs      = 0;
    float       escortStartDist        = 0.0f;
    float       escortBestDist         = 999.0f;
    DWORD       escortLastImproveMs    = 0;
    float       backupStartDist        = 0.0f;
    float       backupBestDist         = 9999.0f;
    DWORD       backupLastImproveMs    = 0;
    DWORD       backupLastRerouteMs    = 0;
    DWORD       backupSlowSinceMs      = 0;
    DWORD       lastDiagLogMs          = 0;
    DWORD       lastAnchorStealthMs    = 0;
    DWORD       lastDispatchPollMs     = 0;
};

static ArrestSession g_sessions[MAX_ARRESTS];

// ============================================================================
// Tased / Non-Lethally Downed Medical Guard Sessions
// Clear wanted immediately, keep target naturally downed, assign 1-2 nearby
// cops to stand beside & face target, mark native medical incident (callVCPD
// style), and release guard cops naturally once ambulance completes treatment.
// ============================================================================
static constexpr int   MAX_MED_GUARDS            = 4;
static constexpr int   MAX_GUARDS_PER_TARGET     = 2;
static constexpr float MED_GUARD_COP_SEARCH_R    = 35.0f;
static constexpr float MED_GUARD_STAND_DIST      = 2.2f;
static constexpr float MED_GUARD_ARRIVED_DIST    = 2.9f;
static constexpr float MED_GUARD_REPOS_DIST      = 4.5f;
static constexpr DWORD MED_GUARD_MAX_DURATION_MS = 180000u;
static constexpr DWORD MED_GUARD_INCIDENT_MIN_MS = 3000u;

struct MedGuardCop {
    EntityRef ref{};
    uint32_t  handle     = 0;
    bool      arrived    = false;
    DWORD     lastTaskMs = 0;
    DWORD     lastFaceMs = 0;
};

struct MedGuardSession {
    bool        active             = false;
    EntityRef   suspectRef{};
    uint32_t    suspectHandle      = 0;
    Vec3        initialSusPos{};
    Vec3        lastSusPos{};
    MedGuardCop guards[MAX_GUARDS_PER_TARGET];
    int         guardCount         = 0;
    int32_t     incidentId         = -1;
    EntityRef   anchorRef{};
    uint32_t    anchorHandle       = 0;
    bool        usedAnchorFallback = false;
    DWORD       anchorRemovedMs    = 0;
    int         markRetries        = 0;
    DWORD       lastMarkTryMs      = 0;
    DWORD       lastAccelMs        = 0;
    float       dispatchDelaySec   = 0.0f;
    DWORD       recoveredSinceMs   = 0;
    DWORD       startedMs          = 0;
    DWORD       lastDiagLogMs      = 0;
};

static MedGuardSession g_medGuards[MAX_MED_GUARDS];
static void AbortAllMedGuards(const char* reason);

static void PublishCoordinationState() {
    uint32_t cops[ArrestCoord::MAX_COPS] = {};
    uint32_t suspects[ArrestCoord::MAX_SUSPECTS] = {};
    int nCops = 0;
    int nSus  = 0;

    for (int i = 0; i < MAX_ARRESTS; ++i) {
        const ArrestSession& s = g_sessions[i];
        if (!s.active) continue;
        if (s.copHandle != 0 && !s.copReleasedToFoot && nCops < ArrestCoord::MAX_COPS) {
            if (!(s.state == STATE_DEPARTING &&
                  (s.mode == MODE_BACKUP_CAR || s.mode == MODE_OTHER_MANNED_CAR) &&
                  s.departTaskIssued)) {
                cops[nCops++] = s.copHandle;
            }
        }
        if (s.ownCarPartnerHandle != 0 && nCops < ArrestCoord::MAX_COPS) {
            cops[nCops++] = s.ownCarPartnerHandle;
        }
        if (s.backupDriverHandle != 0 && nCops < ArrestCoord::MAX_COPS) {
            cops[nCops++] = s.backupDriverHandle;
        }
        if (s.backupPartnerHandle != 0 && nCops < ArrestCoord::MAX_COPS) {
            cops[nCops++] = s.backupPartnerHandle;
        }
        if (s.suspectHandle != 0 && nSus < ArrestCoord::MAX_SUSPECTS) {
            suspects[nSus++] = s.suspectHandle;
        }
    }

    for (int i = 0; i < MAX_MED_GUARDS; ++i) {
        const MedGuardSession& mg = g_medGuards[i];
        if (!mg.active) continue;
        for (int k = 0; k < mg.guardCount; ++k) {
            if (mg.guards[k].handle != 0 && nCops < ArrestCoord::MAX_COPS) {
                cops[nCops++] = mg.guards[k].handle;
            }
        }
        if (mg.suspectHandle != 0 && nSus < ArrestCoord::MAX_SUSPECTS) {
            suspects[nSus++] = mg.suspectHandle;
        }
    }

    ArrestCoord::Publish(cops, nCops, suspects, nSus, GetTickCount64());
}

static bool IsEntityInAnySession(const EntityRef& ref, uint32_t handle,
                                 const ArrestSession* exclude = nullptr) {
    for (int i = 0; i < MAX_ARRESTS; ++i) {
        const ArrestSession& s = g_sessions[i];
        if (!s.active || &s == exclude) continue;
        if (handle != 0) {
            if ((!s.copReleasedToFoot && s.copHandle == handle) ||
                s.suspectHandle == handle ||
                s.ownCarPartnerHandle == handle ||
                s.backupDriverHandle == handle ||
                s.backupPartnerHandle == handle ||
                s.dispatchAnchorHandle == handle) {
                return true;
            }
        }
        if (ref.valid()) {
            if ((!s.copReleasedToFoot && s.copRef == ref) ||
                s.suspectRef == ref ||
                s.ownCarPartnerRef == ref ||
                s.backupDriverRef == ref ||
                s.backupPartnerRef == ref ||
                s.dispatchAnchorRef == ref) {
                return true;
            }
        }
    }
    for (int i = 0; i < MAX_MED_GUARDS; ++i) {
        const MedGuardSession& mg = g_medGuards[i];
        if (!mg.active) continue;
        if (handle != 0) {
            if (mg.suspectHandle == handle || mg.anchorHandle == handle) return true;
            for (int k = 0; k < mg.guardCount; ++k) {
                if (mg.guards[k].handle == handle) return true;
            }
        }
        if (ref.valid()) {
            if (mg.suspectRef == ref || mg.anchorRef == ref) return true;
            for (int k = 0; k < mg.guardCount; ++k) {
                if (mg.guards[k].ref == ref) return true;
            }
        }
    }
    return false;
}

static bool IsVehicleInAnySession(const EntityRef& vehRef, const ArrestSession* exclude = nullptr) {
    if (!vehRef.valid()) return false;
    for (int i = 0; i < MAX_ARRESTS; ++i) {
        const ArrestSession& s = g_sessions[i];
        if (!s.active || &s == exclude) continue;
        if (s.vehRef == vehRef || s.preboundOwnVehRef == vehRef) return true;
    }
    return false;
}

static int ActiveSessionCount() {
    int n = 0;
    for (int i = 0; i < MAX_ARRESTS; ++i) {
        if (g_sessions[i].active) ++n;
    }
    for (int i = 0; i < MAX_MED_GUARDS; ++i) {
        if (g_medGuards[i].active) ++n;
    }
    return n;
}

static void TransitionState(ArrestSession& s, ArrestState next, DWORD nowMs) {
    s.state = next;
    s.stateEnteredMs = nowMs;
}

static void CleanupDispatchAnchor(ArrestSession& s) {
    if (s.dispatchIncidentId >= 0) {
        Native_DeleteIncident(s.dispatchIncidentId);
        s.dispatchIncidentId = -1;
    }
    if (s.dispatchAnchorRef.valid()) {
        if (g_fnClearWanted && g_fnResolve) {
            EntityRef copy = s.dispatchAnchorRef;
            uintptr_t obj = g_fnResolve(&copy);
            if (obj > 0x10000) {
                g_fnClearWanted(reinterpret_cast<void*>(obj));
            }
        }
        DestroyVirtualAnchor(s.dispatchAnchorRef);
        s.dispatchAnchorHandle = 0;
    }
}

static void ReleaseSessionCleanly(ArrestSession& s, const char* reason, bool preserveCuffedInCar = false, bool markSuspectHandled = true) {
    if (!s.active) return;
    LogMsg("[SESSION] Ending cop=0x%X suspect=0x%X state=%d mode=%d reason=%s",
           s.copHandle, s.suspectHandle, static_cast<int>(s.state),
           static_cast<int>(s.mode), reason ? reason : "done");

    CleanupDispatchAnchor(s);

    if (s.preboundOwnVehRef.valid() && s.preboundOwnVehRef != s.vehRef &&
        CallBoolE(N_DOES_ENTITY_EXIST, s.preboundOwnVehRef)) {
        Native_StopBringingVehicleToHalt(s.preboundOwnVehRef);
    }

    if (!s.copReleasedToFoot && IsEntityAlivePed(s.copRef)) {
        if (preserveCuffedInCar && (s.mode == MODE_OWN_CAR || s.mode == MODE_OTHER_EMPTY_CAR)) {
            Native_SetPedKeepTask(s.copRef, false);
            Native_SetBlockingNonTempEvents(s.copRef, false);
            Native_SetPedNoLongerNeeded(s.copRef);
        } else {
            ReleaseCopToFootPatrol(s.copRef);
        }
    }

    if (s.ownCarPartnerRef.valid() && IsEntityAlivePed(s.ownCarPartnerRef)) {
        Native_SetPedKeepTask(s.ownCarPartnerRef, false);
        Native_SetBlockingNonTempEvents(s.ownCarPartnerRef, false);
        if (preserveCuffedInCar && s.mode == MODE_OWN_CAR) {
            Native_SetPedNoLongerNeeded(s.ownCarPartnerRef);
        } else {
            Native_ClearPedTasks(s.ownCarPartnerRef, false);
        }
    }

    if (s.suspectTempInvincible && s.suspectRef.valid() && CallBoolE(N_DOES_ENTITY_EXIST, s.suspectRef)) {
        Native_SetEntityInvincible(s.suspectRef, false);
        s.suspectTempInvincible = false;
    }
    if (IsEntityAlivePed(s.suspectRef)) {
        if (preserveCuffedInCar) {
            Native_SetPedNoLongerNeeded(s.suspectRef);
        } else {
            ApplyCuffedPose(s.suspectRef, s.suspectHandle, false);
            Native_SetPedKeepTask(s.suspectRef, false);
            Native_SetBlockingNonTempEvents(s.suspectRef, false);
            Native_ClearPedTasks(s.suspectRef, false);
        }
    }

    if (s.backupDriverRef.valid() && IsEntityAlivePed(s.backupDriverRef)) {
        Native_SetPedKeepTask(s.backupDriverRef, false);
        Native_SetBlockingNonTempEvents(s.backupDriverRef, false);
        if (!preserveCuffedInCar) {
            Native_ClearPedTasks(s.backupDriverRef, false);
        }
        Native_SetPedNoLongerNeeded(s.backupDriverRef);
    }

    if (s.backupPartnerRef.valid() && IsEntityAlivePed(s.backupPartnerRef)) {
        Native_SetPedKeepTask(s.backupPartnerRef, false);
        Native_SetBlockingNonTempEvents(s.backupPartnerRef, false);
        if (!preserveCuffedInCar) {
            Native_ClearPedTasks(s.backupPartnerRef, false);
        }
        Native_SetPedNoLongerNeeded(s.backupPartnerRef);
    }

    if (s.vehRef.valid() && CallBoolE(N_DOES_ENTITY_EXIST, s.vehRef)) {
        Native_StopBringingVehicleToHalt(s.vehRef);
        Native_SetVehicleSiren(s.vehRef, false);
        if (!preserveCuffedInCar) {
            Native_SetVehicleDoorsLocked(s.vehRef, 1);
        }
        if (preserveCuffedInCar) {
            Native_SetVehicleNoLongerNeeded(s.vehRef);
        }
    }

    if (markSuspectHandled && s.suspectHandle != 0) {
        if (preserveCuffedInCar) {
            MarkSuspectHandled(s.suspectHandle, GetTickCount(), true);
        } else if (s.pacified) {
            MarkSuspectHandled(s.suspectHandle, GetTickCount(), false);
        }
    }

    s = ArrestSession{};
    PublishCoordinationState();
}

static void AbortAllSessions(const char* reason) {
    for (int i = 0; i < MAX_ARRESTS; ++i) {
        if (g_sessions[i].active) {
            ReleaseSessionCleanly(g_sessions[i], reason, false);
        }
    }
    AbortAllMedGuards(reason);
}

static Vec3 ComputeMedGuardStandPos(const Vec3& susPos, const Vec3& copPos, int guardIdx, int guardCount) {
    float dx = copPos.x - susPos.x;
    float dy = copPos.y - susPos.y;
    float len = sqrtf(dx * dx + dy * dy);
    float baseAng = (len > 0.1f) ? atan2f(dy, dx) : 0.0f;
    float ang = baseAng;
    if (guardCount >= 2) {
        ang = baseAng + ((guardIdx == 0) ? -0.60f : 0.60f); // ~34 deg offset on each side
    }
    return { susPos.x + cosf(ang) * MED_GUARD_STAND_DIST,
             susPos.y + sinf(ang) * MED_GUARD_STAND_DIST,
             susPos.z };
}

static void IssueGuardApproach(MedGuardCop& g, const EntityRef& susRef, const Vec3& susPos,
                               int guardIdx, int guardCount, DWORD nowMs) {
    if (!IsEntityAlivePed(g.ref)) return;
    Vec3 cPos = Native_GetEntityCoords(g.ref);
    float d = Dist(cPos, susPos);
    if (d > 6.0f) {
        Native_TaskGoToEntity(g.ref, susRef, 12000, MED_GUARD_STAND_DIST, 1.8f);
    } else {
        Vec3 standPos = ComputeMedGuardStandPos(susPos, cPos, guardIdx, guardCount);
        Native_TaskGoStraightToCoord(g.ref, standPos, 1.35f, 10000, true, 0.5f, susRef);
    }
    g.lastTaskMs = nowMs;
}

static int AccelerateMedIncidentResponse(int32_t incId, float targetDelaySec) {
    if (!g_buildVerified || !g_fnFindIncById || incId < 0) return 0;
    if (targetDelaySec < 0.0f) targetDelaySec = 0.0f;
    void* inc = g_fnFindIncById(incId);
    uintptr_t p = reinterpret_cast<uintptr_t>(inc);
    if (p <= 0x10000ULL) return 0;
    uintptr_t resp = 0;
    if (!SafeRead(p + 0x2AB8ULL, &resp) || resp <= 0x10000ULL) return 0;

    int cappedCount = 0;
    float maxTimer = 0.0f;
    for (int k = 0; k < 14; ++k) {
        uintptr_t arrPtr = 0;
        uint16_t cnt = 0;
        if (!SafeRead(resp + 0x10ULL + static_cast<uintptr_t>(k) * 0x10ULL, &arrPtr) || arrPtr <= 0x10000ULL) continue;
        if (!SafeRead(resp + 0x18ULL + static_cast<uintptr_t>(k) * 0x10ULL, &cnt) || cnt == 0) continue;
        if (cnt > 64) cnt = 64;
        for (uint16_t i = 0; i < cnt; ++i) {
            uintptr_t entry = arrPtr + static_cast<uintptr_t>(i) * 0x50ULL;
            uint8_t active = 0;
            float timer = 0.0f;
            if (!SafeRead(entry + 0x44ULL, &active) || active != 1) continue;
            if (!SafeRead(entry + 0x2CULL, &timer)) continue;
            if (std::isfinite(timer) && timer > (targetDelaySec + 0.5f) && timer < 600.0f &&
                fast_mem::IsWritable(entry + 0x2CULL, sizeof(float))) {
                *reinterpret_cast<float*>(entry + 0x2CULL) = targetDelaySec;
                ++cappedCount;
                if (timer > maxTimer) maxTimer = timer;
            }
        }
    }
    if (cappedCount > 0) {
        LogMsg("[MED-GUARD] Capped medical dispatch delay (incId=%d capped=%d %.1fs->%.1fs)",
               incId, cappedCount, maxTimer, targetDelaySec);
    }
    return cappedCount;
}

static uint16_t ReadIncidentUnitCount(int32_t incId) {
    if (!g_buildVerified || !g_fnFindIncById || incId < 0) return 0;
    void* inc = g_fnFindIncById(incId);
    uintptr_t p = reinterpret_cast<uintptr_t>(inc);
    if (p <= 0x10000ULL) return 0;
    uint16_t numUnits = 0;
    SafeRead(p + 0x20ULL, &numUnits);
    return numUnits;
}

static bool TryMarkMedicalIncident(MedGuardSession& mg, DWORD nowMs) {
    if (mg.incidentId >= 0) return true;
    mg.lastMarkTryMs = nowMs;
    ++mg.markRetries;

    // Primary path (exact callVCPD::DispatchMedical method): mark downed target directly
    int32_t incId = Native_CreateIncidentWithPed(mg.suspectRef);
    if (incId < 0 && g_fnGetPedInjuryComp && mg.suspectHandle != 0) {
        void* injComp = g_fnGetPedInjuryComp(mg.suspectHandle);
        uintptr_t compAddr = reinterpret_cast<uintptr_t>(injComp);
        if (compAddr > 0x10000ULL) {
            uint8_t fl16 = 0;
            if (SafeRead(compAddr + 0x16ULL, &fl16) && (fl16 & 0x10u) != 0 &&
                fast_mem::IsWritable(compAddr + 0x16ULL, sizeof(uint8_t))) {
                *reinterpret_cast<uint8_t*>(compAddr + 0x16ULL) = static_cast<uint8_t>(fl16 & ~0x10u);
                incId = Native_CreateIncidentWithPed(mg.suspectRef);
                LogMsg("[MED-GUARD] Cleared stale injury flag 0x10 on sus=0x%X -> incId=%d",
                       mg.suspectHandle, incId);
            }
        }
    }
    if (incId >= 0) {
        if (mg.dispatchDelaySec <= 0.0f) {
            mg.dispatchDelaySec = 5.0f + static_cast<float>((nowMs ^ mg.suspectHandle) % 31u) * 0.1f;
        }
        Native_SetIncidentDispatchEnabled(incId, true);
        AccelerateMedIncidentResponse(incId, mg.dispatchDelaySec);
        mg.incidentId = incId;
        mg.lastAccelMs = nowMs;
        mg.usedAnchorFallback = false;
        LogMsg("[MED-GUARD] Marked downed target=0x%X as native medical incident incId=%d (try=%d)",
               mg.suspectHandle, incId, mg.markRetries);
        return true;
    }

    if (mg.markRetries < 3) {
        LogMsg("[MED-GUARD] CreateIncidentWithPed rejected sus=0x%X (try=%d/3) — will retry",
               mg.suspectHandle, mg.markRetries);
        return false;
    }

    // Fallback path (same as callVCPD::DispatchMedical buried underground dead stealth anchor)
    uint64_t anchorModelKey = CallU64E(N_GET_ENTITY_MODEL, mg.suspectRef);
    if (anchorModelKey == 0ULL && mg.guardCount > 0) {
        anchorModelKey = CallU64E(N_GET_ENTITY_MODEL, mg.guards[0].ref);
    }
    if (anchorModelKey == 0ULL) {
        LogMsg("[MED-GUARD] Anchor fallback failed: no model key for sus=0x%X", mg.suspectHandle);
        return false;
    }
    Vec3 anchorPos = mg.lastSusPos;
    float targetZ = anchorPos.z - 2.0f;
    if (anchorPos.z >= 2.5f && targetZ < 0.5f) targetZ = 0.5f;
    anchorPos.z = targetZ;
    alignas(16) float pos4[4] = { anchorPos.x, anchorPos.y, anchorPos.z, 0.0f };
    EntityRef aRef{0, 0};
    if (!vh::spawnPed || !vh::spawnPed(anchorModelKey, pos4, 0.0f, &aRef) ||
        !CallBoolE(N_DOES_ENTITY_EXIST, aRef)) {
        LogMsg("[MED-GUARD] Anchor fallback spawnPed failed for sus=0x%X", mg.suspectHandle);
        return false;
    }
    Native_SetEntityHealth(aRef, 0);
    vh::scriptWait(50);
    if (g_shutdown.load(std::memory_order_acquire) || !CallBoolE(N_DOES_ENTITY_EXIST, aRef)) {
        DestroyVirtualAnchor(aRef);
        return false;
    }
    MakeVirtualAnchorStealth(aRef, false);
    incId = Native_CreateIncidentWithPed(aRef);
    if (incId < 0) {
        vh::scriptWait(100);
        incId = Native_CreateIncidentWithPed(aRef);
    }
    if (incId >= 0) {
        if (mg.dispatchDelaySec <= 0.0f) {
            mg.dispatchDelaySec = 5.0f + static_cast<float>((nowMs ^ mg.suspectHandle) % 31u) * 0.1f;
        }
        Native_SetIncidentDispatchEnabled(incId, true);
        AccelerateMedIncidentResponse(incId, mg.dispatchDelaySec);
        mg.incidentId = incId;
        mg.lastAccelMs = nowMs;
        mg.anchorRef = aRef;
        mg.anchorHandle = ResolveEntityHandle(aRef);
        mg.usedAnchorFallback = true;
        LogMsg("[MED-GUARD] Direct medical mark rejected 3x; created buried underground anchor medical incident incId=%d anchor=0x%X for sus=0x%X",
               incId, mg.anchorHandle, mg.suspectHandle);
        return true;
    }
    DestroyVirtualAnchor(aRef);
    LogMsg("[MED-GUARD] Buried anchor medical incident also failed for sus=0x%X", mg.suspectHandle);
    return false;
}

static void ReleaseMedGuardCleanly(MedGuardSession& mg, const char* reason, bool deleteIncident = false) {
    if (!mg.active) return;
    LogMsg("[MED-GUARD] Ending sus=0x%X incId=%d guards=%d reason=%s",
           mg.suspectHandle, mg.incidentId, mg.guardCount, reason ? reason : "done");

    if (mg.anchorRef.valid()) {
        DestroyVirtualAnchor(mg.anchorRef);
        mg.anchorHandle = 0;
    }
    if (deleteIncident && mg.incidentId >= 0 && Native_IsIncidentValid(mg.incidentId, 0)) {
        Native_DeleteIncident(mg.incidentId);
    }
    for (int k = 0; k < mg.guardCount; ++k) {
        if (IsEntityAlivePed(mg.guards[k].ref)) {
            ReleaseCopToFootPatrol(mg.guards[k].ref);
        }
    }
    if (mg.suspectHandle != 0) {
        MarkSuspectHandled(mg.suspectHandle, GetTickCount(), true);
    }
    mg = MedGuardSession{};
    PublishCoordinationState();
}

static void AbortAllMedGuards(const char* reason) {
    for (int i = 0; i < MAX_MED_GUARDS; ++i) {
        if (g_medGuards[i].active) {
            ReleaseMedGuardCleanly(g_medGuards[i], reason, g_medGuards[i].usedAnchorFallback);
        }
    }
}

static bool StartMedGuardForSuspect(const EntityRef& susRef, uint32_t susHandle, const Vec3& susPos,
                                    int pedCount, DWORD nowMs,
                                    const EntityRef* preferredCopRef = nullptr, uint32_t preferredCopHandle = 0) {
    if (!susRef.valid() || susHandle == 0) return false;
    for (int i = 0; i < MAX_MED_GUARDS; ++i) {
        if (g_medGuards[i].active && g_medGuards[i].suspectHandle == susHandle) return false;
    }
    MedGuardSession* freeSlot = nullptr;
    for (int i = 0; i < MAX_MED_GUARDS; ++i) {
        if (!g_medGuards[i].active) { freeSlot = &g_medGuards[i]; break; }
    }
    if (!freeSlot) return false;

    // Select 1-2 closest available on-foot cops within MED_GUARD_COP_SEARCH_R
    struct GuardCand { EntityRef ref; uint32_t handle; float d2; };
    GuardCand picked[MAX_GUARDS_PER_TARGET] = {};
    int pickCount = 0;

    if (preferredCopRef && preferredCopRef->valid() && preferredCopHandle != 0 && IsEntityAlivePed(*preferredCopRef)) {
        picked[pickCount++] = { *preferredCopRef, preferredCopHandle, 0.0f };
    }

    const float maxR2 = MED_GUARD_COP_SEARCH_R * MED_GUARD_COP_SEARCH_R;
    while (pickCount < MAX_GUARDS_PER_TARGET) {
        int bestIdx = -1;
        float bestD2 = maxR2;
        for (int ci = 0; ci < pedCount; ++ci) {
            const PedSnap& c = g_peds[ci];
            if (!c.isCop || c.inVehicle || c.handle == 0) continue;
            if (IsEntityInAnySession(c.ref, c.handle)) continue;
            bool alreadyPicked = false;
            for (int k = 0; k < pickCount; ++k) {
                if (picked[k].handle == c.handle) { alreadyPicked = true; break; }
            }
            if (alreadyPicked) continue;
            float d2 = DistSq(c.pos, susPos);
            if (d2 < bestD2 && fabsf(c.pos.z - susPos.z) <= 5.0f) {
                bestD2 = d2;
                bestIdx = ci;
            }
        }
        if (bestIdx < 0) break;
        picked[pickCount++] = { g_peds[bestIdx].ref, g_peds[bestIdx].handle, bestD2 };
    }

    // Always clear wanted & hostility immediately on tased/downed suspect; leave downed state untouched
    ClearSuspectWantedAndHostility(susRef);

    if (pickCount == 0) {
        LogMsg("[MED-GUARD] Tased/downed sus=0x%X wanted cleared; no available on-foot cop within %.0fm yet",
               susHandle, MED_GUARD_COP_SEARCH_R);
        return false;
    }

    *freeSlot = MedGuardSession{};
    freeSlot->active        = true;
    freeSlot->suspectRef    = susRef;
    freeSlot->suspectHandle = susHandle;
    freeSlot->initialSusPos = susPos;
    freeSlot->lastSusPos    = susPos;
    freeSlot->guardCount    = pickCount;
    freeSlot->startedMs     = nowMs;
    freeSlot->lastDiagLogMs = nowMs;

    for (int k = 0; k < pickCount; ++k) {
        freeSlot->guards[k].ref    = picked[k].ref;
        freeSlot->guards[k].handle = picked[k].handle;
        HolsterCopToUnarmed(picked[k].ref);
        Native_ClearPedTasks(picked[k].ref, true);
        Native_SetBlockingNonTempEvents(picked[k].ref, true);
        Native_SetPedKeepTask(picked[k].ref, true);
        IssueGuardApproach(freeSlot->guards[k], susRef, susPos, k, pickCount, nowMs);
    }
    PublishCoordinationState();

    LogMsg("[MED-GUARD] Started for tased/downed sus=0x%X (wantedCleared=1, guards=%d: cop0=0x%X cop1=0x%X)",
           susHandle, pickCount,
           pickCount > 0 ? freeSlot->guards[0].handle : 0u,
           pickCount > 1 ? freeSlot->guards[1].handle : 0u);

    TryMarkMedicalIncident(*freeSlot, nowMs);
    return true;
}

static void TickMedGuards(const Vec3& playerPos, int pedCount, DWORD nowMs) {
    for (int i = 0; i < MAX_MED_GUARDS; ++i) {
        MedGuardSession& mg = g_medGuards[i];
        if (!mg.active) continue;

        const DWORD elapsed = nowMs - mg.startedMs;
        if (!CallBoolE(N_DOES_ENTITY_EXIST, mg.suspectRef)) {
            ReleaseMedGuardCleanly(mg, "suspect_despawned", mg.usedAnchorFallback);
            continue;
        }
        mg.lastSusPos = Native_GetEntityCoords(mg.suspectRef);

        if (Dist(mg.lastSusPos, playerPos) > 120.0f || elapsed >= MED_GUARD_MAX_DURATION_MS) {
            ReleaseMedGuardCleanly(mg, "timeout_or_far", mg.usedAnchorFallback);
            continue;
        }

        // Target loaded into ambulance (or any vehicle) -> medical transport underway, release guards naturally.
        const bool susInVeh = CallBoolEI(N_IS_PED_IN_ANY_VEHICLE, mg.suspectRef, 0);
        if (susInVeh) {
            ReleaseMedGuardCleanly(mg, "suspect_loaded_in_vehicle", mg.usedAnchorFallback);
            continue;
        }

        // Target moved >8m away from original downed spot (carried/revived & walked away).
        const float distFromOrigin = Dist(mg.lastSusPos, mg.initialSusPos);
        if (elapsed >= 3000u && distFromOrigin > 8.0f) {
            ReleaseMedGuardCleanly(mg, "suspect_moved_away", mg.usedAnchorFallback);
            continue;
        }

        // Target revived / stood back up on their own and remained upright for 2s.
        const bool susStillDowned = !IsEntityAlivePed(mg.suspectRef) ||
                                    CallBoolE(N_IS_PED_RAGDOLL, mg.suspectRef) ||
                                    CallBoolE(N_IS_PED_BEING_STUNNED, mg.suspectRef) ||
                                    CallBoolE(N_WAS_PED_KNOCKED_OUT, mg.suspectRef);
        if (elapsed >= 6000u && !susStillDowned) {
            if (mg.recoveredSinceMs == 0) mg.recoveredSinceMs = nowMs;
            if ((nowMs - mg.recoveredSinceMs) >= 2000u) {
                ReleaseMedGuardCleanly(mg, "suspect_recovered", true);
                continue;
            }
        } else {
            mg.recoveredSinceMs = 0;
        }

        if (mg.usedAnchorFallback && mg.anchorRef.valid() && CallBoolE(N_DOES_ENTITY_EXIST, mg.anchorRef)) {
            MakeVirtualAnchorStealth(mg.anchorRef, false);
            // If a non-cop paramedic arrives on foot near the downed target, remove buried fallback anchor
            if (elapsed >= 12000u && mg.anchorRemovedMs == 0) {
                for (int pi = 0; pi < pedCount; ++pi) {
                    const PedSnap& p = g_peds[pi];
                    if (p.isCop || p.inVehicle || p.handle == mg.suspectHandle || p.handle == mg.anchorHandle) continue;
                    if (DistSq(p.pos, mg.lastSusPos) <= 6.0f * 6.0f) {
                        DestroyVirtualAnchor(mg.anchorRef);
                        mg.anchorHandle = 0;
                        mg.anchorRemovedMs = nowMs;
                        LogMsg("[MED-GUARD] Responder arrived near sus=0x%X -> removed buried fallback anchor", mg.suspectHandle);
                        break;
                    }
                }
            }
        }
        if (mg.anchorRemovedMs != 0 && (nowMs - mg.anchorRemovedMs) >= 8000u) {
            ReleaseMedGuardCleanly(mg, "fallback_medical_completed", true);
            continue;
        }

        if (mg.incidentId < 0) {
            if (mg.markRetries < 3 && (nowMs - mg.lastMarkTryMs) >= 500u) {
                TryMarkMedicalIncident(mg, nowMs);
            } else if (mg.markRetries >= 3 && elapsed >= 15000u) {
                ReleaseMedGuardCleanly(mg, "medical_mark_failed", false);
                continue;
            }
        } else {
            if ((nowMs - mg.lastAccelMs) >= 1000u) {
                const uint16_t units = ReadIncidentUnitCount(mg.incidentId);
                if (elapsed <= 20000u || units == 0) {
                    const float capSec = (mg.dispatchDelaySec > 0.0f) ? mg.dispatchDelaySec : 6.5f;
                    AccelerateMedIncidentResponse(mg.incidentId, capSec);
                }
                mg.lastAccelMs = nowMs;
            }
            if (elapsed >= MED_GUARD_INCIDENT_MIN_MS && !Native_IsIncidentValid(mg.incidentId, 0)) {
                ReleaseMedGuardCleanly(mg, "medical_incident_completed", false);
                continue;
            }
        }

        int aliveGuards = 0;
        for (int k = 0; k < mg.guardCount; ++k) {
            MedGuardCop& g = mg.guards[k];
            if (!IsEntityAlivePed(g.ref)) continue;
            ++aliveGuards;
            Vec3 cPos = Native_GetEntityCoords(g.ref);
            float d = Dist(cPos, mg.lastSusPos);
            if (!g.arrived) {
                if (d <= MED_GUARD_ARRIVED_DIST) {
                    g.arrived = true;
                    Native_ClearPedTasks(g.ref, false);
                    Native_TaskTurnToFaceEntity(g.ref, mg.suspectRef, 4000);
                    g.lastFaceMs = nowMs;
                    LogMsg("[MED-GUARD] Guard cop=0x%X arrived beside sus=0x%X (dist=%.2fm) -> standing watch",
                           g.handle, mg.suspectHandle, d);
                } else if ((nowMs - g.lastTaskMs) >= 2500u) {
                    IssueGuardApproach(g, mg.suspectRef, mg.lastSusPos, k, mg.guardCount, nowMs);
                }
            } else {
                if (d > MED_GUARD_REPOS_DIST) {
                    g.arrived = false;
                    IssueGuardApproach(g, mg.suspectRef, mg.lastSusPos, k, mg.guardCount, nowMs);
                } else if ((nowMs - g.lastFaceMs) >= 3500u) {
                    Native_TaskTurnToFaceEntity(g.ref, mg.suspectRef, 4000);
                    g.lastFaceMs = nowMs;
                }
            }
        }
        if (aliveGuards == 0) {
            ReleaseMedGuardCleanly(mg, "guards_lost", mg.usedAnchorFallback);
            continue;
        }
        if ((nowMs - mg.lastDiagLogMs) >= 10000u) {
            mg.lastDiagLogMs = nowMs;
            LogMsg("[MED-GUARD-TICK] sus=0x%X incId=%d valid=%d units=%u dist0=%.1fm downed=%d guardsAlive=%d elapsed=%lums",
                   mg.suspectHandle, mg.incidentId,
                   (mg.incidentId >= 0 && Native_IsIncidentValid(mg.incidentId, 0)) ? 1 : 0,
                   static_cast<unsigned>(ReadIncidentUnitCount(mg.incidentId)),
                   distFromOrigin, susStillDowned ? 1 : 0,
                   aliveGuards, static_cast<unsigned long>(elapsed));
        }
    }
}

static bool IsActiveRampageTestNpc(uint32_t handle);

static bool TryStartNewMedGuard(int pedCount, DWORD nowMs) {
    bool startedAny = false;
    for (int si = 0; si < pedCount; ++si) {
        const PedSnap& sus = g_peds[si];
        if (sus.isCop || sus.inVehicle || sus.isCuffed || sus.incapacitated) continue;
        // Root rule: plain ragdoll must NEVER clear wanted or start medical guard.
        // Only genuine knockout / taser stun (isStunnedOrKO) qualifies.
        if (!sus.isStunnedOrKO) continue;
        if (sus.isArmedGun || sus.isDeadlyMelee || sus.isShooting ||
            sus.wantedLevel >= 3 || IsRecentGunman(sus.handle, nowMs) ||
            IsActiveRampageTestNpc(sus.handle)) {
            continue;
        }
        if (WasSuspectHandled(sus.handle, nowMs)) continue;
        if (IsEntityInAnySession(sus.ref, sus.handle)) continue;
        if (!sus.isAnyWanted && !IsRecentWanted(sus.handle, nowMs)) continue;

        if (StartMedGuardForSuspect(sus.ref, sus.handle, sus.pos, pedCount, nowMs)) {
            startedAny = true;
        }
    }
    return startedAny;
}

// ============================================================================
// Police Cruiser Spatial Enumeration, Caching & Backup Selection
// ============================================================================
struct VehSpatialEntry {
    uintptr_t nodePtr;
    float     distSq;
    uint32_t  pad;
};
static_assert(sizeof(VehSpatialEntry) == 16, "VehSpatialEntry size mismatch");

static int FindFreeRearSeat(const EntityRef& veh) {
    if (CallBoolEI(N_IS_VEHICLE_SEAT_FREE, veh, 2)) return 2; // Right rear
    if (CallBoolEI(N_IS_VEHICLE_SEAT_FREE, veh, 1)) return 1; // Left rear
    return -1;
}

static int GetPedSeatInVehicle(const EntityRef& veh, const EntityRef& ped) {
    if (!veh.valid() || !ped.valid()) return -99;
    for (int seat = -1; seat <= 2; ++seat) {
        if (Native_GetPedInVehicleSeat(veh, seat) == ped) return seat;
    }
    return -99;
}

static int CountSuspectsInVehicle(const EntityRef& veh) {
    if (!IsEntityAliveVehicle(veh)) return 99;
    int n = 0;
    for (int seat = -1; seat <= 2; ++seat) {
        EntityRef occ = Native_GetPedInVehicleSeat(veh, seat);
        if (occ.valid() && IsEntityAlivePed(occ) && !IsPedACopFast(0, occ)) {
            ++n;
        }
    }
    return n;
}

static bool IsCruiserReadyForSuspect(const EntityRef& veh) {
    return (FindFreeRearSeat(veh) >= 0) && (CountSuspectsInVehicle(veh) < MAX_SUSPECTS_PER_CRUISER);
}

static int EnsureSuspectInRearSeat(ArrestSession& s, const char* tag) {
    if (!IsEntityAliveVehicle(s.vehRef) || !IsEntityAlivePed(s.suspectRef)) return -99;
    if (!CallBoolEE(N_IS_PED_SITTING_IN_VEHICLE, s.suspectRef, s.vehRef)) return -99;
    int actualSeat = GetPedSeatInVehicle(s.vehRef, s.suspectRef);
    if (actualSeat == 1 || actualSeat == 2) {
        s.rearSeat = actualSeat;
        return actualSeat;
    }
    int dstRear = FindFreeRearSeat(s.vehRef);
    if (dstRear < 0) {
        Native_ClearPedTasks(s.suspectRef, true);
        LogMsg("[%s] Suspect=0x%X landed in non-rear seat=%d and BOTH rear seats are full!",
               tag, s.suspectHandle, actualSeat);
        return -1;
    }
    Native_ClearPedTasks(s.suspectRef, true);
    Native_SetPedIntoVehicle(s.suspectRef, s.vehRef, dstRear);
    int verified = GetPedSeatInVehicle(s.vehRef, s.suspectRef);
    s.rearSeat = (verified == 1 || verified == 2) ? verified : dstRear;
    LogMsg("[%s] Suspect=0x%X landed in non-rear seat=%d -> relocated to rearSeat=%d (verified=%d)",
           tag, s.suspectHandle, actualSeat, dstRear, verified);
    return s.rearSeat;
}

static bool IsPoliceCruiser4Door(const EntityRef& vehRef, bool requireFreeRear) {
    if (!IsEntityAliveVehicle(vehRef)) return false;
    if (!g_buildVerified || !g_fnResolveVeh || !g_fnIsPoliceVeh) return false;

    EntityRef copy = vehRef;
    uintptr_t vehAddr = g_fnResolveVeh(&copy);
    if (vehAddr <= 0x10000) return false;

    uint8_t etype = 0;
    if (!SafeRead(vehAddr + 0x30, &etype) || etype != 2) return false;

    uintptr_t modelInfo = 0;
    uint32_t  vehHandle = 0;
    if (!SafeRead(vehAddr + 0x20, &modelInfo) || modelInfo <= 0x10000) return false;
    if (!SafeRead(vehAddr + 0x9C, &vehHandle) || vehHandle == 0) return false;

    if (!g_fnIsPoliceVeh(reinterpret_cast<void*>(modelInfo), vehHandle)) return false;

    uint64_t modelKey = CallU64E(N_GET_ENTITY_MODEL, vehRef);
    if (modelKey == 0ULL || Native_GetVehicleModelSeats(modelKey) < 4) return false;
    if (requireFreeRear && !IsCruiserReadyForSuspect(vehRef)) return false;
    return true;
}

static void HoldCruiserWaiting(const EntityRef& vehRef, const EntityRef& driverRef,
                               DWORD nowMs, DWORD& lastHaltMs) {
    if (!IsEntityAliveVehicle(vehRef)) return;
    if (lastHaltMs == 0 || (nowMs - lastHaltMs) >= 1800) {
        lastHaltMs = nowMs;
        float spd = CallFloatE(N_GET_ENTITY_SPEED, vehRef);
        if (spd > 0.5f) {
            Native_BringVehicleToHalt(vehRef, 3.0f, 20);
        }
        if (IsEntityAlivePed(driverRef) && CallBoolEE(N_IS_PED_SITTING_IN_VEHICLE, driverRef, vehRef)) {
            Native_TaskVehicleTempAction(driverRef, vehRef, 27, 20000); // brake & hold
        }
    }
}

static EntityRef GetCopOwnCruiser(const EntityRef& copRef, uint32_t copHandle, const Vec3& copPos,
                                  DWORD nowMs, const ArrestSession* excludeSess, int* outPrevSeat = nullptr) {
    if (outPrevSeat) *outPrevSeat = -99;
    EntityRef vehRef{};
    uint32_t  vehHandle = 0;
    int       prevSeat  = -99;

    if (!LookupCopVehicleTrack(copHandle, nowMs, vehRef, vehHandle, prevSeat)) {
        vehRef = Native_GetVehiclePedIsIn(copRef, true);
    }
    if (!vehRef.valid()) return EntityRef{0, 0};
    if (IsVehicleInAnySession(vehRef, excludeSess)) return EntityRef{0, 0};
    if (!IsPoliceCruiser4Door(vehRef, true)) return EntityRef{0, 0};

    float maxDist = fmaxf(g_cfg.searchCruiserRadius, 75.0f);
    if (Dist(copPos, Native_GetEntityCoords(vehRef)) > maxDist) return EntityRef{0, 0};

    // Reject if a non-cop (player, civilian, or suspect) occupies either front seat (-1 or 0)
    EntityRef drv = Native_GetPedInVehicleSeat(vehRef, -1);
    if (drv.valid() && IsEntityAlivePed(drv) && !IsPedACopFast(0, drv)) {
        return EntityRef{0, 0};
    }
    EntityRef fpass = Native_GetPedInVehicleSeat(vehRef, 0);
    if (fpass.valid() && IsEntityAlivePed(fpass) && !IsPedACopFast(0, fpass)) {
        return EntityRef{0, 0};
    }

    if (outPrevSeat) *outPrevSeat = prevSeat;
    return vehRef;
}

static EntityRef FindPartnerForOwnCruiser(const EntityRef& vehRef, uint32_t vehHandle,
                                          const EntityRef& arrestingCopRef, uint32_t arrestingCopHandle,
                                          int pedCount, DWORD nowMs,
                                          const ArrestSession* excludeSess, int& outPartnerSeatHint) {
    outPartnerSeatHint = -99;
    if (!IsEntityAliveVehicle(vehRef)) return EntityRef{0, 0};
    if (vehHandle == 0) vehHandle = ResolveVehicleHandle(vehRef);

    // Priority 1: partner still seated in seat -1 (driver) or seat 0 (front passenger)
    const int seatsToCheck[2] = { -1, 0 };
    for (int sIdx = 0; sIdx < 2; ++sIdx) {
        int seat = seatsToCheck[sIdx];
        EntityRef ped = Native_GetPedInVehicleSeat(vehRef, seat);
        if (ped.valid() && ped != arrestingCopRef && IsEntityAlivePed(ped) &&
            IsPedACopFast(0, ped) && !IsEntityInAnySession(ped, 0, excludeSess)) {
            outPartnerSeatHint = seat;
            return ped;
        }
    }

    // Priority 2: on-foot partner nearby who shares the same cruiser
    Vec3 vehPos = Native_GetEntityCoords(vehRef);
    EntityRef bestRef{};
    float bestD2 = 55.0f * 55.0f + 1.0f;
    int   bestSeatHint = -99;

    for (int i = 0; i < pedCount; ++i) {
        const PedSnap& p = g_peds[i];
        if (!p.isCop || p.inVehicle || p.handle == arrestingCopHandle) continue;
        if (IsEntityInAnySession(p.ref, p.handle, excludeSess)) continue;

        float d2 = DistSq(p.pos, vehPos);
        if (d2 > 55.0f * 55.0f) continue;

        bool match = false;
        int  seatHint = -99;
        EntityRef trackedVeh{};
        uint32_t  trackedHandle = 0;
        if (LookupCopVehicleTrack(p.handle, nowMs, trackedVeh, trackedHandle, seatHint)) {
            if (trackedVeh == vehRef || (vehHandle != 0 && trackedHandle == vehHandle)) {
                match = true;
            }
        }
        if (!match) {
            EntityRef lastVeh = Native_GetVehiclePedIsIn(p.ref, true);
            if (lastVeh.valid() && lastVeh == vehRef) {
                match = true;
                seatHint = -99;
            }
        }
        if (match && (!bestRef.valid() || d2 < bestD2)) {
            bestRef      = p.ref;
            bestD2       = d2;
            bestSeatHint = seatHint;
        }
    }

    if (bestRef.valid()) {
        outPartnerSeatHint = bestSeatHint;
    }
    return bestRef;
}

static EntityRef FindNearbyUsablePoliceCruiser(const Vec3& center, float radius,
                                              bool& outIsManned, EntityRef& outDriver,
                                              const ArrestSession* excludeSess = nullptr,
                                              bool requireManned = false) {
    outIsManned = false;
    outDriver   = EntityRef{0, 0};

    EntityRef bestUnocc{};
    float     bestUnoccD2 = radius * radius + 1.0f;
    EntityRef bestManned{};
    EntityRef bestMannedDriver{};
    float     bestMannedD2 = radius * radius + 1.0f;

    int totalVeh = 0;
    int policeVeh = 0;
    int usableVeh = 0;

    if (g_buildVerified && g_fnVehSpatialQuery && g_fnVehResolveEntry &&
        g_fnIsPoliceVeh && g_fnBuildVehRef) {
        void* spatialMgr = nullptr;
        if (SafeRead(g_gameBase + RVA_VEH_SPATIAL_MGR, &spatialMgr) &&
            reinterpret_cast<uintptr_t>(spatialMgr) > 0x10000) {
            alignas(16) float pos4[4] = { center.x, center.y, center.z, 0.0f };
            static VehSpatialEntry s_vehEntries[1024];
            int count = g_fnVehSpatialQuery(spatialMgr, pos4, radius, s_vehEntries, 1024, false);
            if (count > 1024) count = 1024;

            for (int i = 0; i < count; ++i) {
                if (s_vehEntries[i].nodePtr <= 0x10000) continue;
                uintptr_t key = 0;
                if (!SafeRead(s_vehEntries[i].nodePtr - 0x6F4, &key) || key == 0) continue;

                void* vehObj = g_fnVehResolveEntry(key);
                uintptr_t vehAddr = reinterpret_cast<uintptr_t>(vehObj);
                if (vehAddr <= 0x10000) continue;

                uint8_t etype = 0;
                if (!SafeRead(vehAddr + 0x30, &etype) || etype != 2) continue;

                uintptr_t modelInfo = 0;
                uint32_t  vehHandle = 0;
                if (!SafeRead(vehAddr + 0x20, &modelInfo) || modelInfo <= 0x10000) continue;
                if (!SafeRead(vehAddr + 0x9C, &vehHandle) || vehHandle == 0) continue;

                ++totalVeh;
                if (!g_fnIsPoliceVeh(reinterpret_cast<void*>(modelInfo), vehHandle)) continue;

                EntityRef vRef{0, 0};
                g_fnBuildVehRef(vehObj, &vRef, 2);
                if (!IsEntityAliveVehicle(vRef)) continue;

                uint64_t modelKey = CallU64E(N_GET_ENTITY_MODEL, vRef);
                if (modelKey == 0ULL || Native_GetVehicleModelSeats(modelKey) < 4) continue;

                ++policeVeh;
                if (IsVehicleInAnySession(vRef, excludeSess)) continue;
                if (!IsCruiserReadyForSuspect(vRef)) continue;
                EntityRef fpass = Native_GetPedInVehicleSeat(vRef, 0);
                if (fpass.valid() && IsEntityAlivePed(fpass) && !IsPedACopFast(0, fpass)) continue;

                float d2 = s_vehEntries[i].distSq;
                EntityRef drv = Native_GetPedInVehicleSeat(vRef, -1);
                if (!drv.valid()) {
                    if (!requireManned) {
                        ++usableVeh;
                        if (!bestUnocc.valid() || d2 < bestUnoccD2) {
                            bestUnocc   = vRef;
                            bestUnoccD2 = d2;
                        }
                    }
                } else if (IsEntityAlivePed(drv) && IsPedACopFast(0, drv) &&
                           !IsEntityInAnySession(drv, 0, excludeSess)) {
                    float spd = CallFloatE(N_GET_ENTITY_SPEED, vRef);
                    if (spd > 18.0f && d2 > 35.0f * 35.0f) continue;
                    ++usableVeh;
                    if (!bestManned.valid() || d2 < bestMannedD2) {
                        bestManned       = vRef;
                        bestMannedDriver = drv;
                        bestMannedD2     = d2;
                    }
                }
            }
        }
    }

    LogMsg("[VEHICLE] Scan around cop (r=%.0fm): totalVeh=%d police=%d usable=%d (unocc=%.1fm manned=%.1fm)",
           radius, totalVeh, policeVeh, usableVeh,
           bestUnocc.valid() ? sqrtf(bestUnoccD2) : -1.0f,
           bestManned.valid() ? sqrtf(bestMannedD2) : -1.0f);

    if (bestUnocc.valid() && bestManned.valid()) {
        if (bestUnoccD2 <= bestMannedD2) {
            outIsManned = false;
            return bestUnocc;
        }
        outIsManned = true;
        outDriver   = bestMannedDriver;
        return bestManned;
    }
    if (bestUnocc.valid()) {
        outIsManned = false;
        return bestUnocc;
    }
    if (bestManned.valid()) {
        outIsManned = true;
        outDriver   = bestMannedDriver;
        return bestManned;
    }

    // Native GET_CLOSEST_VEHICLE (0xC9BAE7E4AD0BA2FC) removed: it lacks a NULL
    // check on the vehicle seat component while holding RVA_NATIVE_MUTEX, which
    // caused a permanent deadlock when ViceHook caught 0xC0000005.
    return EntityRef{0, 0};
}

static int32_t GetCopAssignedIncidentId(uint32_t copHandle) {
    if (!g_buildVerified || !g_fnGetLawOrder || !g_fnGetLawSquad ||
        !g_fnGetLawIncident || copHandle == 0) {
        return -1;
    }
    void* order = g_fnGetLawOrder(copHandle);
    if (reinterpret_cast<uintptr_t>(order) <= 0x10000) return -1;
    uint32_t squadId = 0;
    if (!SafeRead(reinterpret_cast<uintptr_t>(order) + 0x14, &squadId)) return -1;
    void* squad = g_fnGetLawSquad(squadId);
    if (reinterpret_cast<uintptr_t>(squad) <= 0x10000) return -1;
    uint32_t incHandle = 0;
    if (!SafeRead(reinterpret_cast<uintptr_t>(squad) + 0x88, &incHandle)) return -1;
    void* incident = g_fnGetLawIncident(incHandle);
    if (reinterpret_cast<uintptr_t>(incident) <= 0x10000) return -1;
    int32_t incId = -1;
    if (!SafeRead(reinterpret_cast<uintptr_t>(incident) + 0x2C2C, &incId)) return -1;
    return incId;
}

static EntityRef FindDispatchedCruiserByIncident(const Vec3& copPos, int32_t targetIncId,
                                                 int pedCount, const ArrestSession* excludeSess,
                                                 bool allowNearbyFallback, float fallbackRadius,
                                                 EntityRef& outDriver, bool& outExactMatch,
                                                 int& outDrivingCops) {
    outDriver      = EntityRef{0, 0};
    outExactMatch  = false;
    outDrivingCops = 0;

    EntityRef bestExactVeh{};
    EntityRef bestExactDrv{};
    float     bestExactD2 = 300.0f * 300.0f + 1.0f;

    EntityRef bestFallbackVeh{};
    EntityRef bestFallbackDrv{};
    float     bestFallbackD2 = fallbackRadius * fallbackRadius + 1.0f;

    for (int i = 0; i < pedCount; ++i) {
        const PedSnap& p = g_peds[i];
        if (!p.isCop || !p.inVehicle) continue;
        ++outDrivingCops;
        if (IsEntityInAnySession(p.ref, p.handle, excludeSess)) continue;

        EntityRef veh = Native_GetVehiclePedIsIn(p.ref, false);
        if (!veh.valid()) continue;
        if (Native_GetPedInVehicleSeat(veh, -1) != p.ref) continue;
        if (IsVehicleInAnySession(veh, excludeSess)) continue;
        if (!IsPoliceCruiser4Door(veh, true)) continue;

        EntityRef fpass = Native_GetPedInVehicleSeat(veh, 0);
        if (fpass.valid() && IsEntityAlivePed(fpass) && !IsPedACopFast(0, fpass)) continue;

        Vec3 vPos = Native_GetEntityCoords(veh);
        float d2 = DistSq(copPos, vPos);

        int32_t copIncId = GetCopAssignedIncidentId(p.handle);
        if (targetIncId >= 0 && copIncId == targetIncId && d2 <= 300.0f * 300.0f) {
            if (!bestExactVeh.valid() || d2 < bestExactD2) {
                bestExactVeh = veh;
                bestExactDrv = p.ref;
                bestExactD2  = d2;
            }
        } else if (allowNearbyFallback && d2 <= fallbackRadius * fallbackRadius) {
            float spd = CallFloatE(N_GET_ENTITY_SPEED, veh);
            if (spd > 22.0f && d2 > 45.0f * 45.0f) continue;
            if (!bestFallbackVeh.valid() || d2 < bestFallbackD2) {
                bestFallbackVeh = veh;
                bestFallbackDrv = p.ref;
                bestFallbackD2  = d2;
            }
        }
    }

    if (bestExactVeh.valid()) {
        outDriver     = bestExactDrv;
        outExactMatch = true;
        return bestExactVeh;
    }
    if (bestFallbackVeh.valid()) {
        outDriver     = bestFallbackDrv;
        outExactMatch = false;
        return bestFallbackVeh;
    }
    return EntityRef{0, 0};
}

// ============================================================================
// Pacify Cuffed NPC & Find / Dispatch Cruiser
// ============================================================================
static void PacifyArrestedSuspect(ArrestSession& s) {
    if (s.pacified) return;
    s.pacified = true;

    ApplyCuffedPose(s.suspectRef, s.suspectHandle, true);
    Native_SetPedFleeAttributes(s.suspectRef, 0, false);
    ClearSuspectWantedAndHostility(s.suspectRef);

    Native_SetBlockingNonTempEvents(s.suspectRef, true);
    Native_SetPedKeepTask(s.suspectRef, true);

    Native_SetBlockingNonTempEvents(s.copRef, true);
    Native_SetPedKeepTask(s.copRef, true);

    MarkSuspectHandled(s.suspectHandle, GetTickCount(), false);
    LogMsg("[ARRESTED] suspect=0x%X cuffed & pacified by cop=0x%X", s.suspectHandle, s.copHandle);
}

static void ClaimMannedPatrolCruiser(ArrestSession& s, const EntityRef& cruiser,
                                     const EntityRef& drv, VehicleMode mode,
                                     bool driveToPullover, DWORD nowMs) {
    s.vehRef             = cruiser;
    s.backupDriverRef    = drv;
    s.backupDriverHandle = ResolveEntityHandle(drv);
    s.backupPartnerRef   = EntityRef{0, 0};
    s.backupPartnerHandle = 0;
    s.mode               = mode;

    EntityRef partner = Native_GetPedInVehicleSeat(cruiser, 0);
    if (IsEntityAlivePed(partner) && IsPedACopFast(0, partner) && !IsEntityInAnySession(partner, 0, &s)) {
        s.backupPartnerRef    = partner;
        s.backupPartnerHandle = ResolveEntityHandle(partner);
    }

    // Publish ownership BEFORE tasking so PoliceAiFix yields driver & partner immediately
    PublishCoordinationState();

    if (s.backupPartnerRef.valid()) {
        Native_SetBlockingNonTempEvents(s.backupPartnerRef, true);
        Native_SetPedKeepTask(s.backupPartnerRef, true);
    }

    Native_SetBlockingNonTempEvents(drv, true);
    Native_SetPedKeepTask(drv, true);
    Native_SetVehicleDoorsLocked(cruiser, 1);

    if (driveToPullover) {
        Native_ClearPedTasks(drv, false);
        Native_SetVehicleSiren(cruiser, true);
        Native_TaskVehicleDriveToCoordLongrange(drv, cruiser, s.pulloverPos,
                                                g_cfg.backupDriveSpeed, 6.0f, DRIVING_STYLE_EMERGENCY);
        float startD = Dist(Native_GetEntityCoords(cruiser), s.pulloverPos);
        s.backupStartDist     = startD;
        s.backupBestDist      = startD;
        s.backupLastImproveMs = nowMs;
        s.backupLastRerouteMs = nowMs;
        s.driveRetried        = false;
        s.longrangeRetried    = false;
        s.backupSlowSinceMs   = 0;
        s.lastDiagLogMs       = 0;
        TransitionState(s, STATE_WAIT_BACKUP_ARRIVE, nowMs);
    } else {
        Native_ClearPedTasks(drv, false);
        Native_BringVehicleToHalt(cruiser, 4.0f, 25);
        Native_TaskVehicleTempAction(drv, cruiser, 27, 25000);
        s.lastHaltReassertMs = nowMs;
        Native_SetVehicleSiren(cruiser, false);
        TransitionState(s, STATE_ESCORT_TO_CAR, nowMs);
    }
}

static bool RequestDispatchedPoliceCruiser(ArrestSession& s, const Vec3& copPos,
                                           const EntityRef& playerRef, DWORD nowMs) {
    if (!vh::spawnPed) {
        LogMsg("[DISPATCH] ViceHook spawnPed unavailable");
        return false;
    }

    // Have arresting cop guard the prisoner while waiting
    Native_TaskStandStill(s.suspectRef, 30000);
    Native_TaskTurnToFaceEntity(s.copRef, s.suspectRef, 30000);

    Vec3 pulloverPos = copPos;
    float pulloverHd = 0.0f;
    Native_GetClosestVehicleNodeWithHeading(copPos, pulloverPos, pulloverHd, 1);

    uint64_t anchorModelKey = CallU64E(N_GET_ENTITY_MODEL, s.suspectRef);
    if (anchorModelKey == 0ULL) {
        anchorModelKey = CallU64E(N_GET_ENTITY_MODEL, s.copRef);
    }
    if (anchorModelKey == 0ULL) {
        LogMsg("[DISPATCH] No loaded ped model key for dispatch anchor");
        return false;
    }

    alignas(16) float anchorPos4[4] = { pulloverPos.x, pulloverPos.y, pulloverPos.z - 8.0f, 0.0f };
    EntityRef anchorRef{0, 0};
    int pRet = vh::spawnPed(anchorModelKey, anchorPos4, 0.0f, &anchorRef);
    if (!pRet || !CallBoolE(N_DOES_ENTITY_EXIST, anchorRef)) {
        LogMsg("[DISPATCH] spawnPed for virtual dispatch anchor failed (ret=%d)", pRet);
        return false;
    }

    MakeVirtualAnchorStealth(anchorRef);

    uintptr_t anchorObj = 0;
    if (g_fnResolve) {
        EntityRef copy = anchorRef;
        anchorObj = g_fnResolve(&copy);
    }
    uint32_t anchorHandle = ResolveEntityHandle(anchorRef);
    uint32_t playerHandle = ResolveEntityHandle(playerRef);
    if (!EnsureAnchorLawComponents(anchorObj, anchorHandle, playerHandle)) {
        LogMsg("[DISPATCH] Failed to attach law ECS components to anchor=0x%X", anchorHandle);
        DestroyVirtualAnchor(anchorRef);
        return false;
    }

    vh::scriptWait(50);
    if (g_shutdown.load(std::memory_order_acquire) ||
        !IsEntityAlivePed(s.copRef) || !IsEntityAlivePed(s.suspectRef) ||
        !CallBoolE(N_DOES_ENTITY_EXIST, anchorRef)) {
        DestroyVirtualAnchor(anchorRef);
        return false;
    }
    MakeVirtualAnchorStealth(anchorRef);

    int incId = Native_CreateLawDispatchResponseForCoords(anchorRef, pulloverPos);
    if (incId < 0) {
        vh::scriptWait(100);
        CopyAnchorJurisdictionFromPlayer(anchorHandle, playerHandle);
        incId = Native_CreateLawDispatchResponseForCoords(anchorRef, pulloverPos);
    }
    if (incId < 0) {
        LogMsg("[DISPATCH] _CREATE_LAW_DISPATCH_RESPONSE_FOR_COORDS failed (anchor=0x%X)", anchorHandle);
        DestroyVirtualAnchor(anchorRef);
        return false;
    }

    s.dispatchAnchorRef    = anchorRef;
    s.dispatchAnchorHandle = anchorHandle;
    s.dispatchIncidentId   = incId;
    s.pulloverPos          = pulloverPos;
    s.mode                 = MODE_BACKUP_CAR;
    s.dispatchRetried      = false;
    s.lastDiagLogMs        = nowMs;
    s.lastAnchorStealthMs  = nowMs;
    s.lastDispatchPollMs   = 0;
    PublishCoordinationState();
    TransitionState(s, STATE_WAIT_DISPATCH_SPAWN, nowMs);

    LogMsg("[DISPATCH] Requested game police patrol cruiser incId=%d anchor=0x%X pullover=(%.1f,%.1f,%.1f)",
           incId, anchorHandle, pulloverPos.x, pulloverPos.y, pulloverPos.z);
    return true;
}

// ============================================================================
// Ped Pool Scan & Session Maintenance
// ============================================================================
static int ScanPeds(const EntityRef& playerRef, const EntityRef& secondaryRef, uintptr_t playerVt,
                    DWORD nowMs, bool forceResolveCops) {
    if (!g_buildVerified || !g_fnBuildRef) return 0;

    uintptr_t poolPtr = 0, base = 0, flagsPtr = 0;
    uint32_t  stride = 0, count = 0, mask = 0;
    if (!SafeRead(g_gameBase + RVA_PED_POOL, &poolPtr) || poolPtr <= 0x10000) return 0;
    SafeRead(poolPtr + 0x00, &base);
    SafeRead(poolPtr + 0x08, &stride);
    SafeRead(poolPtr + 0x0C, &count);
    SafeRead(poolPtr + 0x28, &flagsPtr);
    SafeRead(poolPtr + 0x30, &mask);
    if (base <= 0x10000 || stride < 0x100 || count == 0 || count > 4096) return 0;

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

    static DWORD s_lastWantedOrSessionMs = 0;
    const bool needCopVehScan = (ActiveSessionCount() > 0) ||
                                (s_lastWantedOrSessionMs != 0 && (nowMs - s_lastWantedOrSessionMs) <= 5000u);
    struct DeferredCop {
        uintptr_t pedObj;
        uint32_t  handle;
        bool      isScriptPed;
        bool      isOwnTestPed;
    };
    DeferredCop deferredCops[MAX_PEDS];
    int deferredCopCount = 0;
    bool needCopsNow = forceResolveCops;

    int found = 0;
    auto resolveCop = [&](uintptr_t pedObj, uint32_t handle, bool isScriptPed, bool isOwnTestPed) {
        if (found >= MAX_PEDS) return;
        EntityRef ref{0, 0};
        g_fnBuildRef(reinterpret_cast<void*>(pedObj), &ref, 2);
        if (!ref.valid() || ref == playerRef) return;
        if (secondaryRef.valid() && ref == secondaryRef) return;
        if (!CallBoolE(N_DOES_ENTITY_EXIST, ref)) return;
        if (CallBoolEI(N_IS_PED_DEAD_OR_DYING, ref, 0)) return;
        if (CallBoolE(N_IS_PED_A_PLAYER, ref)) return;
        if (playerRef.valid() && CallBoolEE(N_ARE_BOTH_PEDS_IN_SAME_BUDDY_GROUP, playerRef, ref)) return;
        if (playerRelGrp != 0u && CallU32E(N_GET_PED_RELATIONSHIP_GROUP_HASH, ref) == playerRelGrp) return;
        if (!isOwnTestPed && (isScriptPed || entity_script_guard::IsScriptLockedPed(g_gameBase, handle))) return;

        bool inVeh = Native_IsPedInAnyVehicle(ref, false);
        if (inVeh && needCopVehScan) {
            EntityRef vRef = Native_GetVehiclePedIsIn(ref, false);
            if (IsPoliceCruiser4Door(vRef, false)) {
                int seat = -2;
                if (Native_GetPedInVehicleSeat(vRef, -1) == ref) seat = -1;
                else if (Native_GetPedInVehicleSeat(vRef, 0) == ref) seat = 0;
                uint32_t vHandle = ResolveVehicleHandle(vRef);
                RecordCopVehicle(handle, vRef, vHandle, seat, nowMs);
            }
        }
        bool shooting = g_cfg.debugLog ? CallBoolE(N_IS_PED_SHOOTING, ref) : false;

        PedSnap& p = g_peds[found++];
        p.obj                 = pedObj;
        p.handle              = handle;
        p.ref                 = ref;
        p.pos                 = Native_GetEntityCoords(ref);
        p.isCop               = true;
        p.inVehicle           = inVeh;
        p.isArmedGun          = false;
        p.isDeadlyMelee       = false;
        p.isShooting          = shooting;
        p.wantedLevel         = 0;
        p.isAnyWanted         = false;
        p.hasWantedOrIncident = false;
        p.isCuffed            = false;
        p.incapacitated       = false;
        p.isDownedNonLethal   = false;
        p.isStunnedOrKO       = false;
    };

    for (uint32_t i = 0; i < count && found < MAX_PEDS; ++i) {
        if (flagsPtr > 0x10000 && mask != 0) {
            uint32_t fl = 0;
            if (!SafeRead(flagsPtr + static_cast<uintptr_t>(i) * 4, &fl)) continue;
            if ((fl & mask) != mask) continue;
        }
        uintptr_t pedObj = base + static_cast<uintptr_t>(i) * stride;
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
        // Skip mission / permanent / random-event script entities.
        // Whitelist our own PageDown test pair AND non-cop peds that already carry mod-attached C4A
        // (vanilla mission/random-event NPCs never have C4A; PursuitDispatch Shift+= test drivers do).
        const bool isOwnTestPed = IsOwnTestArrestHandle(handle);
        const bool isScriptPed = entity_script_guard::IsBlockedScriptPed(pedObj, g_cfg.filterPop7Peds);
        const bool hasC4A = (g_fnHasC4A && g_fnHasC4A(handle) != 0);
        if (isScriptPed && !isOwnTestPed && !hasC4A) continue;

        // Fast ECS pre-filter: skip innocent non-cop civilians without C4A and not in any active session
        // or recent-wanted grace window before calling BuildRef and per-ped Natives.
        bool preCop = false;
        if (g_fnGetLawComp && g_fnIsPedACop && g_fnHasC4A) {
            void* lc = g_fnGetLawComp(handle);
            preCop = lc && g_fnIsPedACop(lc, 0);
            if (!preCop && !hasC4A && !IsEntityInAnySession(EntityRef{0, 0}, handle) &&
                !IsRecentWanted(handle, nowMs)) {
                continue;
            }
        }

        if (preCop && !needCopsNow) {
            if (deferredCopCount < MAX_PEDS) {
                deferredCops[deferredCopCount++] = DeferredCop{ pedObj, handle, isScriptPed, isOwnTestPed };
            }
            continue;
        }
        if (preCop) {
            resolveCop(pedObj, handle, isScriptPed, isOwnTestPed);
            continue;
        }

        EntityRef ref{0, 0};
        g_fnBuildRef(reinterpret_cast<void*>(pedObj), &ref, 2);
        if (!ref.valid() || ref == playerRef) continue;
        if (secondaryRef.valid() && ref == secondaryRef) continue;
        if (!CallBoolE(N_DOES_ENTITY_EXIST, ref)) continue;
        if (CallBoolEI(N_IS_PED_DEAD_OR_DYING, ref, 0)) continue;
        if (CallBoolE(N_IS_PED_A_PLAYER, ref)) continue;
        if (playerRef.valid() && CallBoolEE(N_ARE_BOTH_PEDS_IN_SAME_BUDDY_GROUP, playerRef, ref)) continue;
        if (playerRelGrp != 0u && CallU32E(N_GET_PED_RELATIONSHIP_GROUP_HASH, ref) == playerRelGrp) continue;

        bool isCop = IsPedACopFast(handle, ref);
        if (isCop && !isOwnTestPed && (isScriptPed || entity_script_guard::IsScriptLockedPed(g_gameBase, handle))) continue;
        if (!isCop && !CallBoolE(N_IS_PED_HUMAN, ref)) continue;

        bool inVeh = Native_IsPedInAnyVehicle(ref, false);
        if (isCop && inVeh && needCopVehScan) {
            EntityRef vRef = Native_GetVehiclePedIsIn(ref, false);
            if (IsPoliceCruiser4Door(vRef, false)) {
                int seat = -2;
                if (Native_GetPedInVehicleSeat(vRef, -1) == ref) seat = -1;
                else if (Native_GetPedInVehicleSeat(vRef, 0) == ref) seat = 0;
                uint32_t vHandle = ResolveVehicleHandle(vRef);
                RecordCopVehicle(handle, vRef, vHandle, seat, nowMs);
            }
        }
        bool armedGun = false;
        bool shooting = isCop ? (g_cfg.debugLog ? CallBoolE(N_IS_PED_SHOOTING, ref) : false)
                              : CallBoolE(N_IS_PED_SHOOTING, ref);
        bool deadlyMelee = false;

        int  wantedLevel = 0;
        bool isAnyWanted = false;
        bool wantedOrInc = false;
        bool cuffed = false;
        bool incapacitated = false;
        bool downedNonLethal = false;
        bool stunnedOrKO = false;
        if (!isCop) {
            armedGun = CallBoolEI(N_IS_PED_ARMED, ref, 4);
            if (armedGun || shooting) {
                RecordRecentGunman(handle, nowMs);
            }
            cuffed = CallBoolE(N_IS_PED_CUFFED, ref);
            bool lethallyDown = IsPedLethallyDown(ref, handle);
            incapacitated = lethallyDown;
            if (!inVeh && !lethallyDown) {
                if (!cuffed) {
                    deadlyMelee = IsHoldingDeadlyMelee(ref);
                    bool isRag  = CallBoolE(N_IS_PED_RAGDOLL, ref);
                    bool isKO   = CallBoolE(N_WAS_PED_KNOCKED_OUT, ref) ||
                                  CallBoolEI(N_GET_IS_TASK_ACTIVE, ref, TASK_ID_KNOCKED_OUT);
                    bool isStun = CallBoolEI(N_IS_PED_BEING_STUNNED, ref, 0);
                    stunnedOrKO     = isStun || isKO;
                    downedNonLethal = isRag || stunnedOrKO;
                }
                wantedLevel = CallIntE(N_GET_PLAYER_WANTED_LEVEL, ref);
                isAnyWanted = (wantedLevel > 0) ||
                              Native_IsLawIncidentActive(ref);
                if (isAnyWanted) {
                    s_lastWantedOrSessionMs = nowMs;
                    if (!cuffed) RecordRecentWanted(handle, wantedLevel, nowMs);
                }
            }
            const bool arrestableStars = (wantedLevel >= 1 && wantedLevel <= 2);
            wantedOrInc = isAnyWanted && arrestableStars && !armedGun && !shooting && !deadlyMelee;
            needCopsNow = true;
        }

        PedSnap& p = g_peds[found++];
        p.obj                 = pedObj;
        p.handle              = handle;
        p.ref                 = ref;
        p.pos                 = Native_GetEntityCoords(ref);
        p.isCop               = isCop;
        p.inVehicle           = inVeh;
        p.isArmedGun          = armedGun;
        p.isDeadlyMelee       = deadlyMelee;
        p.isShooting          = shooting;
        p.wantedLevel         = wantedLevel;
        p.isAnyWanted         = isAnyWanted;
        p.hasWantedOrIncident = wantedOrInc;
        p.isCuffed            = cuffed;
        p.incapacitated       = incapacitated;
        p.isDownedNonLethal   = downedNonLethal;
        p.isStunnedOrKO       = stunnedOrKO;
    }

    if (needCopsNow && deferredCopCount > 0) {
        for (int ci = 0; ci < deferredCopCount && found < MAX_PEDS; ++ci) {
            const DeferredCop& dc = deferredCops[ci];
            resolveCop(dc.pedObj, dc.handle, dc.isScriptPed, dc.isOwnTestPed);
        }
    }
    return found;
}

static void RecordNativeArrestPair(uint32_t copHandle, uint32_t susHandle, DWORD nowMs);

static void TickSessions(const EntityRef& playerRef, const Vec3& playerPos, int pedCount, DWORD nowMs) {
    bool anyActive = false;
    for (int i = 0; i < MAX_ARRESTS; ++i) {
        if (g_sessions[i].active) { anyActive = true; break; }
    }
    if (!anyActive) return;
    PublishCoordinationState();

    for (int i = 0; i < MAX_ARRESTS; ++i) {
        ArrestSession& s = g_sessions[i];
        if (!s.active) continue;

        if (!IsEntityAlivePed(s.suspectRef)) {
            ReleaseSessionCleanly(s, "suspect_dead_or_gone", false);
            continue;
        }
        if (s.state != STATE_DEPARTING && IsPedLethallyDown(s.suspectRef, s.suspectHandle)) {
            ReleaseSessionCleanly(s, "suspect_lethally_incapacitated", false);
            continue;
        }
        const bool copAlive = IsEntityAlivePed(s.copRef);
        // Always guard: if arresting cop died except when backup/other cruiser is departing or cop already released
        if (s.state != STATE_DEPARTING && !s.copReleasedToFoot && !copAlive) {
            ReleaseSessionCleanly(s, "cop_dead_or_gone", false);
            continue;
        }

        const Vec3 copPos     = copAlive ? Native_GetEntityCoords(s.copRef) : playerPos;
        const Vec3 suspectPos = Native_GetEntityCoords(s.suspectRef);
        const DWORD elapsed   = nowMs - s.stateEnteredMs;

        switch (s.state) {
        case STATE_ARRESTING: {
            if (s.preboundOwnVehRef.valid() && IsEntityAliveVehicle(s.preboundOwnVehRef) &&
                s.ownCarPartnerRef.valid() && IsEntityAlivePed(s.ownCarPartnerRef)) {
                if (Native_GetPedInVehicleSeat(s.preboundOwnVehRef, -1) == s.ownCarPartnerRef) {
                    HoldCruiserWaiting(s.preboundOwnVehRef, s.ownCarPartnerRef, nowMs, s.lastHaltReassertMs);
                }
            }

            if (s.cuffBeatStartMs != 0) {
                if ((nowMs - s.cuffBeatStartMs) >= 800u) {
                    TransitionState(s, STATE_FIND_OR_CALL_VEHICLE, nowMs);
                }
                break;
            }

            if (!s.nativeArrestDispatched) {
                const int curWL = CallIntE(N_GET_PLAYER_WANTED_LEVEL, s.suspectRef);
                if (curWL >= 3) {
                    Native_SetCanLawArrest(s.suspectRef, false);
                    LogMsg("[ARREST] Aborting pre-cuff session for sus=0x%X (escalated to %d stars >= 3)",
                           s.suspectHandle, curWL);
                    ReleaseSessionCleanly(s, "escalated_3star", false);
                    break;
                }
            }

            if (s.nativeArrestDispatched && !s.nativeArrestFailed) {
                bool  cop89       = CallBoolEI(N_GET_IS_TASK_ACTIVE, s.copRef, TASK_ID_PAIRED_ARREST);
                bool  sus89       = CallBoolEI(N_GET_IS_TASK_ACTIVE, s.suspectRef, TASK_ID_PAIRED_ARREST);
                bool  susCuffed   = CallBoolE(N_IS_PED_CUFFED, s.suspectRef);
                bool  hitByCop    = Native_HasEntityBeenDamagedByEntity(s.suspectRef, s.copRef);
                DWORD animElapsed = nowMs - s.nativeArrestStartMs;
                float animDist    = Dist(copPos, suspectPos);

                if (cop89 && !s.nativeArrestActive) {
                    s.nativeArrestActive = true;
                    LogMsg("[ARREST-ANIM] Active! hash=0x%08X cop89=1 sus89=%d susCuffed=%d elapsed=%lums dist=%.2fm",
                           s.nativeArrestHash, sus89 ? 1 : 0, susCuffed ? 1 : 0,
                           static_cast<unsigned long>(animElapsed), animDist);
                }
                if (cop89 && sus89 && !s.nativeArrestPaired) {
                    s.nativeArrestPaired = true;
                    LogMsg("[ARREST-ANIM] PAIRED! hash=0x%08X cop89=1 sus89=1 susCuffed=%d elapsed=%lums dist=%.2fm",
                           s.nativeArrestHash, susCuffed ? 1 : 0,
                           static_cast<unsigned long>(animElapsed), animDist);
                }
                if (s.nativeArrestLastLogMs == 0 || (nowMs - s.nativeArrestLastLogMs) >= 500) {
                    s.nativeArrestLastLogMs = nowMs;
                    LogMsg("[ARREST-ANIM-TICK] hash=0x%08X cop89=%d sus89=%d paired=%d susCuffed=%d hit=%d elapsed=%lums dist=%.2fm",
                           s.nativeArrestHash, cop89 ? 1 : 0, sus89 ? 1 : 0,
                           s.nativeArrestPaired ? 1 : 0, susCuffed ? 1 : 0, hitByCop ? 1 : 0,
                           static_cast<unsigned long>(animElapsed), animDist);
                }

                // Anti-punch guard: if cop strikes suspect during Task 0x89, immediately abort to clean cuff
                if (hitByCop) {
                    Native_ClearEntityLastDamageEntity(s.suspectRef);
                    LogMsg("[ARREST-ANIM] Strike/damage detected on hash=0x%08X at %lums -> aborting Task 0x89 to clean cuff",
                           s.nativeArrestHash, static_cast<unsigned long>(animElapsed));
                    Native_ClearPedTasks(s.copRef, true);
                    if (s.suspectTempInvincible) {
                        Native_SetEntityInvincible(s.suspectRef, false);
                        s.suspectTempInvincible = false;
                    }
                    s.nativeArrestFailed = true;
                    Native_SetBlockingNonTempEvents(s.suspectRef, true);
                    Native_SetPedKeepTask(s.suspectRef, true);
                    Native_SetBlockingNonTempEvents(s.copRef, true);
                    Native_SetPedKeepTask(s.copRef, true);
                    Native_ClearPedTasks(s.suspectRef, true);
                    ApplyCuffedPose(s.suspectRef, s.suspectHandle, true);
                    ClearSuspectWantedAndHostility(s.suspectRef);
                    Native_TaskStandStill(s.suspectRef, 4000);
                    Native_TaskTurnToFaceEntity(s.copRef, s.suspectRef, 2000);
                    s.cuffBeatStartMs = nowMs;
                    break;
                }

                // v14: a failed standing attempt often had only the cop enter 0x5AC5EE48
                // (sus89=0). Retrying the SAME standing hash at the now-closer range gives
                // the full animation another chance before falling back to close/alternate;
                // only then use the close hash that looked like a push/kick.
                const DWORD retryAfterMs = static_cast<DWORD>(g_cfg.nativeArrestPairWaitMs);
                const bool cop89EndedEarly = (s.nativeArrestActive && !cop89 && !sus89 && animElapsed >= 350);
                if (!s.nativeArrestPaired && (animElapsed >= retryAfterMs || cop89EndedEarly)) {
                    const float maxRetryDist = g_cfg.nativeArrestStartDist + 0.6f;
                    const bool tooCloseForInPlace = (animDist < NATIVE_ARREST_MIN_DIST);
                    if (s.nativeArrestRetryCount < 3) {
                        if (animDist > maxRetryDist || tooCloseForInPlace) {
                            s.nativeArrestRetryCount++;
                            s.nativeArrestDispatched = false;
                            s.nativeArrestActive     = false;
                            s.arrestTurnIssued       = false;
                            s.arrestTurnStartMs      = 0;
                            s.arrestSpacingStartMs   = 0;
                            if (cop89) {
                                Native_ClearPedTasks(s.copRef, true);
                            }
                            if (s.suspectTempInvincible) {
                                Native_SetEntityInvincible(s.suspectRef, false);
                                s.suspectTempInvincible = false;
                            }
                            CalmSuspectHostility(s.suspectRef);
                            Native_SetPedFleeAttributes(s.suspectRef, 0, false);
                            Native_SetBlockingNonTempEvents(s.suspectRef, true);
                            Native_SetPedKeepTask(s.suspectRef, true);
                            Native_ClearPedTasks(s.suspectRef, true);
                            Native_TaskStandStill(s.suspectRef, 4000);
                            Native_SetBlockingNonTempEvents(s.copRef, true);
                            Native_SetPedKeepTask(s.copRef, true);
                            if (animDist > maxRetryDist) {
                                Native_TaskGoToEntity(s.copRef, s.suspectRef, 12000, NATIVE_ARREST_IDEAL_DIST, 1.8f);
                            } else {
                                Native_ClearPedTasks(s.copRef, true);
                                Native_TaskTurnToFaceEntity(s.copRef, s.suspectRef, 1200);
                            }
                            LogMsg("[ARREST-ANIM] Retry#%d deferred (dist=%.2fm %s, early=%d) -> %s",
                                   s.nativeArrestRetryCount, animDist,
                                   tooCloseForInPlace ? "< minDist" : "> maxDist",
                                   cop89EndedEarly ? 1 : 0,
                                   tooCloseForInPlace ? "stepping back" : "re-approaching");
                            break;
                        }
                        const uint32_t kRetryHashNoClose[3] = { ACTION_HASH_ARREST_ALT, g_cfg.nativeArrestHash, ACTION_HASH_ARREST_ALT };
                        const uint32_t kRetryHashWithClose[3] = { ACTION_HASH_ARREST_ALT, g_cfg.nativeArrestHash, ACTION_HASH_ARREST_CLOSE };
                        const char*    kRetryNameNoClose[3] = { "alternate", "standing", "alternate" };
                        const char*    kRetryNameWithClose[3] = { "alternate", "standing", "close" };
                        const uint32_t* kRetryHash = g_cfg.allowCloseArrestFallback ? kRetryHashWithClose : kRetryHashNoClose;
                        const char**    kRetryName = g_cfg.allowCloseArrestFallback ? kRetryNameWithClose : kRetryNameNoClose;
                        const int retryIdx = s.nativeArrestRetryCount++;
                        const uint32_t nextHash = kRetryHash[retryIdx];
                        CalmSuspectHostility(s.suspectRef);
                        Native_SetPedFleeAttributes(s.suspectRef, 0, false);
                        Native_SetBlockingNonTempEvents(s.suspectRef, !g_cfg.unblockSuspectForGrapple);
                        Native_SetPedKeepTask(s.suspectRef, false);
                        Native_ClearPedTasksImmediately(s.suspectRef, true, true);
                        Native_TaskStandStill(s.suspectRef, 4000);
                        Native_ClearPedTasksImmediately(s.copRef, true, true);
                        Native_ClearEntityLastDamageEntity(s.suspectRef);
                        if (StartNativePairedArrestAnim(s.copRef, s.suspectRef, nextHash)) {
                            s.nativeArrestStartMs   = nowMs;
                            s.nativeArrestLastLogMs = nowMs;
                            s.nativeArrestActive    = false;
                            s.nativeArrestHash      = nextHash;
                            LogMsg("[ARREST-ANIM] Retry#%d (%s, early=%d) in-place hash=0x%08X cop=0x%X -> sus=0x%X dist=%.2fm (prev cop89=%d sus89=%d)",
                                   retryIdx + 1, kRetryName[retryIdx], cop89EndedEarly ? 1 : 0, nextHash,
                                   s.copHandle, s.suspectHandle, animDist, cop89 ? 1 : 0, sus89 ? 1 : 0);
                            break;
                        }
                    }
                    if (cop89) {
                        Native_ClearPedTasks(s.copRef, true);
                    }
                    if (s.suspectTempInvincible) {
                        Native_SetEntityInvincible(s.suspectRef, false);
                        s.suspectTempInvincible = false;
                    }
                    s.nativeArrestFailed = true;
                    LogMsg("[ARREST-ANIM] Did not pair (hash=0x%08X cop89=%d sus89=%d dist=%.2fm) -> falling back to clean cuff beat",
                           s.nativeArrestHash, cop89 ? 1 : 0, sus89 ? 1 : 0, animDist);
                    Native_TaskGoToEntity(s.copRef, s.suspectRef, 12000, 1.35f, 1.8f);
                    break;
                }

                // Early break/shove guard: if paired Task 0x89 breaks off early
                // before cuffing completes (!cop89 && !susCuffed && animElapsed < 3500ms),
                // re-approach and retry Task 0x89 instead of snap-cuffing immediately.
                if (s.nativeArrestPaired && !cop89 && !susCuffed && animElapsed < 3500) {
                    if (s.nativeArrestRetryCount < 3) {
                        s.nativeArrestRetryCount++;
                        s.nativeArrestDispatched = false;
                        s.nativeArrestPaired     = false;
                        s.nativeArrestActive     = false;
                        s.arrestTurnIssued       = false;
                        s.arrestTurnStartMs      = 0;
                        s.arrestSpacingStartMs   = 0;
                        if (s.suspectTempInvincible) {
                            Native_SetEntityInvincible(s.suspectRef, false);
                            s.suspectTempInvincible = false;
                        }
                        CalmSuspectHostility(s.suspectRef);
                        Native_SetPedFleeAttributes(s.suspectRef, 0, false);
                        Native_SetBlockingNonTempEvents(s.suspectRef, true);
                        Native_SetPedKeepTask(s.suspectRef, true);
                        Native_ClearPedTasks(s.suspectRef, true);
                        Native_TaskStandStill(s.suspectRef, 4000);
                        Native_SetBlockingNonTempEvents(s.copRef, true);
                        Native_SetPedKeepTask(s.copRef, true);
                        Native_TaskGoToEntity(s.copRef, s.suspectRef, 12000, 1.35f, 1.8f);
                        LogMsg("[ARREST-ANIM] Early break/shove (hash=0x%08X elapsed=%lums dist=%.2fm sus89=%d susCuffed=0) -> retry#%d re-approaching",
                               s.nativeArrestHash, static_cast<unsigned long>(animElapsed), animDist,
                               sus89 ? 1 : 0, s.nativeArrestRetryCount);
                        break;
                    }
                    if (sus89) {
                        Native_ClearPedTasks(s.suspectRef, true);
                    }
                    if (s.suspectTempInvincible) {
                        Native_SetEntityInvincible(s.suspectRef, false);
                        s.suspectTempInvincible = false;
                    }
                    s.nativeArrestFailed = true;
                    LogMsg("[ARREST-ANIM] Early break/shove retries exhausted (hash=0x%08X elapsed=%lums dist=%.2fm) -> falling back to clean cuff beat",
                           s.nativeArrestHash, static_cast<unsigned long>(animElapsed), animDist);
                    Native_TaskGoToEntity(s.copRef, s.suspectRef, 12000, 1.35f, 1.8f);
                    break;
                }

                bool animDone = (s.nativeArrestPaired && !cop89 && animElapsed >= 3500) ||
                                (s.nativeArrestPaired && susCuffed && animElapsed >= 1200);
                bool animCap  = (s.nativeArrestPaired && animElapsed >= static_cast<DWORD>(g_cfg.nativeArrestAnimCapMs));
                if (animDone || animCap) {
                    if (cop89) {
                        Native_ClearPedTasks(s.copRef, false);
                    }
                    if (s.suspectTempInvincible) {
                        Native_SetEntityInvincible(s.suspectRef, false);
                        s.suspectTempInvincible = false;
                    }
                    Native_SetBlockingNonTempEvents(s.suspectRef, true);
                    Native_SetPedKeepTask(s.suspectRef, true);
                    Native_SetBlockingNonTempEvents(s.copRef, true);
                    Native_SetPedKeepTask(s.copRef, true);
                    bool bbOk = ApplyCuffedPose(s.suspectRef, s.suspectHandle, true);
                    ClearSuspectWantedAndHostility(s.suspectRef);
                    Native_TaskStandStill(s.suspectRef, 4000);
                    Native_TaskTurnToFaceEntity(s.copRef, s.suspectRef, 2000);
                    s.cuffBeatStartMs = nowMs;
                    LogMsg("[ARREST-ANIM] Done (hash=0x%08X paired=%d cop89=%d sus89=%d susCuffed=%d cap=%d elapsed=%lums dist=%.2fm bbOk=%d wantedCleared=1)",
                           s.nativeArrestHash, s.nativeArrestPaired ? 1 : 0,
                           cop89 ? 1 : 0, sus89 ? 1 : 0, susCuffed ? 1 : 0,
                           animCap ? 1 : 0, static_cast<unsigned long>(animElapsed), animDist, bbOk ? 1 : 0);
                }
                break;
            }

            float d = Dist(copPos, suspectPos);
            const DWORD arrestTimeoutLimit = static_cast<DWORD>(g_cfg.arrestTimeoutMs + 6000) +
                                             ((s.pendingWakeUp || s.wakeUpIssuedMs != 0) ? 10000u : 0u);
            if (d > 45.0f || elapsed > arrestTimeoutLimit) {
                LogMsg("[ARREST] Timeout/fled details: cop=0x%X sus=0x%X dist=%.1fm elapsed=%lums limit=%lums",
                       s.copHandle, s.suspectHandle, d, static_cast<unsigned long>(elapsed),
                       static_cast<unsigned long>(arrestTimeoutLimit));
                ReleaseSessionCleanly(s, "arrest_timeout_or_fled", false);
                break;
            }
            if (s.lastDistCheckMs == 0) {
                s.lastDistCheckMs = nowMs;
                s.lastDist        = d;
            }
            if (s.lastDiagLogMs == 0 || (nowMs - s.lastDiagLogMs) >= 3000) {
                s.lastDiagLogMs = nowMs;
                LogMsg("[ARREST-TICK] cop=0x%X sus=0x%X dist=%.1fm elapsed=%lums closeSince=%lu assist=%d",
                       s.copHandle, s.suspectHandle, d, static_cast<unsigned long>(elapsed),
                       s.closeInArrestSinceMs ? static_cast<unsigned long>(nowMs - s.closeInArrestSinceMs) : 0UL,
                       s.approachFallbackIssued ? 1 : 0);
            }

            // Non-lethal tased/knocked-down suspect: clear wanted, keep naturally downed (no get-up),
            // hand off to MedGuard (1-2 guard cops + native medical incident).
            if (!s.nativeArrestDispatched && s.cuffBeatStartMs == 0 &&
                IsPedNonLethalDown(s.suspectRef, s.suspectHandle)) {
                EntityRef handSusRef = s.suspectRef;
                uint32_t  handSusH   = s.suspectHandle;
                EntityRef handCopRef = s.copRef;
                uint32_t  handCopH   = s.copHandle;
                CleanupDispatchAnchor(s);
                if (s.ownCarPartnerRef.valid() && IsEntityAlivePed(s.ownCarPartnerRef)) {
                    ReleaseCopToFootPatrol(s.ownCarPartnerRef);
                }
                if (s.suspectTempInvincible && CallBoolE(N_DOES_ENTITY_EXIST, s.suspectRef)) {
                    Native_SetEntityInvincible(s.suspectRef, false);
                }
                s = ArrestSession{};
                PublishCoordinationState();
                LogMsg("[MED-GUARD] Suspect=0x%X downed non-lethally during arrest (dist=%.2fm) -> handing off to medical guard",
                       handSusH, d);
                if (!StartMedGuardForSuspect(handSusRef, handSusH, suspectPos, pedCount, nowMs, &handCopRef, handCopH)) {
                    ReleaseCopToFootPatrol(handCopRef);
                }
                break;
            }

            if (s.pendingWakeUp) {
                if (d <= 2.4f) {
                    const bool isRag = CallBoolE(N_IS_PED_RAGDOLL, s.suspectRef);
                    const bool isStun = CallBoolEI(N_IS_PED_BEING_STUNNED, s.suspectRef, 0);
                    const bool isKO = CallBoolE(N_WAS_PED_KNOCKED_OUT, s.suspectRef);
                    const bool hasTaskKO = CallBoolEI(N_GET_IS_TASK_ACTIVE, s.suspectRef, TASK_ID_KNOCKED_OUT);
                    const bool isGettingUp = CallBoolE(N_IS_PED_GETTING_UP, s.suspectRef);

                    CalmSuspectHostility(s.suspectRef);
                    Native_SetPedFleeAttributes(s.suspectRef, 0, false);
                    Native_SetPedKeepTask(s.suspectRef, false);
                    Native_SetBlockingNonTempEvents(s.suspectRef, false);
                    if (hasTaskKO || isKO) {
                        Native_TaskKnockedOutSetDuration(s.suspectRef, 0);
                    }
                    if (!isRag && isStun && !isGettingUp) {
                        Native_ClearPedTasks(s.suspectRef, false);
                    }
                    if (!isGettingUp) {
                        Native_RequestPedGetUp(s.suspectRef, 0, 0, 0, 0.125f);
                    }
                    if (!s.copHolstered) {
                        s.copHolstered = true;
                        HolsterCopToUnarmed(s.copRef);
                    }
                    Native_TaskTurnToFaceEntity(s.copRef, s.suspectRef, 4000);
                    s.pendingWakeUp = false;
                    s.wakeUpIssuedMs = nowMs;
                    s.wakeUpLastRetryMs = nowMs;
                    s.wakeUpForcedTried = false;
                    s.wakeUpGettingUpSeen = isGettingUp;
                    s.wakeUpComplete = false;
                    s.wakeUpFallbackUsed = false;
                    s.arrestSpacingStartMs = 0;
                    s.closeInArrestSinceMs = 0;
                    s.lastDistCheckMs = nowMs;
                    s.lastDist = d;
                    LogMsg("[WAKE] Cop arrived at dist=%.2fm -> triggered native get-up for sus=0x%X (rag=%d stun=%d ko=%d taskKO=%d getup=%d)",
                           d, s.suspectHandle, isRag ? 1 : 0, isStun ? 1 : 0, isKO ? 1 : 0,
                           hasTaskKO ? 1 : 0, isGettingUp ? 1 : 0);
                    break;
                }
                if ((nowMs - s.lastDistCheckMs) >= 1800) {
                    if ((s.lastDist - d) < 0.6f) {
                        s.wakeUpApproachStalls++;
                        if (s.wakeUpApproachStalls >= 4 && d > 4.0f) {
                            LogMsg("[WAKE] Approach stalled %dx at dist=%.1fm -> releasing stuck cop=0x%X from downed sus=0x%X",
                                   s.wakeUpApproachStalls, d, s.copHandle, s.suspectHandle);
                            ReleaseSessionCleanly(s, "wakeup_approach_stalled", false);
                            break;
                        }
                        s.approachFallbackIssued = true;
                        Native_TaskGoToEntity(s.copRef, s.suspectRef, 12000, WAKEUP_APPROACH_STOP_DIST, 1.8f);
                        LogMsg("[WAKE] Approach re-issue for cop=0x%X -> downed sus=0x%X (dist=%.1fm prev=%.1fm stalls=%d)",
                               s.copHandle, s.suspectHandle, d, s.lastDist, s.wakeUpApproachStalls);
                    } else {
                        s.wakeUpApproachStalls = 0;
                    }
                    s.lastDist = d;
                    s.lastDistCheckMs = nowMs;
                }
                break;
            }

            if (s.wakeUpIssuedMs != 0 && !s.wakeUpComplete) {
                DWORD wakeElapsed = nowMs - s.wakeUpIssuedMs;
                bool stillRagdoll = CallBoolE(N_IS_PED_RAGDOLL, s.suspectRef);
                bool stillStunned = CallBoolEI(N_IS_PED_BEING_STUNNED, s.suspectRef, 0);
                bool stillTaskKO  = CallBoolEI(N_GET_IS_TASK_ACTIVE, s.suspectRef, TASK_ID_KNOCKED_OUT);
                bool gettingUp    = CallBoolE(N_IS_PED_GETTING_UP, s.suspectRef);

                if (gettingUp && !s.wakeUpGettingUpSeen) {
                    s.wakeUpGettingUpSeen = true;
                    Native_SetBlockingNonTempEvents(s.suspectRef, true);
                    Native_SetPedFleeAttributes(s.suspectRef, 0, false);
                    LogMsg("[WAKE] Suspect=0x%X playing native get-up animation (elapsed=%lums rag=%d stun=%d taskKO=%d)",
                           s.suspectHandle, static_cast<unsigned long>(wakeElapsed),
                           stillRagdoll ? 1 : 0, stillStunned ? 1 : 0, stillTaskKO ? 1 : 0);
                }
                if (gettingUp && wakeElapsed < 7500u) {
                    break;
                }

                bool stillDown = stillRagdoll || stillTaskKO || (stillStunned && !s.wakeUpGettingUpSeen);
                if (stillDown) {
                    if (!s.wakeUpForcedTried && wakeElapsed >= 700u) {
                        s.wakeUpForcedTried = true;
                        s.wakeUpLastRetryMs = nowMs;
                        if (stillTaskKO) {
                            Native_TaskKnockedOutSetDuration(s.suspectRef, 0);
                        }
                        if (!stillRagdoll && stillStunned) {
                            Native_ClearPedTasks(s.suspectRef, false);
                        }
                        bool forcedOk = PostForcedNativeGetUpEvent(s.suspectRef);
                        if (!forcedOk) {
                            Native_RequestPedGetUp(s.suspectRef, 0, 0, 0, 0.125f);
                        }
                        LogMsg("[WAKE] Escalated to forced native get-up (Event 0x127 force=1 ok=%d) for sus=0x%X at %lums (rag=%d stun=%d taskKO=%d)",
                               forcedOk ? 1 : 0, s.suspectHandle, static_cast<unsigned long>(wakeElapsed),
                               stillRagdoll ? 1 : 0, stillStunned ? 1 : 0, stillTaskKO ? 1 : 0);
                        break;
                    } else if (wakeElapsed >= 2000u && wakeElapsed < 6500u && (nowMs - s.wakeUpLastRetryMs) >= 1200u) {
                        s.wakeUpLastRetryMs = nowMs;
                        if (stillTaskKO) {
                            Native_TaskKnockedOutSetDuration(s.suspectRef, 0);
                        }
                        if (!stillRagdoll && stillStunned) {
                            Native_ClearPedTasks(s.suspectRef, false);
                        }
                        if (!PostForcedNativeGetUpEvent(s.suspectRef)) {
                            Native_RequestPedGetUp(s.suspectRef, 0, 0, 0, 0.125f);
                        }
                        LogMsg("[WAKE] Retry native get-up for sus=0x%X at %lums (rag=%d stun=%d taskKO=%d)",
                               s.suspectHandle, static_cast<unsigned long>(wakeElapsed),
                               stillRagdoll ? 1 : 0, stillStunned ? 1 : 0, stillTaskKO ? 1 : 0);
                        break;
                    } else if (wakeElapsed < 6500u) {
                        break;
                    } else {
                        s.wakeUpFallbackUsed = true;
                        CalmSuspectHostility(s.suspectRef);
                        Native_ClearPedTasksImmediately(s.suspectRef, true, true);
                        LogMsg("[WAKE] Timeout 6.5s fallback ClearPedTasksImmediately for sus=0x%X (rag=%d stun=%d taskKO=%d)",
                               s.suspectHandle, stillRagdoll ? 1 : 0, stillStunned ? 1 : 0, stillTaskKO ? 1 : 0);
                    }
                }

                if (!s.wakeUpGettingUpSeen && !s.wakeUpFallbackUsed && wakeElapsed < 500u) {
                    break;
                }

                s.wakeUpComplete = true;
                if (g_cfg.nativeTaskArrestMode && IsNativeAvailable(N_TASK_ARREST_PED)) {
                    EntityRef copRefCopy = s.copRef;
                    EntityRef susRefCopy = s.suspectRef;
                    uint32_t  copHCopy   = s.copHandle;
                    uint32_t  susHCopy   = s.suspectHandle;
                    bool getupSeen       = s.wakeUpGettingUpSeen;
                    bool forcedTried     = s.wakeUpForcedTried;
                    bool fallbackUsed    = s.wakeUpFallbackUsed;
                    ReleaseSessionCleanly(s, "wakeup_handoff_to_native_arrest", false, false);
                    if (IsEntityAlivePed(copRefCopy) && IsEntityAlivePed(susRefCopy)) {
                        Native_SetCanLawArrest(susRefCopy, true);
                        Native_SetPedFleeAttributes(susRefCopy, 0, false);
                        Native_SetBlockingNonTempEvents(susRefCopy, false);
                        Native_SetPedKeepTask(susRefCopy, false);
                        Native_SetBlockingNonTempEvents(copRefCopy, false);
                        Native_SetPedKeepTask(copRefCopy, false);
                        Native_TaskArrestPed(copRefCopy, susRefCopy);
                        Native_SetPedConfigFlag(copRefCopy, 146, true);
                        RecordNativeArrestPair(copHCopy, susHCopy, nowMs);
                        LogMsg("[WAKE->NATIVE-ARREST] Suspect=0x%X stood up cleanly (elapsed=%lums getupSeen=%d forced=%d fallback=%d dist=%.2fm) -> handed to native TASK_ARREST_PED (cop=0x%X)",
                               susHCopy, static_cast<unsigned long>(wakeElapsed),
                               getupSeen ? 1 : 0, forcedTried ? 1 : 0, fallbackUsed ? 1 : 0, d, copHCopy);
                    }
                    break;
                }
                CalmSuspectHostility(s.suspectRef);
                Native_SetBlockingNonTempEvents(s.suspectRef, true);
                Native_SetPedKeepTask(s.suspectRef, true);
                Native_SetPedFleeAttributes(s.suspectRef, 0, false);
                Native_ClearPedTasks(s.suspectRef, true);
                Native_TaskStandStill(s.suspectRef, 12000);
                if (d > g_cfg.nativeArrestStartDist) {
                    Native_TaskGoToEntity(s.copRef, s.suspectRef, 12000, NATIVE_ARREST_IDEAL_DIST, 1.8f);
                } else {
                    // Stop residual walk-up motion so cop does not slide chest-to-chest (0.50m)
                    Native_ClearPedTasks(s.copRef, false);
                    Native_TaskTurnToFaceEntity(s.copRef, s.suspectRef, 1200);
                }
                // Give the standing arrest phase a fresh timeout window after wakeup finishes
                s.stateEnteredMs = nowMs;
                s.lastDistCheckMs = nowMs;
                s.lastDist = d;
                LogMsg("[WAKE] Suspect=0x%X stood up cleanly (elapsed=%lums getupSeen=%d forced=%d fallback=%d dist=%.2fm) -> proceeding to arrest anim",
                       s.suspectHandle, static_cast<unsigned long>(wakeElapsed),
                       s.wakeUpGettingUpSeen ? 1 : 0, s.wakeUpForcedTried ? 1 : 0,
                       s.wakeUpFallbackUsed ? 1 : 0, d);
                break;
            }

            if (g_cfg.useNativeArrestAnim && !s.nativeArrestDispatched && !s.nativeArrestFailed) {
                const float triggerDist = (s.arrestTurnIssued || s.arrestSpacingStartMs != 0)
                    ? (g_cfg.nativeArrestStartDist + 0.35f)
                    : g_cfg.nativeArrestStartDist;
                if (d <= triggerDist) {
                    // Direction vector (nx, ny) points FROM cop TO suspect.
                    // dot = susFwd . (nx, ny): +1.0 = suspect facing AWAY (cop behind), -1.0 = facing TOWARD cop.
                    // Live testing proved Task 0x89 (0x5AC5EE48) from behind (dot > +0.5) triggers a 0.6s shove
                    // (dist 1.2m -> 2.5m, cop89=0), whereas front/side entry (dot <= 0) locks into full cuffing!
                    float vx = suspectPos.x - copPos.x;
                    float vy = suspectPos.y - copPos.y;
                    float vLen = sqrtf(vx * vx + vy * vy);
                    float nx = 0.0f, ny = 1.0f;
                    float dot = -1.0f;
                    float targetFaceCopRad = 0.0f;
                    if (vLen > 0.01f) {
                        nx = vx / vLen;
                        ny = vy / vLen;
                        Vec3 susFwd = Native_GetEntityForwardVector(s.suspectRef);
                        float fLen = sqrtf(susFwd.x * susFwd.x + susFwd.y * susFwd.y);
                        if (fLen > 0.01f) {
                            dot = (susFwd.x / fLen) * nx + (susFwd.y / fLen) * ny;
                        }
                        // GTA heading: fwd = (-sin(h), cos(h)). Want fwd = (-nx, -ny) (suspect faces cop).
                        targetFaceCopRad = atan2f(nx, -ny);
                        if (targetFaceCopRad < 0.0f) targetFaceCopRad += 6.2831853f;
                    }

                    // 1) Min pairing distance guard: if cop walked chest-to-chest (<0.88m, e.g. 0.50m),
                    //    have cop step back cleanly to ~1.22m so Task 0x89 can pair reliably.
                    if (d < NATIVE_ARREST_MIN_DIST) {
                        if (s.arrestSpacingStartMs == 0) {
                            s.arrestSpacingStartMs = nowMs;
                            s.copHolstered = true;
                            HolsterCopToUnarmed(s.copRef);
                            HolsterCopToUnarmed(s.suspectRef);
                            CalmSuspectHostility(s.suspectRef);
                            Native_SetPedFleeAttributes(s.suspectRef, 0, false);
                            Native_SetBlockingNonTempEvents(s.suspectRef, true);
                            Native_SetPedKeepTask(s.suspectRef, true);
                            Native_ClearPedTasks(s.suspectRef, true);
                            Native_TaskStandStill(s.suspectRef, 4000);
                            Vec3 backPos{
                                suspectPos.x - nx * NATIVE_ARREST_STEPBACK_DIST,
                                suspectPos.y - ny * NATIVE_ARREST_STEPBACK_DIST,
                                copPos.z
                            };
                            Native_SetBlockingNonTempEvents(s.copRef, true);
                            Native_SetPedKeepTask(s.copRef, true);
                            Native_ClearPedTasks(s.copRef, true);
                            Native_TaskGoStraightToCoord(s.copRef, backPos, 1.3f, 1000, true, 0.2f, s.suspectRef);
                            LogMsg("[ARREST-ANIM] Too close (dist=%.2fm < %.2fm) -> cop=0x%X stepping back to %.2fm",
                                   d, NATIVE_ARREST_MIN_DIST, s.copHandle, NATIVE_ARREST_STEPBACK_DIST);
                            break;
                        }
                        if ((nowMs - s.arrestSpacingStartMs) < NATIVE_ARREST_SPACING_MAX_MS) {
                            break;
                        }
                    }

                    // 2) Anti-shove facing turn: if suspect faces AWAY from cop (dot > 0.15),
                    //    pivot suspect in place toward cop (~0.35-0.65s) so Task 0x89 enters
                    //    the front/side cuffing lock instead of the rear shove branch.
                    if (!s.arrestTurnIssued && dot > 0.15f) {
                        s.arrestTurnIssued  = true;
                        s.arrestTurnStartMs = nowMs;
                        s.copHolstered      = true;
                        HolsterCopToUnarmed(s.copRef);
                        HolsterCopToUnarmed(s.suspectRef);
                        CalmSuspectHostility(s.suspectRef);
                        Native_SetPedFleeAttributes(s.suspectRef, 0, false);
                        Native_SetBlockingNonTempEvents(s.suspectRef, true);
                        Native_SetPedKeepTask(s.suspectRef, true);
                        Native_SetBlockingNonTempEvents(s.copRef, true);
                        Native_SetPedKeepTask(s.copRef, true);
                        Native_ClearPedTasks(s.copRef, true);
                        Native_TaskTurnToFaceEntity(s.copRef, s.suspectRef, 1200);
                        Native_ClearPedTasks(s.suspectRef, true);
                        Native_TaskAchieveHeading(s.suspectRef, targetFaceCopRad, 700);
                        LogMsg("[ARREST-ANIM] Face-cop turn: sus=0x%X turning toward cop=0x%X (dot=%.2f dist=%.2fm targetH=%.2frad)",
                               s.suspectHandle, s.copHandle, dot, d, targetFaceCopRad);
                        break;
                    }
                    if (s.arrestTurnIssued) {
                        const DWORD turnElapsed = nowMs - s.arrestTurnStartMs;
                        if (dot > -0.25f && turnElapsed < 650) {
                            break;
                        }
                    }

                    s.arrestSpacingStartMs  = 0;
                    s.copHolstered          = true;
                    HolsterCopToUnarmed(s.copRef);
                    HolsterCopToUnarmed(s.suspectRef);
                    Native_SetEntityInvincible(s.suspectRef, true);
                    s.suspectTempInvincible = true;
                    Native_ClearEntityLastDamageEntity(s.suspectRef);
                    CalmSuspectHostility(s.suspectRef);
                    Native_SetPedFleeAttributes(s.suspectRef, 0, false);
                    Native_SetBlockingNonTempEvents(s.suspectRef, !g_cfg.unblockSuspectForGrapple);
                    Native_SetPedKeepTask(s.suspectRef, false);
                    Native_SetBlockingNonTempEvents(s.copRef, true);
                    Native_SetPedKeepTask(s.copRef, false);
                    Native_ClearPedTasksImmediately(s.suspectRef, true, true);
                    Native_TaskStandStill(s.suspectRef, 4000);
                    Native_ClearPedTasksImmediately(s.copRef, true, true);

                    if (StartNativePairedArrestAnim(s.copRef, s.suspectRef, g_cfg.nativeArrestHash)) {
                        const DWORD turnDur = s.arrestTurnIssued ? (nowMs - s.arrestTurnStartMs) : 0;
                        s.nativeArrestDispatched = true;
                        s.nativeArrestHash       = g_cfg.nativeArrestHash;
                        s.nativeArrestStartMs    = nowMs;
                        s.nativeArrestLastLogMs  = nowMs;
                        LogMsg("[ARREST-ANIM] Both-clear -> Dispatched Task 0x89 (hash=0x%08X, flags=0x04000001, susGrapple=%d, unblockSus=%d, dot=%.2f, turned=%d/%lums) cop=0x%X -> sus=0x%X dist=%.2fm",
                               g_cfg.nativeArrestHash, g_cfg.grappleAllowSuspect ? 1 : 0,
                               g_cfg.unblockSuspectForGrapple ? 1 : 0, dot,
                               s.arrestTurnIssued ? 1 : 0, static_cast<unsigned long>(turnDur),
                               s.copHandle, s.suspectHandle, d);
                        break;
                    } else {
                        Native_SetEntityInvincible(s.suspectRef, false);
                        s.suspectTempInvincible = false;
                        s.nativeArrestFailed    = true;
                        LogMsg("[ARREST-ANIM] Dispatch failed -> falling back to clean cuff beat");
                    }
                } else if (d > (g_cfg.nativeArrestStartDist + 0.6f)) {
                    s.arrestSpacingStartMs = 0;
                    s.arrestTurnIssued = false;
                    s.arrestTurnStartMs = 0;
                }
            }

            if (d <= 2.4f && (!g_cfg.useNativeArrestAnim || s.nativeArrestFailed)) {
                if (s.closeInArrestSinceMs == 0) {
                    s.closeInArrestSinceMs = nowMs;
                    if (!s.copHolstered) {
                        s.copHolstered = true;
                        HolsterCopToUnarmed(s.copRef);
                    }
                    Native_TaskTurnToFaceEntity(s.copRef, s.suspectRef, 3000);
                    Native_TaskStandStill(s.suspectRef, 12000);
                }
                if ((nowMs - s.closeInArrestSinceMs) >= 1500) {
                    Native_ClearPedTasks(s.suspectRef, true);
                    bool bbOk = ApplyCuffedPose(s.suspectRef, s.suspectHandle, true);
                    ClearSuspectWantedAndHostility(s.suspectRef);
                    Native_TaskStandStill(s.suspectRef, 5000);
                    Native_TaskTurnToFaceEntity(s.copRef, s.suspectRef, 2500);
                    s.cuffBeatStartMs = nowMs;
                    LogMsg("[ARREST] Suspect=0x%X cuffed (hands-behind-back) at dist=%.1fm elapsed=%lums bbOk=%d wantedCleared=1",
                           s.suspectHandle, d, static_cast<unsigned long>(elapsed), bbOk ? 1 : 0);
                }
            } else {
                s.closeInArrestSinceMs = 0;
                const DWORD recheckMs = (s.nativeArrestRetryCount > 0 || d <= 3.5f) ? 1000 : 2200;
                if ((nowMs - s.lastDistCheckMs) >= recheckMs) {
                    if ((s.lastDist - d) < 0.6f) {
                        s.approachFallbackIssued = true;
                        Native_TaskGoToEntity(s.copRef, s.suspectRef, 12000, 1.35f, 1.8f);
                        Native_TaskStandStill(s.suspectRef, 20000);
                        LogMsg("[ARREST] Approach re-issue for cop=0x%X -> sus=0x%X (dist=%.1fm prev=%.1fm)",
                               s.copHandle, s.suspectHandle, d, s.lastDist);
                    }
                    s.lastDist        = d;
                    s.lastDistCheckMs = nowMs;
                }
                if (elapsed >= static_cast<DWORD>(g_cfg.arrestTimeoutMs) && d < 5.5f) {
                    Native_ClearPedTasks(s.suspectRef, true);
                    bool bbOk = ApplyCuffedPose(s.suspectRef, s.suspectHandle, true);
                    ClearSuspectWantedAndHostility(s.suspectRef);
                    Native_TaskStandStill(s.suspectRef, 5000);
                    Native_TaskTurnToFaceEntity(s.copRef, s.suspectRef, 2500);
                    s.cuffBeatStartMs = nowMs;
                    LogMsg("[ARREST] Cuff timeout-close hands-behind-back for suspect=0x%X (dist=%.1fm elapsed=%lums bbOk=%d wantedCleared=1)",
                           s.suspectHandle, d, static_cast<unsigned long>(elapsed), bbOk ? 1 : 0);
                }
            }
            break;
        }

        case STATE_FIND_OR_CALL_VEHICLE: {
            PacifyArrestedSuspect(s);

            // Step A (Case 1): Check arresting cop's OWN cruiser (prebound or freshly queried)
            EntityRef ownVeh{};
            int copPrevSeat = -99;
            float maxOwnDist = fmaxf(g_cfg.searchCruiserRadius, 75.0f);
            if (s.preboundOwnVehRef.valid() &&
                IsPoliceCruiser4Door(s.preboundOwnVehRef, true) &&
                !IsVehicleInAnySession(s.preboundOwnVehRef, &s) &&
                Dist(copPos, Native_GetEntityCoords(s.preboundOwnVehRef)) <= maxOwnDist) {
                EntityRef drv = Native_GetPedInVehicleSeat(s.preboundOwnVehRef, -1);
                EntityRef fp  = Native_GetPedInVehicleSeat(s.preboundOwnVehRef, 0);
                bool drvOk = !drv.valid() || !IsEntityAlivePed(drv) || IsPedACopFast(0, drv);
                bool fpOk  = !fp.valid()  || !IsEntityAlivePed(fp)  || IsPedACopFast(0, fp);
                if (drvOk && fpOk) {
                    ownVeh = s.preboundOwnVehRef;
                }
            }
            if (!ownVeh.valid()) {
                ownVeh = GetCopOwnCruiser(s.copRef, s.copHandle, copPos, nowMs, &s, &copPrevSeat);
            }

            if (ownVeh.valid()) {
                if (!s.ownCarPartnerRef.valid() || !IsEntityAlivePed(s.ownCarPartnerRef)) {
                    int partnerHint = -99;
                    EntityRef pRef = FindPartnerForOwnCruiser(ownVeh, ResolveVehicleHandle(ownVeh),
                                                              s.copRef, s.copHandle, pedCount, nowMs,
                                                              &s, partnerHint);
                    if (pRef.valid()) {
                        s.ownCarPartnerRef    = pRef;
                        s.ownCarPartnerHandle = ResolveEntityHandle(pRef);
                        if (partnerHint == -1 || Native_GetPedInVehicleSeat(ownVeh, -1) == pRef) {
                            s.ownCarPartnerSeat = -1;
                            s.ownCarCopSeat     = 0;
                        } else {
                            s.ownCarCopSeat     = -1;
                            s.ownCarPartnerSeat = 0;
                        }
                    } else {
                        s.ownCarPartnerRef    = EntityRef{0, 0};
                        s.ownCarPartnerHandle = 0;
                        s.ownCarCopSeat       = -1;
                    }
                } else {
                    if (Native_GetPedInVehicleSeat(ownVeh, -1) == s.ownCarPartnerRef) {
                        s.ownCarPartnerSeat = -1;
                        s.ownCarCopSeat     = 0;
                    }
                }

                s.vehRef        = ownVeh;
                s.mode          = MODE_OWN_CAR;
                PublishCoordinationState();

                if (s.ownCarPartnerRef.valid() && IsEntityAlivePed(s.ownCarPartnerRef)) {
                    Native_SetBlockingNonTempEvents(s.ownCarPartnerRef, true);
                    Native_SetPedKeepTask(s.ownCarPartnerRef, true);
                    if (Native_GetPedInVehicleSeat(ownVeh, -1) == s.ownCarPartnerRef) {
                        HoldCruiserWaiting(ownVeh, s.ownCarPartnerRef, nowMs, s.lastHaltReassertMs);
                    }
                }

                Native_SetVehicleDoorsLocked(ownVeh, 1);
                Native_SetVehicleSiren(ownVeh, false);
                TransitionState(s, STATE_ESCORT_TO_CAR, nowMs);
                LogMsg("[VEHICLE] Using arresting cop's OWN cruiser (MODE_OWN_CAR) dist=%.1fm partner=0x%X (copSeat=%d partnerSeat=%d)",
                       Dist(copPos, Native_GetEntityCoords(ownVeh)),
                       s.ownCarPartnerHandle, s.ownCarCopSeat, s.ownCarPartnerSeat);
                break;
            }

            // No usable own car: release any prebound partner cleanly before fallback
            if (s.preboundOwnVehRef.valid() && CallBoolE(N_DOES_ENTITY_EXIST, s.preboundOwnVehRef)) {
                Native_StopBringingVehicleToHalt(s.preboundOwnVehRef);
            }
            if (s.ownCarPartnerRef.valid() && IsEntityAlivePed(s.ownCarPartnerRef)) {
                Native_SetPedKeepTask(s.ownCarPartnerRef, false);
                Native_SetBlockingNonTempEvents(s.ownCarPartnerRef, false);
                Native_ClearPedTasks(s.ownCarPartnerRef, false);
            }
            s.preboundOwnVehRef   = EntityRef{0, 0};
            s.ownCarPartnerRef    = EntityRef{0, 0};
            s.ownCarPartnerHandle = 0;
            PublishCoordinationState();

            // Step B (Case 2): Pick strictly nearest usable cruiser within searchCruiserRadius (empty OR manned)
            bool isManned = false;
            EntityRef drv{};
            EntityRef cruiser = FindNearbyUsablePoliceCruiser(copPos, g_cfg.searchCruiserRadius,
                                                              isManned, drv, &s);
            if (cruiser.valid()) {
                if (!isManned) {
                    s.vehRef        = cruiser;
                    s.mode          = MODE_OTHER_EMPTY_CAR;
                    Native_SetVehicleDoorsLocked(cruiser, 1);
                    Native_SetVehicleSiren(cruiser, false);
                    Native_BringVehicleToHalt(cruiser, 1.5f, 30);
                    TransitionState(s, STATE_ESCORT_TO_CAR, nowMs);
                    LogMsg("[VEHICLE] Foot cop using nearest EMPTY police cruiser (MODE_OTHER_EMPTY_CAR) dist=%.1fm",
                           Dist(copPos, Native_GetEntityCoords(cruiser)));
                    break;
                } else if (IsEntityAlivePed(drv) && IsPedACopFast(0, drv) && !IsEntityInAnySession(drv, 0, &s)) {
                    ClaimMannedPatrolCruiser(s, cruiser, drv, MODE_OTHER_MANNED_CAR, false, nowMs);
                    LogMsg("[VEHICLE] Foot cop halting nearest MANNED police cruiser (MODE_OTHER_MANNED_CAR drv=0x%X partner=0x%X) dist=%.1fm",
                           s.backupDriverHandle, s.backupPartnerHandle,
                           Dist(copPos, Native_GetEntityCoords(cruiser)));
                    break;
                }
            }

            // Step C (Case 3): No usable cruiser nearby -> request dispatched patrol cruiser
            if (g_cfg.callBackupVehicle) {
                if (!RequestDispatchedPoliceCruiser(s, copPos, playerRef, nowMs)) {
                    ReleaseSessionCleanly(s, "backup_dispatch_failed", false);
                }
            } else {
                ReleaseSessionCleanly(s, "no_cruiser_nearby", false);
            }
            break;
        }

        case STATE_WAIT_DISPATCH_SPAWN: {
            if (s.lastAnchorStealthMs == 0 || (nowMs - s.lastAnchorStealthMs) >= 1500) {
                s.lastAnchorStealthMs = nowMs;
                MakeVirtualAnchorStealth(s.dispatchAnchorRef);
                ApplyCuffedPose(s.suspectRef, s.suspectHandle, true);
            }

            if (!s.dispatchRetried && elapsed >= 6000 && s.dispatchAnchorRef.valid()) {
                s.dispatchRetried = true;
                int incId2 = Native_CreateLawDispatchResponseForCoords(s.dispatchAnchorRef, s.pulloverPos);
                if (incId2 >= 0) s.dispatchIncidentId = incId2;
                LogMsg("[DISPATCH] Re-requested dispatch response incId=%d", s.dispatchIncidentId);
            }

            int drivingCops = 0;
            bool shouldPoll = (s.lastDispatchPollMs == 0 || (nowMs - s.lastDispatchPollMs) >= 300);
            if (shouldPoll) {
                s.lastDispatchPollMs = nowMs;
                EntityRef drv{};
                bool exactMatch = false;
                EntityRef cruiser = FindDispatchedCruiserByIncident(
                    copPos, s.dispatchIncidentId, pedCount, &s,
                    elapsed >= 8000, 180.0f, drv, exactMatch, drivingCops);
                if (cruiser.valid() && IsEntityAlivePed(drv) && !IsEntityInAnySession(drv, 0, &s)) {
                    int claimedIncId = s.dispatchIncidentId;
                    CleanupDispatchAnchor(s);
                    float dVeh = Dist(copPos, Native_GetEntityCoords(cruiser));
                    ClaimMannedPatrolCruiser(s, cruiser, drv, MODE_BACKUP_CAR, true, nowMs);
                    LogMsg("[DISPATCH] Claimed %s patrol cruiser (incId=%d exact=%d dist=%.1fm drv=0x%X partner=0x%X -> pullover=(%.1f,%.1f,%.1f))",
                           exactMatch ? "incident-matched" : "nearby-fallback",
                           claimedIncId, exactMatch ? 1 : 0, dVeh,
                           s.backupDriverHandle, s.backupPartnerHandle,
                           s.pulloverPos.x, s.pulloverPos.y, s.pulloverPos.z);
                    break;
                }
            }

            if (s.lastDiagLogMs == 0 || (nowMs - s.lastDiagLogMs) >= 3000) {
                s.lastDiagLogMs = nowMs;
                if (!shouldPoll) {
                    for (int pi = 0; pi < pedCount; ++pi) {
                        if (g_peds[pi].isCop && g_peds[pi].inVehicle) ++drivingCops;
                    }
                }
                LogMsg("[DISPATCH-WAIT] Waiting for game police cruiser elapsed=%lums incId=%d drivingCops=%d",
                       static_cast<unsigned long>(elapsed), s.dispatchIncidentId, drivingCops);
            }

            if (elapsed >= 25000) {
                LogMsg("[DISPATCH] Timeout waiting for dispatched police cruiser (incId=%d)", s.dispatchIncidentId);
                ReleaseSessionCleanly(s, "dispatch_spawn_timeout", false);
            }
            break;
        }

        case STATE_WAIT_BACKUP_ARRIVE: {
            if (!IsEntityAliveVehicle(s.vehRef) || !IsEntityAlivePed(s.backupDriverRef)) {
                ReleaseSessionCleanly(s, "backup_lost", false);
                break;
            }
            Vec3  vPos  = Native_GetEntityCoords(s.vehRef);
            float dPull = Dist(vPos, s.pulloverPos);
            float dCop  = Dist(vPos, copPos);
            float spd   = CallFloatE(N_GET_ENTITY_SPEED, s.vehRef);
            bool  inVeh = CallBoolEE(N_IS_PED_SITTING_IN_VEHICLE, s.backupDriverRef, s.vehRef);

            if (s.lastDiagLogMs == 0 || (nowMs - s.lastDiagLogMs) >= 3000) {
                s.lastDiagLogMs = nowMs;
                LogMsg("[BACKUP-TICK] dPull=%.1fm dCop=%.1fm spd=%.1f inVeh=%d vPos=(%.1f,%.1f,%.1f)",
                       dPull, dCop, spd, inVeh ? 1 : 0, vPos.x, vPos.y, vPos.z);
            }

            if ((dPull <= 14.0f || dCop <= 15.0f) && spd < 2.2f) {
                if (s.backupSlowSinceMs == 0) s.backupSlowSinceMs = nowMs;
            } else {
                s.backupSlowSinceMs = 0;
            }

            bool arrived = (s.backupSlowSinceMs != 0 && (nowMs - s.backupSlowSinceMs) >= 1200) ||
                           ((dPull <= 12.0f || dCop <= 13.0f) && spd < 3.5f && elapsed >= 4000) ||
                           (elapsed >= 24000 && dCop <= 26.0f);

            if (arrived) {
                Native_SetVehicleSiren(s.vehRef, false);
                Native_SetVehicleDoorsLocked(s.vehRef, 1);
                Native_ClearPedTasks(s.backupDriverRef, false);
                Native_BringVehicleToHalt(s.vehRef, 2.5f, 25);
                Native_TaskVehicleTempAction(s.backupDriverRef, s.vehRef, 27, 25000);
                s.lastHaltReassertMs = nowMs;
                s.lastDiagLogMs = 0;
                TransitionState(s, STATE_ESCORT_TO_CAR, nowMs);
                LogMsg("[BACKUP] Cruiser arrived (dCop=%.1fm dPull=%.1fm spd=%.1f)", dCop, dPull, spd);
                break;
            }

            if (!inVeh) {
                Native_SetPedIntoVehicle(s.backupDriverRef, s.vehRef, -1);
                Native_TaskVehicleDriveToCoordLongrange(s.backupDriverRef, s.vehRef, s.pulloverPos,
                                                        g_cfg.backupDriveSpeed, 6.0f, DRIVING_STYLE_EMERGENCY);
            } else if (!s.driveRetried && elapsed >= 6000 && spd < 0.8f && dPull > 16.0f) {
                s.driveRetried = true;
                s.backupLastRerouteMs = nowMs;
                Native_TaskVehicleDriveToCoordLongrange(s.backupDriverRef, s.vehRef, copPos,
                                                        g_cfg.backupDriveSpeed, 8.0f, DRIVING_STYLE_EMERGENCY);
                LogMsg("[BACKUP] Retry 1 (LONGRANGE -> copPos) dPull=%.1fm dCop=%.1fm spd=%.1f",
                       dPull, dCop, spd);
            } else if (!s.longrangeRetried && elapsed >= 15000 && spd < 0.8f && dCop > 18.0f) {
                s.longrangeRetried = true;
                s.backupLastRerouteMs = nowMs;
                Native_TaskVehicleDriveToCoord(s.backupDriverRef, s.vehRef, copPos,
                                               g_cfg.backupDriveSpeed, DRIVING_STYLE_EMERGENCY, 8.0f);
                LogMsg("[BACKUP] Retry 2 (DRIVE_TO_COORD -> copPos) dPull=%.1fm dCop=%.1fm spd=%.1f",
                       dPull, dCop, spd);
            } else {
                float curDist = fminf(dPull, dCop);
                if (s.backupLastImproveMs == 0) {
                    s.backupStartDist     = curDist;
                    s.backupBestDist      = curDist;
                    s.backupLastImproveMs = nowMs;
                    s.backupLastRerouteMs = nowMs;
                } else if (curDist + 2.0f < s.backupBestDist) {
                    s.backupBestDist      = curDist;
                    s.backupLastImproveMs = nowMs;
                }
                if (curDist > 20.0f &&
                    (nowMs - s.backupLastRerouteMs) >= 10000u &&
                    (curDist > s.backupBestDist + 15.0f || (nowMs - s.backupLastImproveMs) >= 12000u)) {
                    s.backupLastRerouteMs = nowMs;
                    Vec3 targetPos = (curDist <= 90.0f) ? copPos : s.pulloverPos;
                    if (curDist <= 140.0f) {
                        Native_TaskVehicleDriveToCoord(s.backupDriverRef, s.vehRef, targetPos,
                                                       g_cfg.backupDriveSpeed, DRIVING_STYLE_EMERGENCY, 7.0f);
                    } else {
                        Native_TaskVehicleDriveToCoordLongrange(s.backupDriverRef, s.vehRef, targetPos,
                                                                g_cfg.backupDriveSpeed, 7.0f, DRIVING_STYLE_EMERGENCY);
                    }
                    LogMsg("[BACKUP] Reroute (%s) cur=%.1fm best=%.1fm spd=%.1f noProg=%lums",
                           (curDist <= 140.0f) ? "DRIVE_TO_COORD" : "LONGRANGE",
                           curDist, s.backupBestDist, spd,
                           static_cast<unsigned long>(nowMs - s.backupLastImproveMs));
                }
            }

            {
                float curDist = fminf(dPull, dCop);
                if (s.backupLastImproveMs == 0) {
                    s.backupStartDist     = curDist;
                    s.backupBestDist      = curDist;
                    s.backupLastImproveMs = nowMs;
                } else if (curDist + 2.0f < s.backupBestDist) {
                    s.backupBestDist      = curDist;
                    s.backupLastImproveMs = nowMs;
                }
                DWORD backupTimeoutMs = 28000u + static_cast<DWORD>(fmaxf(0.0f, s.backupStartDist) * 240.0f);
                if (backupTimeoutMs < 35000u) backupTimeoutMs = 35000u;
                if (backupTimeoutMs > 85000u) backupTimeoutMs = 85000u;
                const DWORD backupNoProgMs = (s.backupLastImproveMs != 0) ? (nowMs - s.backupLastImproveMs) : 0u;
                if (elapsed >= backupTimeoutMs || (elapsed >= 30000u && backupNoProgMs >= 28000u && curDist > 26.0f)) {
                    LogMsg("[BACKUP] Timeout details: dPull=%.1fm dCop=%.1fm startDist=%.1fm best=%.1fm spd=%.1f inVeh=%d elapsed=%lums limit=%lums noProg=%lums vPos=(%.1f,%.1f,%.1f)",
                           dPull, dCop, s.backupStartDist, s.backupBestDist, spd, inVeh ? 1 : 0,
                           static_cast<unsigned long>(elapsed), static_cast<unsigned long>(backupTimeoutMs),
                           static_cast<unsigned long>(backupNoProgMs), vPos.x, vPos.y, vPos.z);
                    ReleaseSessionCleanly(s, (elapsed >= backupTimeoutMs) ? "backup_arrive_timeout" : "backup_stalled_timeout", false);
                }
            }
            break;
        }

        case STATE_ESCORT_TO_CAR: {
            if (!IsEntityAliveVehicle(s.vehRef)) {
                ReleaseSessionCleanly(s, "escort_vehicle_lost", false);
                break;
            }

            if (s.mode == MODE_OTHER_MANNED_CAR || s.mode == MODE_BACKUP_CAR) {
                HoldCruiserWaiting(s.vehRef, s.backupDriverRef, nowMs, s.lastHaltReassertMs);
            } else if (s.mode == MODE_OWN_CAR && s.ownCarPartnerRef.valid() &&
                       IsEntityAlivePed(s.ownCarPartnerRef)) {
                if (Native_GetPedInVehicleSeat(s.vehRef, -1) == s.ownCarPartnerRef) {
                    HoldCruiserWaiting(s.vehRef, s.ownCarPartnerRef, nowMs, s.lastHaltReassertMs);
                } else if (!CallBoolEE(N_IS_PED_SITTING_IN_VEHICLE, s.ownCarPartnerRef, s.vehRef) &&
                           !s.partnerBoardIssued) {
                    s.partnerBoardIssued = true;
                    Native_SetVehicleDoorsLocked(s.vehRef, 1);
                    Native_TaskEnterVehicle(s.ownCarPartnerRef, s.vehRef, 25000,
                                            s.ownCarPartnerSeat, 1.35f, 1);
                    LogMsg("[ESCORT] Recalling on-foot partner=0x%X back to own cruiser seat=%d",
                           s.ownCarPartnerHandle, s.ownCarPartnerSeat);
                }
            }

            Vec3 vPos = Native_GetEntityCoords(s.vehRef);
            float dCop = Dist(copPos, vPos);
            float dSus = Dist(suspectPos, vPos);
            float dCopSus = Dist(copPos, suspectPos);

            if (s.mode == MODE_OTHER_EMPTY_CAR) {
                EntityRef curDrv = Native_GetPedInVehicleSeat(s.vehRef, -1);
                float vehSpd = CallFloatE(N_GET_ENTITY_SPEED, s.vehRef);
                bool hijacked = (curDrv.valid() && curDrv != s.copRef) || (vehSpd > 2.5f);
                if (hijacked) {
                    if (curDrv.valid() && curDrv != s.copRef &&
                        IsEntityAlivePed(curDrv) && IsPedACopFast(0, curDrv) &&
                        !IsEntityInAnySession(curDrv, 0, &s) && dSus <= 25.0f) {
                        ClaimMannedPatrolCruiser(s, s.vehRef, curDrv, MODE_OTHER_MANNED_CAR, false, nowMs);
                        LogMsg("[ESCORT] Empty cruiser occupied by cop=0x%X at dSus=%.1fm -> converted to MODE_OTHER_MANNED_CAR & halted",
                               s.backupDriverHandle, dSus);
                        break;
                    }
                    LogMsg("[ESCORT] Target empty cruiser taken/moving (dSus=%.1fm spd=%.1f) -> re-finding cruiser / calling backup",
                           dSus, vehSpd);
                    Native_StopBringingVehicleToHalt(s.vehRef);
                    s.vehRef              = EntityRef{0, 0};
                    s.mode                = MODE_UNSET;
                    s.escortTaskIssued    = false;
                    s.escortLastImproveMs = 0;
                    PublishCoordinationState();
                    TransitionState(s, STATE_FIND_OR_CALL_VEHICLE, nowMs);
                    break;
                }
            }

            if (!s.escortTaskIssued || (nowMs - s.lastEscortReassertMs) >= 2500) {
                bool firstEscort = !s.escortTaskIssued;
                bool susStalled = false;
                if (!firstEscort && s.lastSusProgressMs != 0 &&
                    Dist(suspectPos, s.lastSusEscortPos) < 0.45f && dSus > 5.0f) {
                    susStalled = true;
                }
                s.escortTaskIssued     = true;
                s.lastEscortReassertMs = nowMs;
                s.lastSusEscortPos     = suspectPos;
                s.lastSusProgressMs    = nowMs;

                if (firstEscort) {
                    s.escortStartDist     = dSus;
                    s.escortBestDist      = dSus;
                    s.escortLastImproveMs = nowMs;
                    Native_ClearPedTasks(s.suspectRef, true);
                    Native_ClearPedTasks(s.copRef, true);
                } else if (susStalled) {
                    Native_ClearPedTasks(s.suspectRef, true);
                }
                ApplyCuffedPose(s.suspectRef, s.suspectHandle, true);

                // Reversed escort formation: suspect walks IN FRONT, arresting cop trails BEHIND
                Native_TaskGoToEntity(s.suspectRef, s.vehRef, 20000, 2.4f, 1.0f);
                float copWalkSpd = (dCopSus > 3.2f) ? 1.45f : 1.05f;
                Native_TaskGoToEntity(s.copRef, s.suspectRef, 20000, 1.35f, copWalkSpd);
                LogMsg("[ESCORT] sus=0x%X leading -> cruiser, cop=0x%X trailing behind (dSus=%.1fm dCop=%.1fm dGap=%.1fm)",
                       s.suspectHandle, s.copHandle, dSus, dCop, dCopSus);
            }

            if (s.escortLastImproveMs == 0) {
                s.escortStartDist     = dSus;
                s.escortBestDist      = dSus;
                s.escortLastImproveMs = nowMs;
            } else if (dSus + 1.0f < s.escortBestDist) {
                s.escortBestDist      = dSus;
                s.escortLastImproveMs = nowMs;
            }

            if ((dSus <= 5.2f && dCop <= 8.5f) || dSus <= 4.2f || (elapsed >= 18000 && dSus <= 14.0f)) {
                LogMsg("[ESCORT] Reached cruiser (dSus=%.1fm dCop=%.1fm elapsed=%lums)",
                       dSus, dCop, static_cast<unsigned long>(elapsed));
                TransitionState(s, STATE_LOAD_SUSPECT, nowMs);
                break;
            }
            DWORD escortTimeoutMs = 15000u + static_cast<DWORD>(fmaxf(0.0f, s.escortStartDist) * 900.0f);
            if (escortTimeoutMs < 28000u) escortTimeoutMs = 28000u;
            if (escortTimeoutMs > 90000u) escortTimeoutMs = 90000u;
            const DWORD noProgressMs = (s.escortLastImproveMs != 0) ? (nowMs - s.escortLastImproveMs) : 0u;
            if (elapsed >= escortTimeoutMs || (elapsed >= 22000u && noProgressMs >= 22000u)) {
                LogMsg("[ESCORT] Timeout details: dSus=%.1fm dCop=%.1fm startDist=%.1fm elapsed=%lums limit=%lums noProg=%lums",
                       dSus, dCop, s.escortStartDist, static_cast<unsigned long>(elapsed),
                       static_cast<unsigned long>(escortTimeoutMs), static_cast<unsigned long>(noProgressMs));
                ReleaseSessionCleanly(s, (elapsed >= escortTimeoutMs) ? "escort_timeout" : "escort_stalled_timeout", false);
            }
            break;
        }

        case STATE_LOAD_SUSPECT: {
            if (!IsEntityAliveVehicle(s.vehRef)) {
                ReleaseSessionCleanly(s, "load_vehicle_lost", false);
                break;
            }

            if (s.mode == MODE_OTHER_MANNED_CAR || s.mode == MODE_BACKUP_CAR) {
                HoldCruiserWaiting(s.vehRef, s.backupDriverRef, nowMs, s.lastHaltReassertMs);
            } else if (s.mode == MODE_OWN_CAR && s.ownCarPartnerRef.valid() &&
                       IsEntityAlivePed(s.ownCarPartnerRef) &&
                       Native_GetPedInVehicleSeat(s.vehRef, -1) == s.ownCarPartnerRef) {
                HoldCruiserWaiting(s.vehRef, s.ownCarPartnerRef, nowMs, s.lastHaltReassertMs);
            }

            if (CallBoolEE(N_IS_PED_SITTING_IN_VEHICLE, s.suspectRef, s.vehRef)) {
                int seatedRear = EnsureSuspectInRearSeat(s, "LOAD");
                if (seatedRear < 0) {
                    // Both rear seats were filled by other suspects — release this cruiser & call another!
                    Native_StopBringingVehicleToHalt(s.vehRef);
                    if (s.backupDriverRef.valid() && IsEntityAlivePed(s.backupDriverRef)) {
                        Native_SetPedKeepTask(s.backupDriverRef, false);
                        Native_SetBlockingNonTempEvents(s.backupDriverRef, false);
                    }
                    s.vehRef              = EntityRef{0, 0};
                    s.preboundOwnVehRef   = EntityRef{0, 0};
                    s.backupDriverRef     = EntityRef{0, 0};
                    s.backupDriverHandle  = 0;
                    s.backupPartnerRef    = EntityRef{0, 0};
                    s.backupPartnerHandle = 0;
                    s.loadTaskIssued      = false;
                    s.escortTaskIssued    = false;
                    s.mode                = MODE_UNSET;
                    TransitionState(s, STATE_FIND_OR_CALL_VEHICLE, nowMs);
                    break;
                }
                ApplyCuffedPose(s.suspectRef, s.suspectHandle, true);
                Native_SetBlockingNonTempEvents(s.suspectRef, true);
                LogMsg("[LOAD] Suspect=0x%X seated in cruiser rearSeat=%d (mode=%d suspectsNow=%d)",
                       s.suspectHandle, seatedRear, static_cast<int>(s.mode),
                       CountSuspectsInVehicle(s.vehRef));
                if (s.mode == MODE_OWN_CAR || s.mode == MODE_OTHER_EMPTY_CAR) {
                    TransitionState(s, STATE_COP_BOARD_OWN_CAR, nowMs);
                } else {
                    TransitionState(s, STATE_DEPARTING, nowMs);
                }
                break;
            }

            if (!s.loadTaskIssued) {
                float spd = CallFloatE(N_GET_ENTITY_SPEED, s.vehRef);
                if (spd > 1.2f && elapsed < 4000) {
                    // Wait for moving cruiser to come to a halt before opening rear door
                    break;
                }
                if (!IsCruiserReadyForSuspect(s.vehRef)) {
                    LogMsg("[LOAD] Cruiser now full (suspects=%d freeRear=%d) -> finding/calling another cruiser",
                           CountSuspectsInVehicle(s.vehRef), FindFreeRearSeat(s.vehRef));
                    Native_StopBringingVehicleToHalt(s.vehRef);
                    if (s.backupDriverRef.valid() && IsEntityAlivePed(s.backupDriverRef)) {
                        Native_SetPedKeepTask(s.backupDriverRef, false);
                        Native_SetBlockingNonTempEvents(s.backupDriverRef, false);
                    }
                    s.vehRef              = EntityRef{0, 0};
                    s.preboundOwnVehRef   = EntityRef{0, 0};
                    s.backupDriverRef     = EntityRef{0, 0};
                    s.backupDriverHandle  = 0;
                    s.backupPartnerRef    = EntityRef{0, 0};
                    s.backupPartnerHandle = 0;
                    s.loadTaskIssued      = false;
                    s.escortTaskIssued    = false;
                    s.mode                = MODE_UNSET;
                    TransitionState(s, STATE_FIND_OR_CALL_VEHICLE, nowMs);
                    break;
                }
                s.loadTaskIssued = true;
                s.loadIssuedMs   = nowMs;
                s.rearSeat = FindFreeRearSeat(s.vehRef);
                Native_SetVehicleDoorsLocked(s.vehRef, 1);
                Native_ClearPedTasks(s.suspectRef, true);
                Native_TaskTurnToFaceEntity(s.copRef, s.suspectRef, 8000);
                Native_TaskEnterVehicle(s.suspectRef, s.vehRef, 15000, s.rearSeat, 1.0f, 1);
                LogMsg("[LOAD] Suspect=0x%X entering rearSeat=%d (mode=%d spd=%.1f)",
                       s.suspectHandle, s.rearSeat, static_cast<int>(s.mode), spd);
            } else if ((s.loadIssuedMs != 0 && (nowMs - s.loadIssuedMs) >= 7500) || elapsed >= 8500) {
                Vec3 vPos = Native_GetEntityCoords(s.vehRef);
                if (!IsCruiserReadyForSuspect(s.vehRef)) {
                    LogMsg("[LOAD] Cruiser became full during load (suspects=%d) -> finding/calling another cruiser",
                           CountSuspectsInVehicle(s.vehRef));
                    Native_StopBringingVehicleToHalt(s.vehRef);
                    if (s.backupDriverRef.valid() && IsEntityAlivePed(s.backupDriverRef)) {
                        Native_SetPedKeepTask(s.backupDriverRef, false);
                        Native_SetBlockingNonTempEvents(s.backupDriverRef, false);
                    }
                    if (s.backupPartnerRef.valid() && IsEntityAlivePed(s.backupPartnerRef)) {
                        Native_SetPedKeepTask(s.backupPartnerRef, false);
                        Native_SetBlockingNonTempEvents(s.backupPartnerRef, false);
                    }
                    s.vehRef              = EntityRef{0, 0};
                    s.preboundOwnVehRef   = EntityRef{0, 0};
                    s.backupDriverRef     = EntityRef{0, 0};
                    s.backupDriverHandle  = 0;
                    s.backupPartnerRef    = EntityRef{0, 0};
                    s.backupPartnerHandle = 0;
                    s.loadTaskIssued      = false;
                    s.escortTaskIssued    = false;
                    s.mode                = MODE_UNSET;
                    PublishCoordinationState();
                    TransitionState(s, STATE_FIND_OR_CALL_VEHICLE, nowMs);
                } else if (Dist(suspectPos, vPos) <= 10.0f) {
                    int freeRear = FindFreeRearSeat(s.vehRef);
                    if (freeRear >= 0) {
                        s.rearSeat = freeRear;
                        Native_SetPedIntoVehicle(s.suspectRef, s.vehRef, s.rearSeat);
                        LogMsg("[LOAD] Suspect=0x%X seated via fallback into rearSeat=%d",
                               s.suspectHandle, s.rearSeat);
                    }
                } else {
                    ReleaseSessionCleanly(s, "load_suspect_too_far", false);
                }
            }
            break;
        }

        case STATE_COP_BOARD_OWN_CAR: {
            if (!IsEntityAliveVehicle(s.vehRef)) {
                ReleaseSessionCleanly(s, "board_vehicle_lost", false);
                break;
            }
            EnsureSuspectInRearSeat(s, "BOARD");

            bool copInVeh = CallBoolEE(N_IS_PED_SITTING_IN_VEHICLE, s.copRef, s.vehRef);
            bool partnerAlive = s.ownCarPartnerRef.valid() && IsEntityAlivePed(s.ownCarPartnerRef);
            bool partnerSitting = partnerAlive && CallBoolEE(N_IS_PED_SITTING_IN_VEHICLE, s.ownCarPartnerRef, s.vehRef);
            bool hasPartner = partnerAlive &&
                              (partnerSitting ||
                               Dist(Native_GetEntityCoords(s.ownCarPartnerRef), Native_GetEntityCoords(s.vehRef)) <= 60.0f);
            if (!hasPartner && s.ownCarCopSeat != -1) {
                if (!copInVeh && CallBoolEI(N_IS_VEHICLE_SEAT_FREE, s.vehRef, -1)) {
                    s.ownCarCopSeat = -1;
                }
            }
            bool partnerInVeh = !hasPartner || partnerSitting;

            // Hold cruiser if either cop is sitting in driver seat while waiting for the other
            EntityRef seatedDrv = Native_GetPedInVehicleSeat(s.vehRef, -1);
            if (seatedDrv.valid() && (seatedDrv == s.copRef || (hasPartner && seatedDrv == s.ownCarPartnerRef)) &&
                !(copInVeh && partnerInVeh)) {
                HoldCruiserWaiting(s.vehRef, seatedDrv, nowMs, s.lastHaltReassertMs);
            }

            if (copInVeh && partnerInVeh) {
                LogMsg("[BOARD] Own cruiser crew seated (cop=0x%X partner=0x%X) -> departing",
                       s.copHandle, hasPartner ? s.ownCarPartnerHandle : 0u);
                TransitionState(s, STATE_DEPARTING, nowMs);
                break;
            }

            if (!s.boardTaskIssued && !copInVeh) {
                s.boardTaskIssued = true;
                int targetSeat = s.ownCarCopSeat;
                if (!CallBoolEI(N_IS_VEHICLE_SEAT_FREE, s.vehRef, targetSeat)) {
                    targetSeat = CallBoolEI(N_IS_VEHICLE_SEAT_FREE, s.vehRef, -1) ? -1 : 0;
                    s.ownCarCopSeat = targetSeat;
                }
                Native_SetVehicleDoorsLocked(s.vehRef, 1);
                Native_TaskEnterVehicle(s.copRef, s.vehRef, 15000, targetSeat, 1.25f, 1);
                LogMsg("[BOARD] Arresting cop=0x%X entering own cruiser seat=%d",
                       s.copHandle, targetSeat);
            }

            if (hasPartner && !partnerInVeh && !s.partnerBoardIssued) {
                s.partnerBoardIssued = true;
                int pSeat = s.ownCarPartnerSeat;
                if (!CallBoolEI(N_IS_VEHICLE_SEAT_FREE, s.vehRef, pSeat) && pSeat != s.ownCarCopSeat) {
                    pSeat = CallBoolEI(N_IS_VEHICLE_SEAT_FREE, s.vehRef, 0) ? 0 : -1;
                    s.ownCarPartnerSeat = pSeat;
                }
                Native_SetVehicleDoorsLocked(s.vehRef, 1);
                Native_TaskEnterVehicle(s.ownCarPartnerRef, s.vehRef, 15000, pSeat, 1.35f, 1);
                LogMsg("[BOARD] Partner cop=0x%X entering own cruiser seat=%d",
                       s.ownCarPartnerHandle, pSeat);
            }

            if (elapsed >= 12000 && !s.boardFallbackTried) {
                s.boardFallbackTried = true;
                if (!copInVeh) {
                    int seat = -99;
                    if (CallBoolEI(N_IS_VEHICLE_SEAT_FREE, s.vehRef, s.ownCarCopSeat)) seat = s.ownCarCopSeat;
                    else if (CallBoolEI(N_IS_VEHICLE_SEAT_FREE, s.vehRef, -1)) seat = -1;
                    else if (CallBoolEI(N_IS_VEHICLE_SEAT_FREE, s.vehRef, 0))  seat = 0;
                    if (seat != -99) {
                        Native_SetPedIntoVehicle(s.copRef, s.vehRef, seat);
                        LogMsg("[BOARD] Arresting cop=0x%X seated via fallback seat=%d", s.copHandle, seat);
                    } else {
                        LogMsg("[BOARD] Arresting cop=0x%X fallback skipped: no free front seat", s.copHandle);
                    }
                }
                if (hasPartner && !partnerInVeh) {
                    int pSeat = -99;
                    if (CallBoolEI(N_IS_VEHICLE_SEAT_FREE, s.vehRef, s.ownCarPartnerSeat)) pSeat = s.ownCarPartnerSeat;
                    else if (CallBoolEI(N_IS_VEHICLE_SEAT_FREE, s.vehRef, 0))  pSeat = 0;
                    else if (CallBoolEI(N_IS_VEHICLE_SEAT_FREE, s.vehRef, -1)) pSeat = -1;
                    if (pSeat != -99) {
                        Native_SetPedIntoVehicle(s.ownCarPartnerRef, s.vehRef, pSeat);
                        LogMsg("[BOARD] Partner cop=0x%X seated via fallback seat=%d", s.ownCarPartnerHandle, pSeat);
                    } else {
                        LogMsg("[BOARD] Partner cop=0x%X fallback skipped: no free front seat", s.ownCarPartnerHandle);
                    }
                }
            } else if (elapsed >= 16000) {
                EntityRef drvNow = Native_GetPedInVehicleSeat(s.vehRef, -1);
                if (drvNow.valid() && IsEntityAlivePed(drvNow) && IsPedACopFast(0, drvNow)) {
                    if (!copInVeh && !s.copReleasedToFoot && IsEntityAlivePed(s.copRef)) {
                        ReleaseCopToFootPatrol(s.copRef);
                        s.copReleasedToFoot = true;
                    }
                    LogMsg("[BOARD] Seat occupied/blocked after 16s; cop driver seated -> departing");
                    TransitionState(s, STATE_DEPARTING, nowMs);
                } else if (elapsed >= 20000) {
                    ReleaseSessionCleanly(s, "board_timeout", false);
                }
            }
            break;
        }

        case STATE_DEPARTING: {
            if (!IsEntityAliveVehicle(s.vehRef)) {
                ReleaseSessionCleanly(s, "depart_vehicle_lost", true);
                break;
            }
            if (!s.departTaskIssued) {
                s.departTaskIssued = true;
                EntityRef driver{};
                if (s.mode == MODE_OWN_CAR || s.mode == MODE_OTHER_EMPTY_CAR) {
                    driver = Native_GetPedInVehicleSeat(s.vehRef, -1);
                    if (!IsEntityAlivePed(driver) && IsEntityAlivePed(s.copRef)) {
                        Native_SetPedIntoVehicle(s.copRef, s.vehRef, -1);
                        driver = s.copRef;
                    }
                } else {
                    driver = s.backupDriverRef;
                    if (IsEntityAlivePed(driver) &&
                        !(Native_GetPedInVehicleSeat(s.vehRef, -1) == driver)) {
                        Native_SetPedIntoVehicle(driver, s.vehRef, -1);
                    }
                }
                if (!IsEntityAlivePed(driver)) {
                    ReleaseSessionCleanly(s, "depart_driver_lost", false);
                    break;
                }

                // Release any halt lock BEFORE instructing driver to wander away
                Native_StopBringingVehicleToHalt(s.vehRef);
                Native_SetVehicleSiren(s.vehRef, false);
                Native_SetVehicleDoorsLocked(s.vehRef, 2); // Keep suspect secured inside
                Native_ClearPedTasks(driver, false);
                Native_TaskVehicleDriveWander(driver, s.vehRef, g_cfg.departDriveSpeed, DRIVING_STYLE_NORMAL);

                if ((s.mode == MODE_BACKUP_CAR || s.mode == MODE_OTHER_MANNED_CAR) &&
                    !s.copReleasedToFoot && IsEntityAlivePed(s.copRef)) {
                    ReleaseCopToFootPatrol(s.copRef);
                    s.copReleasedToFoot = true;
                }
                PublishCoordinationState();
                LogMsg("[DEPART] Cruiser driving off with arrested NPC=0x%X (mode=%d copReleasedToFoot=%d)",
                       s.suspectHandle, static_cast<int>(s.mode), s.copReleasedToFoot ? 1 : 0);
            } else {
                Vec3 vPos = Native_GetEntityCoords(s.vehRef);
                if (Dist(vPos, playerPos) >= 75.0f || elapsed >= 30000) {
                    ReleaseSessionCleanly(s, "departed_cleanly", true);
                }
            }
            break;
        }

        default:
            ReleaseSessionCleanly(s, "invalid_state", false);
            break;
        }
    }

    PublishCoordinationState();
}

static void PreBindOwnCruiserAndPartner(ArrestSession& s, const Vec3& copPos,
                                        int pedCount, DWORD nowMs) {
    int copPrevSeat = -99;
    EntityRef ownVeh = GetCopOwnCruiser(s.copRef, s.copHandle, copPos, nowMs, &s, &copPrevSeat);
    if (!ownVeh.valid()) return;

    s.preboundOwnVehRef = ownVeh;
    int partnerHint = -99;
    EntityRef partner = FindPartnerForOwnCruiser(ownVeh, ResolveVehicleHandle(ownVeh),
                                                 s.copRef, s.copHandle, pedCount, nowMs,
                                                 &s, partnerHint);
    if (!partner.valid()) return;

    s.ownCarPartnerRef    = partner;
    s.ownCarPartnerHandle = ResolveEntityHandle(partner);
    bool partnerInDrvSeat = (Native_GetPedInVehicleSeat(ownVeh, -1) == partner);
    if (partnerInDrvSeat || partnerHint == -1) {
        s.ownCarPartnerSeat = -1;
        s.ownCarCopSeat     = 0;
    } else {
        s.ownCarCopSeat     = -1;
        s.ownCarPartnerSeat = 0;
    }

    PublishCoordinationState();
    Native_SetBlockingNonTempEvents(partner, true);
    Native_SetPedKeepTask(partner, true);
    if (partnerInDrvSeat) {
        HoldCruiserWaiting(ownVeh, partner, nowMs, s.lastHaltReassertMs);
    }
    LogMsg("[PREBIND] cop=0x%X ownCruiser partner=0x%X (partnerInDrv=%d copSeat=%d partnerSeat=%d)",
           s.copHandle, s.ownCarPartnerHandle, partnerInDrvSeat ? 1 : 0,
           s.ownCarCopSeat, s.ownCarPartnerSeat);
}

static bool TryStartNewArrest(int pedCount, DWORD nowMs) {
    if (ActiveSessionCount() >= g_cfg.maxConcurrentArrests) return false;

    const float detR2 = g_cfg.copDetectRadius * g_cfg.copDetectRadius;
    const float downedDetR = fmaxf(g_cfg.copDetectRadius, 12.0f);
    const float downedDetR2 = downedDetR * downedDetR;
    const DWORD standoffMs = static_cast<DWORD>(g_cfg.standoffConfirmMs);

    // 1. Prune stale standoffs
    for (int k = 0; k < MAX_STANDOFFS; ++k) {
        if (g_standoffs[k].suspectHandle != 0 && (nowMs - g_standoffs[k].lastSeenMs) > 3000) {
            g_standoffs[k] = StandoffEntry{};
        }
    }

    // Check active lethal threats & eligible suspects before iterating cops
    int activeLethalThreatCount = 0;
    bool anyEligibleSuspect = false;
    for (int i = 0; i < pedCount; ++i) {
        const PedSnap& p = g_peds[i];
        if (p.isCop) continue;
        if (!p.incapacitated && (p.isShooting || p.isArmedGun)) {
            activeLethalThreatCount++;
            continue;
        }
        if (!p.inVehicle && !p.isDeadlyMelee && !p.isCuffed && !p.incapacitated &&
            !p.isDownedNonLethal &&
            p.wantedLevel >= 1 && p.wantedLevel <= 2 &&
            !g_cfg.nativeTaskArrestMode) {
            anyEligibleSuspect = true;
        }
    }
    if (!anyEligibleSuspect) return false;

    for (int ci = 0; ci < pedCount; ++ci) {
        const PedSnap& cop = g_peds[ci];
        if (!cop.isCop || cop.inVehicle) continue;
        if (IsEntityInAnySession(cop.ref, cop.handle)) continue;

        int   bestSusIdx = -1;
        float bestD2     = downedDetR2;
        bool  immediate  = false;

        for (int si = 0; si < pedCount; ++si) {
            const PedSnap& sus = g_peds[si];
            if (sus.isCop || sus.inVehicle || sus.isArmedGun || sus.isDeadlyMelee || sus.isShooting ||
                sus.isCuffed || sus.incapacitated || sus.isDownedNonLethal) continue;
            if (sus.wantedLevel < 1 || sus.wantedLevel > 2) continue;
            if (IsRecentGunman(sus.handle, nowMs)) continue;
            if (WasSuspectHandled(sus.handle, nowMs)) continue;
            if (IsEntityInAnySession(sus.ref, sus.handle)) continue;
            if (g_cfg.nativeTaskArrestMode) continue;

            float d2 = DistSq(cop.pos, sus.pos);
            // Only expand to 12m taser-chase radius for wanted/incident downed suspects;
            // non-wanted downed NPCs require close copDetectRadius and no active gunfight.
            if (sus.isDownedNonLethal && !sus.hasWantedOrIncident && activeLethalThreatCount > 0) continue;
            float allowedD2 = (sus.isDownedNonLethal && sus.hasWantedOrIncident) ? downedDetR2 : detR2;
            if (d2 > allowedD2 || d2 > bestD2) continue;
            if (fabsf(cop.pos.z - sus.pos.z) > 3.0f) continue;

            bool copTargeting = CallBoolEE(N_IS_PED_IN_COMBAT, cop.ref, sus.ref);
            bool isMeleeLock  = false;
            if (!copTargeting && CallBoolE(N_IS_PED_IN_MELEE_COMBAT, cop.ref)) {
                EntityRef mt = CallEntityE(N_GET_MELEE_TARGET_FOR_PED, cop.ref);
                if (mt == sus.ref) isMeleeLock = true;
            }
            bool hitByCop = sus.isDownedNonLethal && Native_HasEntityBeenDamagedByEntity(sus.ref, cop.ref);

            if (sus.isDownedNonLethal && (sus.hasWantedOrIncident || copTargeting || isMeleeLock || hitByCop)) {
                bestSusIdx = si;
                bestD2     = d2;
                immediate  = true;
            } else if (!sus.isDownedNonLethal && sus.hasWantedOrIncident && (copTargeting || isMeleeLock || d2 <= 10.0f * 10.0f)) {
                bestSusIdx = si;
                bestD2     = d2;
                immediate  = true;
            } else if (copTargeting) {
                // Track police aiming/confronting an unarmed NPC over standoff_confirm_ms
                int slot = -1;
                for (int k = 0; k < MAX_STANDOFFS; ++k) {
                    if (g_standoffs[k].suspectHandle == sus.handle &&
                        g_standoffs[k].copHandle == cop.handle) {
                        slot = k;
                        break;
                    }
                    if (g_standoffs[k].suspectHandle == 0 && slot < 0) slot = k;
                }
                if (slot >= 0) {
                    if (g_standoffs[slot].suspectHandle != sus.handle) {
                        g_standoffs[slot].suspectHandle = sus.handle;
                        g_standoffs[slot].copHandle     = cop.handle;
                        g_standoffs[slot].firstSeenMs   = nowMs;
                    }
                    g_standoffs[slot].lastSeenMs = nowMs;
                    if (!immediate && (nowMs - g_standoffs[slot].firstSeenMs) >= standoffMs) {
                        bestSusIdx = si;
                        bestD2     = d2;
                    }
                }
            }
        }

        if (bestSusIdx < 0) continue;

        // Allocate free session slot
        ArrestSession* freeSlot = nullptr;
        for (int k = 0; k < MAX_ARRESTS; ++k) {
            if (!g_sessions[k].active) {
                freeSlot = &g_sessions[k];
                break;
            }
        }
        if (!freeSlot) return false;

        const PedSnap& sus = g_peds[bestSusIdx];

        // Publish ownership BEFORE issuing arrest tasks so PoliceAiFix / LawOrderComponent yield immediately
        *freeSlot = ArrestSession{};
        freeSlot->active         = true;
        freeSlot->state          = STATE_ARRESTING;
        freeSlot->copRef         = cop.ref;
        freeSlot->copHandle      = cop.handle;
        freeSlot->suspectRef     = sus.ref;
        freeSlot->suspectHandle  = sus.handle;
        freeSlot->pendingWakeUp  = sus.isDownedNonLethal;
        freeSlot->stateEnteredMs = nowMs;
        freeSlot->lastDist       = sqrtf(bestD2);
        freeSlot->lastDistCheckMs = nowMs;
        PublishCoordinationState();

        CalmSuspectHostility(sus.ref);
        Native_SetBlockingNonTempEvents(sus.ref, true);
        Native_SetPedKeepTask(sus.ref, true);
        Native_SetPedFleeAttributes(sus.ref, 0, false);
        bool bbOk = false;
        if (!sus.isDownedNonLethal) {
            Native_ClearPedTasks(sus.ref, true);
            Native_TaskStandStill(sus.ref, 20000);
        }

        Native_ClearPedTasks(cop.ref, true);
        Native_SetBlockingNonTempEvents(cop.ref, true);
        Native_SetPedKeepTask(cop.ref, true);
        const float startDist = sqrtf(bestD2);
        if (sus.isDownedNonLethal) {
            Native_TaskGoToEntity(cop.ref, sus.ref, 15000, WAKEUP_APPROACH_STOP_DIST, 1.8f);
        } else if (startDist > g_cfg.nativeArrestStartDist) {
            Native_TaskGoToEntity(cop.ref, sus.ref, 15000, NATIVE_ARREST_IDEAL_DIST, 1.8f);
        } else {
            Native_TaskTurnToFaceEntity(cop.ref, sus.ref, 1500);
        }

        PreBindOwnCruiserAndPartner(*freeSlot, cop.pos, pedCount, nowMs);

        LogMsg("[START] cop=0x%X arresting non-firearm NPC=0x%X (wl=%d dist=%.1fm wantedOrInc=%d immediate=%d downedNonLethal=%d bbOk=%d)",
               cop.handle, sus.handle, sus.wantedLevel, sqrtf(bestD2),
               sus.hasWantedOrIncident ? 1 : 0, immediate ? 1 : 0, sus.isDownedNonLethal ? 1 : 0, bbOk ? 1 : 0);
        return true;
    }

    return false;
}

struct BystanderCooldown {
    uint32_t copHandle   = 0;
    DWORD    lastClearMs = 0;
};
static constexpr int MAX_BYSTANDER_COOLDOWNS = 32;
static BystanderCooldown g_bystanderCooldowns[MAX_BYSTANDER_COOLDOWNS] = {};

// ============================================================================
// Native Non-Lethal Force & TASK_ARREST_PED Controller
// ============================================================================
struct WantedCombatTrack {
    uint32_t susHandle   = 0;
    uint32_t lastHash    = 0;
    DWORD    lastCheckMs = 0;
};
struct CopCombatStyleTrack {
    EntityRef copRef{};
    uint32_t  copHandle          = 0;
    uint32_t  susHandle          = 0;
    DWORD     appliedMs          = 0;
    DWORD     lastRefreshMs      = 0;
    DWORD     lastStyleReapplyMs = 0;
    DWORD     lastWeaponCheckMs  = 0;
    DWORD     lastDisarmLogMs    = 0;
    bool      lastInVehicle      = false;
    int8_t    hasTaser           = -1; // -1=unknown, 0=no, 1=yes (cached once per cop)
};
struct CopStyleCooldown {
    uint32_t copHandle = 0;
    DWORD    clearedMs = 0;
};
struct NativeArrestPairTrack {
    uint32_t copHandle     = 0;
    uint32_t susHandle     = 0;
    DWORD    firstIssuedMs = 0;
    DWORD    lastIssuedMs  = 0;
};
struct NativeCuffedTrack {
    uint32_t susHandle     = 0;
    DWORD    firstCuffedMs = 0;
};
struct NativeProgLogTrack {
    uint32_t susHandle = 0;
    DWORD    lastLogMs = 0;
};

static constexpr int MAX_WANTED_COMBAT_TRACK = 32;
static constexpr int MAX_COP_STYLE_TRACK     = 48;
static constexpr int MAX_COP_STYLE_COOLDOWN  = 32;
static constexpr int MAX_NATIVE_ARREST_PAIRS = 32;
static constexpr int MAX_NATIVE_CUFFED_TRACK = 16;

static WantedCombatTrack     g_wantedCombatTracks[MAX_WANTED_COMBAT_TRACK] = {};
static int                   g_wantedCombatCursor = 0;
static CopCombatStyleTrack   g_copStyleTracks[MAX_COP_STYLE_TRACK] = {};
static int                   g_copStyleCount = 0;
static CopStyleCooldown      g_copStyleCooldowns[MAX_COP_STYLE_COOLDOWN] = {};
static int                   g_copStyleCooldownCursor = 0;
static NativeArrestPairTrack g_nativeArrestPairs[MAX_NATIVE_ARREST_PAIRS] = {};
static int                   g_nativeArrestPairCursor = 0;
static NativeCuffedTrack     g_nativeCuffedTracks[MAX_NATIVE_CUFFED_TRACK] = {};
static NativeProgLogTrack    g_nativeProgLogs[16] = {};
static int                   g_nativeProgLogCursor = 0;

static void ClearCopCombatStyleImmediate(const EntityRef& copRef) {
    if (!copRef.valid() || !CallBoolE(N_DOES_ENTITY_EXIST, copRef)) return;
    if (IsNativeAvailable(N_CLEAR_PED_COMBAT_STYLE)) {
        Native_ClearPedCombatStyle(copRef, 2);
    }
    if (IsNativeAvailable(N_CLEAR_PED_COMBAT_STYLE_MOD)) {
        for (int i = 0; i < 2; ++i) {
            Native_ClearPedCombatStyleMod(copRef, HASH_COMBAT_STYLE_MODS[i]);
        }
    }
}

static void ClearAllNonLethalOverrides() {
    for (int i = 0; i < g_copStyleCount; ++i) {
        if (g_copStyleTracks[i].copRef.valid()) {
            ClearCopCombatStyleImmediate(g_copStyleTracks[i].copRef);
        }
    }
    g_copStyleCount = 0;
    for (int i = 0; i < MAX_COP_STYLE_TRACK; ++i) g_copStyleTracks[i] = CopCombatStyleTrack{};
    for (int i = 0; i < MAX_COP_STYLE_COOLDOWN; ++i) g_copStyleCooldowns[i] = CopStyleCooldown{};
    g_copStyleCooldownCursor = 0;
    for (int i = 0; i < MAX_WANTED_COMBAT_TRACK; ++i) g_wantedCombatTracks[i] = WantedCombatTrack{};
    g_wantedCombatCursor = 0;
    for (int i = 0; i < MAX_NATIVE_ARREST_PAIRS; ++i) g_nativeArrestPairs[i] = NativeArrestPairTrack{};
    g_nativeArrestPairCursor = 0;
    for (int i = 0; i < MAX_NATIVE_CUFFED_TRACK; ++i) g_nativeCuffedTracks[i] = NativeCuffedTrack{};
}

static void RecordCopStyleCooldown(uint32_t copHandle, DWORD nowMs) {
    if (copHandle == 0) return;
    g_copStyleCooldowns[g_copStyleCooldownCursor].copHandle = copHandle;
    g_copStyleCooldowns[g_copStyleCooldownCursor].clearedMs = nowMs;
    g_copStyleCooldownCursor = (g_copStyleCooldownCursor + 1) % MAX_COP_STYLE_COOLDOWN;
}

static bool IsCopInStyleCooldown(uint32_t copHandle, DWORD nowMs) {
    for (int i = 0; i < MAX_COP_STYLE_COOLDOWN; ++i) {
        const auto& c = g_copStyleCooldowns[i];
        if (c.copHandle == copHandle && c.clearedMs != 0 && (nowMs - c.clearedMs) < 10000u) {
            return true;
        }
    }
    return false;
}

static void SyncWantedCombatInfo(const PedSnap& sus, bool isLethal, DWORD nowMs) {
    if (!IsNativeAvailable(N_GET_WANTED_INCIDENT_FOR_PED) ||
        !IsNativeAvailable(N_SET_WANTED_AI_COMBAT_INFO)) {
        return;
    }
    const uint32_t targetHash = isLethal ? HASH_LAW_COMBAT_LETHAL : HASH_LAW_COMBAT_NONLETHAL;
    int slot = -1;
    for (int i = 0; i < MAX_WANTED_COMBAT_TRACK; ++i) {
        if (g_wantedCombatTracks[i].susHandle == sus.handle) {
            slot = i;
            break;
        }
    }
    if (slot >= 0) {
        const DWORD dt = nowMs - g_wantedCombatTracks[slot].lastCheckMs;
        if (dt < 1000u) return;
        if (g_wantedCombatTracks[slot].lastHash == targetHash && dt < 3000u) return;
    } else {
        slot = g_wantedCombatCursor;
        g_wantedCombatCursor = (g_wantedCombatCursor + 1) % MAX_WANTED_COMBAT_TRACK;
        g_wantedCombatTracks[slot].susHandle = sus.handle;
        g_wantedCombatTracks[slot].lastHash  = 0;
    }
    g_wantedCombatTracks[slot].lastCheckMs = nowMs;

    int32_t incId = Native_GetWantedIncidentForPed(sus.ref, HASH_LAW_COMBAT_LETHAL, false);
    if (incId < 0) {
        incId = Native_GetWantedIncidentForPed(sus.ref, 0u, false);
    }
    if (incId >= 0) {
        Native_SetWantedAiCombatInfo(incId, targetHash);
        if (g_wantedCombatTracks[slot].lastHash != targetHash) {
            LogMsg("[NONLETHAL-INC] sus=0x%X inc=%d hash=0x%08X lethal=%d",
                   sus.handle, incId, targetHash, isLethal ? 1 : 0);
        }
        g_wantedCombatTracks[slot].lastHash = targetHash;
    }
}

static void PruneCopCombatStyles(int pedCount, bool anyLethalActive, bool playerWanted, DWORD nowMs) {
    for (int i = 0; i < g_copStyleCount; ) {
        const CopCombatStyleTrack& t = g_copStyleTracks[i];
        bool shouldClear = false;
        if (anyLethalActive || playerWanted) {
            shouldClear = true;
        } else if (!IsEntityAlivePed(t.copRef)) {
            shouldClear = true;
        } else if ((nowMs - t.lastRefreshMs) > 60000u || (nowMs - t.appliedMs) > 300000u) {
            shouldClear = true;
        } else {
            bool susStillValid = false;
            for (int si = 0; si < pedCount; ++si) {
                const PedSnap& s = g_peds[si];
                if (s.handle == t.susHandle) {
                    if (s.hasWantedOrIncident && !s.isDownedNonLethal && !s.isCuffed && !s.incapacitated) {
                        susStillValid = true;
                    }
                    break;
                }
            }
            if (!susStillValid) shouldClear = true;
        }

        if (shouldClear) {
            if (IsEntityAlivePed(t.copRef)) {
                ClearCopCombatStyleImmediate(t.copRef);
                RecordCopStyleCooldown(t.copHandle, nowMs);
            }
            g_copStyleTracks[i] = g_copStyleTracks[--g_copStyleCount];
        } else {
            ++i;
        }
    }
}

static inline void PushCopNonLethalStyleNatives(const EntityRef& copRef) {
    Native_SetPedCombatStyle(copRef, HASH_COMBAT_STYLE_NONLETHAL, 2, -1.0f);
    if (IsNativeAvailable(N_SET_PED_COMBAT_STYLE_MOD)) {
        for (int i = 0; i < 2; ++i) {
            Native_SetPedCombatStyleMod(copRef, HASH_COMBAT_STYLE_MODS[i], -1.0f);
        }
    }
}

static void ApplyCopNonLethalStyle(const PedSnap& cop, const PedSnap& sus, float distSq, DWORD nowMs) {
    CopCombatStyleTrack* track = nullptr;
    bool isNew = false;
    for (int i = 0; i < g_copStyleCount; ++i) {
        if (g_copStyleTracks[i].copHandle == cop.handle) {
            track = &g_copStyleTracks[i];
            break;
        }
    }
    if (!track) {
        if (IsCopInStyleCooldown(cop.handle, nowMs)) return;
        if (g_copStyleCount >= MAX_COP_STYLE_TRACK) return;
        if (!IsNativeAvailable(N_SET_PED_COMBAT_STYLE)) return;

        PushCopNonLethalStyleNatives(cop.ref);
        track = &g_copStyleTracks[g_copStyleCount++];
        *track = CopCombatStyleTrack{};
        track->copRef             = cop.ref;
        track->copHandle          = cop.handle;
        track->susHandle          = sus.handle;
        track->appliedMs          = nowMs;
        track->lastRefreshMs      = nowMs;
        track->lastStyleReapplyMs = nowMs;
        track->lastInVehicle      = cop.inVehicle;
        isNew = true;
        LogMsg("[NONLETHAL-STYLE] Applied to cop=0x%X for sus=0x%X (veh=%d)",
               cop.handle, sus.handle, cop.inVehicle ? 1 : 0);
    } else {
        track->susHandle     = sus.handle;
        track->lastRefreshMs = nowMs;
    }

    const bool justExitedVeh = (!isNew && track->lastInVehicle && !cop.inVehicle);
    track->lastInVehicle = cop.inVehicle;

    // Engine resets/overrides combat style when a cop is recruited or exits cruiser into foot combat.
    // Re-apply immediately on vehicle->foot transition, or every 3s while on foot (zero cost while driving).
    if (!isNew && !cop.inVehicle && IsNativeAvailable(N_SET_PED_COMBAT_STYLE)) {
        if (justExitedVeh || (nowMs - track->lastStyleReapplyMs) >= 3000u) {
            PushCopNonLethalStyleNatives(cop.ref);
            track->lastStyleReapplyMs = nowMs;
            if (justExitedVeh) {
                LogMsg("[NONLETHAL-STYLE] Refreshed on foot exit cop=0x%X for sus=0x%X",
                       cop.handle, sus.handle);
            }
        }
    }

    // Live-firearm guard for on-foot cops within 45m (throttled to 500ms, or immediate on foot exit).
    // Short-circuits on taser/unarmed with 1 native call; caches HAS_PED_GOT_WEAPON(taser) once per cop.
    if (!cop.inVehicle && distSq <= (45.0f * 45.0f) &&
        (justExitedVeh || isNew || (nowMs - track->lastWeaponCheckMs) >= 500u)) {
        track->lastWeaponCheckMs = nowMs;
        const uint32_t curW = Native_GetCurrentPedWeapon(cop.ref);
        if (curW != 0u && curW != WEAPON_TASER && curW != WEAPON_UNARMED_FALLBACK &&
            CallBoolEI(N_IS_PED_ARMED, cop.ref, 4)) {
            if (track->hasTaser < 0) {
                track->hasTaser = Native_HasPedGotWeapon(cop.ref, WEAPON_TASER) ? 1 : 0;
            }
            const char* swapTarget = "UNARMED";
            if (track->hasTaser == 1) {
                Native_SetCurrentPedWeapon(cop.ref, WEAPON_TASER, true);
                swapTarget = "TASER";
            } else {
                HolsterCopToUnarmed(cop.ref);
            }
            if (IsNativeAvailable(N_SET_PED_COMBAT_STYLE) && (nowMs - track->lastStyleReapplyMs) >= 1000u) {
                PushCopNonLethalStyleNatives(cop.ref);
                track->lastStyleReapplyMs = nowMs;
            }
            if (track->lastDisarmLogMs == 0u || (nowMs - track->lastDisarmLogMs) >= 3000u) {
                track->lastDisarmLogMs = nowMs;
                LogMsg("[NONLETHAL-DISARM] cop=0x%X swapped firearm 0x%08X -> %s for sus=0x%X (d=%.1fm)",
                       cop.handle, curW, swapTarget, sus.handle, sqrtf(distSq));
            }
        }
    }
}

static void MaintainNativeNonLethalForce(int pedCount, bool playerWanted, DWORD nowMs) {
    bool anyLethalActive = false;
    bool anyNonLethalCandidate = false;
    for (int i = 0; i < pedCount; ++i) {
        const PedSnap& s = g_peds[i];
        if (s.isCop || !s.isAnyWanted) continue;
        const bool isLethal = s.isArmedGun || s.isShooting || s.isDeadlyMelee ||
                              IsRecentGunman(s.handle, nowMs) || (s.wantedLevel >= 3);
        if (s.wantedLevel >= 3) {
            struct DisallowCache { uint32_t handle; DWORD ms; };
            static DisallowCache s_disCache[32] = {};
            static uint32_t s_disNext = 0;
            bool recentlySet = false;
            for (int k = 0; k < 32; ++k) {
                if (s_disCache[k].handle == s.handle && (nowMs - s_disCache[k].ms) < 2000u) {
                    recentlySet = true;
                    break;
                }
            }
            if (!recentlySet) {
                Native_SetCanLawArrest(s.ref, false);
                s_disCache[s_disNext & 31u] = { s.handle, nowMs };
                ++s_disNext;
            }
        }
        if (isLethal) anyLethalActive = true;
        else if (s.hasWantedOrIncident && !s.isDownedNonLethal) anyNonLethalCandidate = true;
        SyncWantedCombatInfo(s, isLethal, nowMs);
    }

    PruneCopCombatStyles(pedCount, anyLethalActive, playerWanted, nowMs);
    if (anyLethalActive || playerWanted || !anyNonLethalCandidate) return;

    const float r2 = g_cfg.nativeNonLethalRadius * g_cfg.nativeNonLethalRadius;
    for (int ci = 0; ci < pedCount; ++ci) {
        const PedSnap& cop = g_peds[ci];
        if (!cop.isCop) continue;
        if (IsEntityInAnySession(cop.ref, cop.handle)) continue;
        for (int si = 0; si < pedCount; ++si) {
            const PedSnap& sus = g_peds[si];
            if (sus.isCop || !sus.hasWantedOrIncident || sus.isDownedNonLethal) continue;
            if (WasSuspectHandled(sus.handle, nowMs)) continue;
            const float d2 = DistSq(cop.pos, sus.pos);
            if (d2 <= r2) {
                ApplyCopNonLethalStyle(cop, sus, d2, nowMs);
                break;
            }
        }
    }
}

static bool CheckNativeArrestPairCooldown(uint32_t copHandle, uint32_t susHandle, DWORD nowMs) {
    for (int i = 0; i < MAX_NATIVE_ARREST_PAIRS; ++i) {
        const auto& p = g_nativeArrestPairs[i];
        if (p.copHandle == copHandle && p.susHandle == susHandle &&
            p.lastIssuedMs != 0 && (nowMs - p.lastIssuedMs) < 8000u) {
            return false;
        }
    }
    return true;
}

static void RecordNativeArrestPair(uint32_t copHandle, uint32_t susHandle, DWORD nowMs) {
    for (int i = 0; i < MAX_NATIVE_ARREST_PAIRS; ++i) {
        if (g_nativeArrestPairs[i].copHandle == copHandle && g_nativeArrestPairs[i].susHandle == susHandle) {
            if (g_nativeArrestPairs[i].firstIssuedMs == 0) {
                g_nativeArrestPairs[i].firstIssuedMs = nowMs;
            }
            g_nativeArrestPairs[i].lastIssuedMs = nowMs;
            return;
        }
    }
    g_nativeArrestPairs[g_nativeArrestPairCursor].copHandle     = copHandle;
    g_nativeArrestPairs[g_nativeArrestPairCursor].susHandle     = susHandle;
    g_nativeArrestPairs[g_nativeArrestPairCursor].firstIssuedMs = nowMs;
    g_nativeArrestPairs[g_nativeArrestPairCursor].lastIssuedMs  = nowMs;
    g_nativeArrestPairCursor = (g_nativeArrestPairCursor + 1) % MAX_NATIVE_ARREST_PAIRS;
}

static void ClearNativeArrestPairsForSuspect(uint32_t susHandle) {
    if (susHandle == 0) return;
    for (int i = 0; i < MAX_NATIVE_ARREST_PAIRS; ++i) {
        if (g_nativeArrestPairs[i].susHandle == susHandle) {
            g_nativeArrestPairs[i] = NativeArrestPairTrack{};
        }
    }
}

static bool GetNativeArrestFirstIssuedMs(uint32_t susHandle, DWORD* outFirstMs, uint32_t* outCopHandle) {
    DWORD earliestMs = 0;
    uint32_t copH = 0;
    bool found = false;
    for (int i = 0; i < MAX_NATIVE_ARREST_PAIRS; ++i) {
        const auto& p = g_nativeArrestPairs[i];
        if (p.susHandle == susHandle && p.firstIssuedMs != 0) {
            if (!found || p.firstIssuedMs < earliestMs) {
                found = true;
                earliestMs = p.firstIssuedMs;
                copH = p.copHandle;
            }
        }
    }
    if (outFirstMs) *outFirstMs = earliestMs;
    if (outCopHandle) *outCopHandle = copH;
    return found;
}

static bool CheckAndStampBystanderCooldown(uint32_t copHandle, DWORD nowMs);

static void DisengageBystandersForNativeArrest(const PedSnap& sus, uint32_t arrestingCopHandle, int pedCount, DWORD nowMs) {
    const bool checkArrestingAny = IsNativeAvailable(N_IS_PED_ARRESTING_ANY_PED);
    for (int pi = 0; pi < pedCount; ++pi) {
        const PedSnap& p = g_peds[pi];
        if (!p.isCop || p.inVehicle) continue;
        if (p.handle == arrestingCopHandle) continue;
        if (IsEntityInAnySession(p.ref, p.handle)) continue;
        if (checkArrestingAny && CallBoolE(N_IS_PED_ARRESTING_ANY_PED, p.ref)) continue;

        float d2 = DistSq(p.pos, sus.pos);
        if (d2 > 25.0f * 25.0f) continue;

        bool inCombat = CallBoolEE(N_IS_PED_IN_COMBAT, p.ref, sus.ref);
        bool inMelee  = false;
        if (!inCombat && CallBoolE(N_IS_PED_IN_MELEE_COMBAT, p.ref)) {
            EntityRef mt = CallEntityE(N_GET_MELEE_TARGET_FOR_PED, p.ref);
            inMelee = (mt == sus.ref) || (d2 <= 4.5f * 4.5f);
        }
        bool hitSus = !inCombat && !inMelee &&
                      Native_HasEntityBeenDamagedByEntity(sus.ref, p.ref);
        if (!inCombat && !inMelee && !hitSus) continue;
        if (!CheckAndStampBystanderCooldown(p.handle, nowMs)) continue;

        Native_SetPedKeepTask(p.ref, false);
        Native_ClearPedTasks(p.ref, true);
        Native_TaskStandStill(p.ref, 2500);
        LogMsg("[NATIVE-ARREST-BYSTANDER] Disengaged cop=0x%X from natively-arrested sus=0x%X (dist=%.1fm)",
               p.handle, sus.handle, sqrtf(d2));
    }
}

static bool ShouldLogNativeProg(uint32_t susHandle, DWORD nowMs) {
    for (int i = 0; i < 16; ++i) {
        if (g_nativeProgLogs[i].susHandle == susHandle) {
            if ((nowMs - g_nativeProgLogs[i].lastLogMs) < 2000u) return false;
            g_nativeProgLogs[i].lastLogMs = nowMs;
            return true;
        }
    }
    g_nativeProgLogs[g_nativeProgLogCursor].susHandle = susHandle;
    g_nativeProgLogs[g_nativeProgLogCursor].lastLogMs = nowMs;
    g_nativeProgLogCursor = (g_nativeProgLogCursor + 1) % 16;
    return true;
}

static void TickNativeTaskArrest(int pedCount, DWORD nowMs) {
    if (!IsNativeAvailable(N_TASK_ARREST_PED)) return;

    const bool checkBeingArrested = IsNativeAvailable(N_IS_PED_BEING_ARRESTED);
    const bool checkArrestingAny  = IsNativeAvailable(N_IS_PED_ARRESTING_ANY_PED);

    for (int si = 0; si < pedCount; ++si) {
        const PedSnap& sus = g_peds[si];
        if (sus.isCop || !sus.hasWantedOrIncident || sus.isDownedNonLethal ||
            sus.isCuffed || sus.incapacitated) continue;
        if (IsEntityInAnySession(sus.ref, sus.handle)) continue;
        if (WasSuspectHandled(sus.handle, nowMs)) continue;

        if (checkBeingArrested && CallBoolE(N_IS_PED_BEING_ARRESTED, sus.ref)) {
            DWORD firstMs = 0;
            uint32_t trackedCop = 0;
            GetNativeArrestFirstIssuedMs(sus.handle, &firstMs, &trackedCop);
            static DWORD s_lastBystanderDisengageMs = 0;
            if (s_lastBystanderDisengageMs == 0 || (nowMs - s_lastBystanderDisengageMs) >= 300u) {
                s_lastBystanderDisengageMs = nowMs;
                DisengageBystandersForNativeArrest(sus, trackedCop, pedCount, nowMs);
            }
            if (ShouldLogNativeProg(sus.handle, nowMs)) {
                LogMsg("[NATIVE-ARREST-PROG] sus=0x%X beingArrested=1 elapsed=%lums",
                       sus.handle, firstMs ? static_cast<unsigned long>(nowMs - firstMs) : 0UL);
            }
            if (firstMs == 0 || (nowMs - firstMs) < 22000u) {
                continue;
            }
        }

        // Stall / terrain-stuck safety fallback (18s without native cuff)
        {
            DWORD firstMs = 0;
            uint32_t trackedCop = 0;
            if (GetNativeArrestFirstIssuedMs(sus.handle, &firstMs, &trackedCop) &&
                (nowMs - firstMs) >= 18000u &&
                ActiveSessionCount() < g_cfg.maxConcurrentArrests) {
                int fbCopIdx = -1;
                float fbBestDist = 3.5f;
                for (int ci = 0; ci < pedCount; ++ci) {
                    const PedSnap& c = g_peds[ci];
                    if (!c.isCop || c.inVehicle || IsEntityInAnySession(c.ref, c.handle)) continue;
                    float cd = Dist(c.pos, sus.pos);
                    if (cd > 3.5f) continue;
                    if (c.handle == trackedCop) {
                        fbCopIdx = ci;
                        fbBestDist = cd;
                        break;
                    }
                    if (fbCopIdx < 0 || cd < fbBestDist) {
                        fbCopIdx = ci;
                        fbBestDist = cd;
                    }
                }
                if (fbCopIdx >= 0) {
                    ArrestSession* freeSlot = nullptr;
                    for (int k = 0; k < MAX_ARRESTS; ++k) {
                        if (!g_sessions[k].active) {
                            freeSlot = &g_sessions[k];
                            break;
                        }
                    }
                    if (freeSlot) {
                        const PedSnap& cop = g_peds[fbCopIdx];
                        ClearNativeArrestPairsForSuspect(sus.handle);
                        *freeSlot = ArrestSession{};
                        freeSlot->active          = true;
                        freeSlot->state           = STATE_FIND_OR_CALL_VEHICLE;
                        freeSlot->copRef          = cop.ref;
                        freeSlot->copHandle       = cop.handle;
                        freeSlot->suspectRef      = sus.ref;
                        freeSlot->suspectHandle   = sus.handle;
                        freeSlot->stateEnteredMs  = nowMs;
                        freeSlot->lastDist        = fbBestDist;
                        freeSlot->lastDistCheckMs = nowMs;
                        PublishCoordinationState();

                        ClearSuspectWantedAndHostility(sus.ref);
                        ApplyCuffedPose(sus.ref, sus.handle, true);
                        PreBindOwnCruiserAndPartner(*freeSlot, cop.pos, pedCount, nowMs);
                        LogMsg("[NATIVE-ARREST-FALLBACK] sus=0x%X stalled %lums without native cuff (cop=0x%X d=%.1fm) -> clean cuff & escort handoff",
                               sus.handle, static_cast<unsigned long>(nowMs - firstMs),
                               cop.handle, fbBestDist);
                        continue;
                    }
                }
            }
        }

        int   bestCopIdx  = -1;
        bool  bestInCbt   = false;
        float bestDist    = 999.0f;
        for (int ci = 0; ci < pedCount; ++ci) {
            const PedSnap& cop = g_peds[ci];
            if (!cop.isCop || cop.inVehicle) continue;
            if (IsEntityInAnySession(cop.ref, cop.handle)) continue;
            if (checkArrestingAny && CallBoolE(N_IS_PED_ARRESTING_ANY_PED, cop.ref)) continue;
            if (!CheckNativeArrestPairCooldown(cop.handle, sus.handle, nowMs)) continue;

            float d = Dist(cop.pos, sus.pos);
            bool inCombat = CallBoolEE(N_IS_PED_IN_COMBAT, cop.ref, sus.ref);
            bool eligible = inCombat || (d <= 12.0f && fabsf(cop.pos.z - sus.pos.z) <= 3.0f);
            if (!eligible) continue;

            if (bestCopIdx < 0 ||
                (inCombat && !bestInCbt) ||
                (inCombat == bestInCbt && d < bestDist)) {
                bestCopIdx = ci;
                bestInCbt  = inCombat;
                bestDist   = d;
            }
        }

        if (bestCopIdx < 0) continue;
        const PedSnap& cop = g_peds[bestCopIdx];
        Native_SetCanLawArrest(sus.ref, true);
        Native_SetBlockingNonTempEvents(cop.ref, false);
        Native_SetPedKeepTask(cop.ref, false);
        Native_SetBlockingNonTempEvents(sus.ref, false);
        Native_SetPedKeepTask(sus.ref, false);
        Native_TaskArrestPed(cop.ref, sus.ref);
        Native_SetPedConfigFlag(cop.ref, 146, true);
        RecordNativeArrestPair(cop.handle, sus.handle, nowMs);
        DisengageBystandersForNativeArrest(sus, cop.handle, pedCount, nowMs);
        LogMsg("[NATIVE-ARREST] Dispatched TASK_ARREST_PED cop=0x%X -> sus=0x%X dist=%.2fm inCombat=%d",
               cop.handle, sus.handle, bestDist, bestInCbt ? 1 : 0);
    }
}

static bool WasSuspectTrackedForNativeArrest(uint32_t susHandle, uint32_t* outCopHandle) {
    DWORD latestMs = 0;
    uint32_t foundCop = 0;
    bool tracked = false;
    for (int i = 0; i < MAX_NATIVE_ARREST_PAIRS; ++i) {
        if (g_nativeArrestPairs[i].susHandle == susHandle && g_nativeArrestPairs[i].lastIssuedMs != 0) {
            tracked = true;
            if (g_nativeArrestPairs[i].lastIssuedMs >= latestMs) {
                latestMs = g_nativeArrestPairs[i].lastIssuedMs;
                foundCop = g_nativeArrestPairs[i].copHandle;
            }
        }
    }
    if (!tracked) {
        for (int i = 0; i < MAX_WANTED_COMBAT_TRACK; ++i) {
            if (g_wantedCombatTracks[i].susHandle == susHandle && g_wantedCombatTracks[i].lastCheckMs != 0) {
                tracked = true;
                break;
            }
        }
    }
    if (outCopHandle) *outCopHandle = foundCop;
    return tracked;
}

static void TryStartEscortForNativelyCuffed(int pedCount, DWORD nowMs) {
    if (ActiveSessionCount() >= g_cfg.maxConcurrentArrests) return;

    const bool checkBeingArrested = IsNativeAvailable(N_IS_PED_BEING_ARRESTED);
    for (int si = 0; si < pedCount; ++si) {
        const PedSnap& sus = g_peds[si];
        if (sus.isCop || !sus.isCuffed || sus.inVehicle || sus.incapacitated) continue;
        if (sus.wantedLevel >= 3) continue;
        if (IsEntityInAnySession(sus.ref, sus.handle)) continue;
        if (WasSuspectHandled(sus.handle, nowMs)) continue;

        uint32_t trackedCop = 0;
        if (!WasSuspectTrackedForNativeArrest(sus.handle, &trackedCop)) continue;

        int tSlot = -1;
        for (int k = 0; k < MAX_NATIVE_CUFFED_TRACK; ++k) {
            if (g_nativeCuffedTracks[k].susHandle == sus.handle) {
                tSlot = k;
                break;
            }
        }
        if (tSlot < 0) {
            for (int k = 0; k < MAX_NATIVE_CUFFED_TRACK; ++k) {
                if (g_nativeCuffedTracks[k].susHandle == 0) {
                    tSlot = k;
                    break;
                }
            }
            if (tSlot < 0) tSlot = 0;
            g_nativeCuffedTracks[tSlot].susHandle     = sus.handle;
            g_nativeCuffedTracks[tSlot].firstCuffedMs = nowMs;
            continue;
        }
        if ((nowMs - g_nativeCuffedTracks[tSlot].firstCuffedMs) < 1500u) continue;
        if (checkBeingArrested && CallBoolE(N_IS_PED_BEING_ARRESTED, sus.ref)) continue;

        int copIdx = -1;
        if (trackedCop != 0) {
            for (int ci = 0; ci < pedCount; ++ci) {
                if (g_peds[ci].handle == trackedCop && g_peds[ci].isCop && !g_peds[ci].inVehicle &&
                    !IsEntityInAnySession(g_peds[ci].ref, g_peds[ci].handle)) {
                    copIdx = ci;
                    break;
                }
            }
        }
        if (copIdx < 0) {
            float bestD = 12.0f;
            for (int ci = 0; ci < pedCount; ++ci) {
                const PedSnap& c = g_peds[ci];
                if (!c.isCop || c.inVehicle || IsEntityInAnySession(c.ref, c.handle)) continue;
                float d = Dist(c.pos, sus.pos);
                if (d <= bestD) {
                    bestD  = d;
                    copIdx = ci;
                }
            }
        }
        if (copIdx < 0) continue;

        ArrestSession* freeSlot = nullptr;
        for (int k = 0; k < MAX_ARRESTS; ++k) {
            if (!g_sessions[k].active) {
                freeSlot = &g_sessions[k];
                break;
            }
        }
        if (!freeSlot) return;

        const PedSnap& cop = g_peds[copIdx];
        g_nativeCuffedTracks[tSlot] = NativeCuffedTrack{};
        ClearNativeArrestPairsForSuspect(sus.handle);

        *freeSlot = ArrestSession{};
        freeSlot->active         = true;
        freeSlot->state          = STATE_FIND_OR_CALL_VEHICLE;
        freeSlot->copRef         = cop.ref;
        freeSlot->copHandle      = cop.handle;
        freeSlot->suspectRef     = sus.ref;
        freeSlot->suspectHandle  = sus.handle;
        freeSlot->stateEnteredMs = nowMs;
        freeSlot->lastDist       = Dist(cop.pos, sus.pos);
        freeSlot->lastDistCheckMs = nowMs;
        PublishCoordinationState();

        ClearSuspectWantedAndHostility(sus.ref);
        ApplyCuffedPose(sus.ref, sus.handle, true);
        PreBindOwnCruiserAndPartner(*freeSlot, cop.pos, pedCount, nowMs);

        LogMsg("[NATIVE-ARREST-HANDOFF] sus=0x%X natively cuffed -> handing to escort with cop=0x%X",
               sus.handle, cop.handle);
        return;
    }
}

// Rampage Crime-Report Test NPC State
static constexpr int MAX_RAMPAGE_TEST_NPCS = 4;
struct RampageTestNpc {
    bool      active = false;
    bool      invincible = false;
    EntityRef ref{0, 0};
    uint32_t  handle = 0;
    uint32_t  weaponHash = 0;
    DWORD     lastMaintainMs = 0;
    DWORD     lastHpLogMs = 0;
};
static RampageTestNpc g_rampageNpcs[MAX_RAMPAGE_TEST_NPCS];
static uint32_t       g_rampageRelGroup = 0u;
static bool           g_rampageStockInit = false;
static uint32_t       g_rampageHatedGroups[64] = {};
static int            g_rampageHatedCount = 0;

static bool IsActiveRampageTestNpc(uint32_t handle) {
    if (handle == 0u) return false;
    for (int i = 0; i < MAX_RAMPAGE_TEST_NPCS; ++i) {
        if (g_rampageNpcs[i].active && g_rampageNpcs[i].handle == handle) {
            return true;
        }
    }
    return false;
}

static void ResetRampageTestNpcs() {
    for (int i = 0; i < MAX_RAMPAGE_TEST_NPCS; ++i) {
        if (g_rampageNpcs[i].active && g_rampageNpcs[i].invincible &&
            g_rampageNpcs[i].ref.valid() && CallBoolE(N_DOES_ENTITY_EXIST, g_rampageNpcs[i].ref)) {
            Native_SetEntityInvincible(g_rampageNpcs[i].ref, false);
        }
        g_rampageNpcs[i] = RampageTestNpc{};
    }
}

// Mission guard: drop all cross-tick memories so resuming after a mission starts fresh.
static void ResetMissionTransientState() {
    ClearAllNonLethalOverrides();
    ResetRampageTestNpcs();
    for (int i = 0; i < MAX_HANDLED; ++i) g_handledSuspects[i] = HandledSuspect{};
    g_handledCursor = 0;
    for (int i = 0; i < MAX_STANDOFFS; ++i) g_standoffs[i] = StandoffEntry{};
    for (int i = 0; i < MAX_RECENT_GUNMEN; ++i) g_recentGunmen[i] = RecentGunman{};
    g_recentGunmanCursor = 0;
    for (int i = 0; i < MAX_RECENT_WANTED; ++i) g_recentWanted[i] = RecentWantedEntry{};
    g_recentWantedCursor = 0;
    for (int i = 0; i < MAX_COP_VEH_TRACK; ++i) g_copVehTracks[i] = CopVehTrack{};
    for (int i = 0; i < MAX_BYSTANDER_COOLDOWNS; ++i) g_bystanderCooldowns[i] = BystanderCooldown{};
}

static bool CheckAndStampBystanderCooldown(uint32_t copHandle, DWORD nowMs) {
    if (copHandle == 0) return false;
    int emptySlot = -1;
    int oldestSlot = 0;
    DWORD oldestMs = g_bystanderCooldowns[0].lastClearMs;
    for (int i = 0; i < MAX_BYSTANDER_COOLDOWNS; ++i) {
        if (g_bystanderCooldowns[i].copHandle == copHandle) {
            if ((nowMs - g_bystanderCooldowns[i].lastClearMs) < 700u) {
                return false;
            }
            g_bystanderCooldowns[i].lastClearMs = nowMs;
            return true;
        }
        if (g_bystanderCooldowns[i].copHandle == 0 && emptySlot < 0) {
            emptySlot = i;
        }
        if (g_bystanderCooldowns[i].lastClearMs < oldestMs) {
            oldestMs = g_bystanderCooldowns[i].lastClearMs;
            oldestSlot = i;
        }
    }
    int slot = (emptySlot >= 0) ? emptySlot : oldestSlot;
    g_bystanderCooldowns[slot].copHandle = copHandle;
    g_bystanderCooldowns[slot].lastClearMs = nowMs;
    return true;
}

static void DisengageBystanderCops(int pedCount, DWORD nowMs) {
    for (int si = 0; si < MAX_ARRESTS; ++si) {
        ArrestSession& s = g_sessions[si];
        if (!s.active || !IsEntityAlivePed(s.suspectRef)) continue;

        Vec3 susPos = Native_GetEntityCoords(s.suspectRef);
        for (int pi = 0; pi < pedCount; ++pi) {
            const PedSnap& p = g_peds[pi];
            if (!p.isCop || p.inVehicle) continue;
            if (IsEntityInAnySession(p.ref, p.handle)) continue;

            float d2 = DistSq(p.pos, susPos);
            if (d2 > 25.0f * 25.0f) continue;

            bool inCombat = CallBoolEE(N_IS_PED_IN_COMBAT, p.ref, s.suspectRef);
            bool inMelee  = false;
            if (!inCombat && CallBoolE(N_IS_PED_IN_MELEE_COMBAT, p.ref)) {
                EntityRef mt = CallEntityE(N_GET_MELEE_TARGET_FOR_PED, p.ref);
                inMelee = (mt == s.suspectRef) || (d2 <= 4.5f * 4.5f);
            }
            bool hitSus = !inCombat && !inMelee &&
                          Native_HasEntityBeenDamagedByEntity(s.suspectRef, p.ref);

            if (!inCombat && !inMelee && !hitSus) continue;
            if (!CheckAndStampBystanderCooldown(p.handle, nowMs)) continue;

            Native_SetPedKeepTask(p.ref, false);
            Native_ClearPedTasks(p.ref, true);
            Native_TaskStandStill(p.ref, 2500);
            if (s.cuffBeatStartMs != 0 || s.state != STATE_ARRESTING) {
                ClearSuspectWantedAndHostility(s.suspectRef);
            } else {
                CalmSuspectHostility(s.suspectRef);
            }

            LogMsg("[BYSTANDER] Disengaged cop=0x%X from suspect=0x%X (combat=%d melee=%d hit=%d dist=%.1fm)",
                   p.handle, s.suspectHandle,
                   inCombat ? 1 : 0, inMelee ? 1 : 0, hitSus ? 1 : 0, sqrtf(d2));
        }
    }
    for (int mi = 0; mi < MAX_MED_GUARDS; ++mi) {
        MedGuardSession& mg = g_medGuards[mi];
        if (!mg.active || !CallBoolE(N_DOES_ENTITY_EXIST, mg.suspectRef)) continue;
        Vec3 susPos = Native_GetEntityCoords(mg.suspectRef);
        for (int pi = 0; pi < pedCount; ++pi) {
            const PedSnap& p = g_peds[pi];
            if (!p.isCop || p.inVehicle) continue;
            if (IsEntityInAnySession(p.ref, p.handle)) continue;
            float d2 = DistSq(p.pos, susPos);
            if (d2 > 25.0f * 25.0f) continue;
            bool inCombat = CallBoolEE(N_IS_PED_IN_COMBAT, p.ref, mg.suspectRef);
            bool inMelee  = false;
            if (!inCombat && CallBoolE(N_IS_PED_IN_MELEE_COMBAT, p.ref)) {
                EntityRef mt = CallEntityE(N_GET_MELEE_TARGET_FOR_PED, p.ref);
                inMelee = (mt == mg.suspectRef) || (d2 <= 4.5f * 4.5f);
            }
            if (!inCombat && !inMelee) continue;
            if (!CheckAndStampBystanderCooldown(p.handle, nowMs)) continue;
            Native_SetPedKeepTask(p.ref, false);
            Native_ClearPedTasks(p.ref, true);
            Native_TaskStandStill(p.ref, 2500);
            ClearSuspectWantedAndHostility(mg.suspectRef);
            LogMsg("[BYSTANDER] Disengaged cop=0x%X from med-guard target=0x%X (combat=%d melee=%d dist=%.1fm)",
                   p.handle, mg.suspectHandle, inCombat ? 1 : 0, inMelee ? 1 : 0, sqrtf(d2));
        }
    }
}

// ============================================================================
// Verification & Main Script Fiber
// ============================================================================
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

// ============================================================================
// CTaskArrestPed IsLocalPlayer -> HasPedC4A Call-Site Patches
// Allows wanted NPCs (which already have C4A) to enter the native 1-star
// unarmed arrest pipeline without being blocked by local-player-only gates.
// ============================================================================
struct CallSitePatch {
    const char* name;
    uintptr_t   rva;
    uint8_t     origBytes[5];
    bool        applied;
};

static CallSitePatch g_arrestPatches[] = {
    { "CTaskArrestPed::ProcessPreFSM#1", 0x04736A69, {}, false },
    { "CTaskArrestPed::ProcessPreFSM#2", 0x04737E16, {}, false },
    { "CTaskArrestPed::Helper_4738840",  0x0473896E, {}, false },
};

static bool AnyArrestPatchApplied() {
    for (const auto& p : g_arrestPatches) {
        if (p.applied) return true;
    }
    return false;
}

static bool WriteCallRel32Atomic(const char* name, uintptr_t callAddr, const uint8_t bytes5[5]) {
    const uint8_t curOp = *reinterpret_cast<const uint8_t*>(callAddr);
    if (curOp != 0xE8 || bytes5[0] != 0xE8) {
        LogMsg("[PATCH] %s unexpected opcode 0x%02X at 0x%llX", name, curOp, static_cast<unsigned long long>(callAddr));
        return false;
    }
    if ((((callAddr + 1u) ^ (callAddr + 4u)) & ~static_cast<uintptr_t>(63u)) != 0u) {
        LogMsg("[PATCH] %s rel32 crosses 64B cache line at 0x%llX", name, static_cast<unsigned long long>(callAddr));
        return false;
    }
    DWORD oldProt = 0;
    if (!VirtualProtect(reinterpret_cast<LPVOID>(callAddr + 1u), 4u, PAGE_EXECUTE_READWRITE, &oldProt)) {
        LogMsg("[PATCH] VirtualProtect failed at %s (err=%lu)", name, GetLastError());
        return false;
    }
    LONG newRel = 0;
    memcpy(&newRel, bytes5 + 1, sizeof(newRel));
    InterlockedExchange(reinterpret_cast<volatile LONG*>(callAddr + 1u), newRel);
    DWORD tmpProt = 0;
    VirtualProtect(reinterpret_cast<LPVOID>(callAddr + 1u), 4u, oldProt, &tmpProt);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(callAddr), 5);
    return true;
}

static void ApplyArrestIsLocalPlayerPatches() {
    if (!g_buildVerified || !g_gameBase) return;
    if (!g_cfg.patchArrestIsLocalPlayer) {
        LogMsg("[PATCH] patch_arrest_is_local_player=0 — skipping CTaskArrestPed patches");
        return;
    }
    int appliedCount = 0;
    for (auto& p : g_arrestPatches) {
        if (p.applied) { ++appliedCount; continue; }
        uintptr_t addr = g_gameBase + p.rva;
        uint8_t cur[5] = {};
        if (!SafeRead(addr, &cur)) {
            LogMsg("[PATCH] FAILED to read %s at RVA 0x%llX", p.name, static_cast<unsigned long long>(p.rva));
            continue;
        }
        int32_t expectedRel = static_cast<int32_t>(
            static_cast<intptr_t>(RVA_IS_LOCAL_PLAYER) - static_cast<intptr_t>(p.rva + 5));
        int32_t curRel = 0;
        memcpy(&curRel, cur + 1, sizeof(curRel));
        if (cur[0] != 0xE8 || curRel != expectedRel) {
            LogMsg("[PATCH] MISMATCH at %s (RVA 0x%llX): bytes=%02X %02X %02X %02X %02X expectedRel=0x%08X", 
                   p.name, static_cast<unsigned long long>(p.rva),
                   cur[0], cur[1], cur[2], cur[3], cur[4],
                   static_cast<uint32_t>(expectedRel));
            continue;
        }
        int32_t newRel = static_cast<int32_t>(
            static_cast<intptr_t>(RVA_HAS_PED_C4A) - static_cast<intptr_t>(p.rva + 5));
        uint8_t patched[5] = { 0xE8, 0, 0, 0, 0 };
        memcpy(patched + 1, &newRel, sizeof(newRel));

        memcpy(p.origBytes, cur, 5);
        if (!WriteCallRel32Atomic(p.name, addr, patched)) {
            continue;
        }
        p.applied = true;
        ++appliedCount;
        LogMsg("[PATCH] Redirected %s (RVA 0x%llX) IsLocalPlayer -> HasPedC4A (rel32 0x%08X -> 0x%08X)",
               p.name, static_cast<unsigned long long>(p.rva),
               static_cast<uint32_t>(expectedRel), static_cast<uint32_t>(newRel));
    }
    LogMsg("[PATCH] CTaskArrestPed IsLocalPlayer->HasPedC4A active: %d/%zu sites",
           appliedCount, sizeof(g_arrestPatches) / sizeof(g_arrestPatches[0]));
}

static void RestoreArrestIsLocalPlayerPatches() {
    if (!g_gameBase) return;
    for (auto& p : g_arrestPatches) {
        if (!p.applied) continue;
        uintptr_t addr = g_gameBase + p.rva;
        if (WriteCallRel32Atomic(p.name, addr, p.origBytes)) {
            p.applied = false;
            LogMsg("[PATCH] Restored %s (RVA 0x%llX)", p.name, static_cast<unsigned long long>(p.rva));
        }
    }
}

// ============================================================================
// ThreatState Diagnostic & 1-Star Unarmed NPC Clamp Hooks
//   - CIncident::RaiseThreatState (RVA 0x00E4F3F0, 17-byte prologue)
//   - ReportPedThreat             (RVA 0x0156DCF0, 14-byte prologue)
// ============================================================================
using FnRaiseThreatState = uint64_t (*)(void* inc, int newState);
using FnReportPedThreat  = uint64_t (*)(void* suspectPed, int reqState, uint8_t isCop, void* witnessPed, uint8_t forceNoClamp);

static constexpr uint8_t EXPECTED_RAISE_PROLOGUE[17] = {
    0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x89, 0xD7, 0x48, 0x89, 0xCE,
    0x39, 0x91, 0x68, 0xB2, 0x00, 0x00
};
static constexpr uint8_t EXPECTED_REPORT_PROLOGUE[14] = {
    0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x20
};

static FnRaiseThreatState g_origRaiseThreatState = nullptr;
static FnReportPedThreat  g_origReportPedThreat  = nullptr;
static uint8_t*           g_trampRaise           = nullptr;
static uint8_t*           g_trampReport          = nullptr;
static uint8_t            g_savedRaise[17]       = {};
static uint8_t            g_savedReport[14]      = {};
static bool               g_raiseHookInstalled   = false;
static bool               g_reportHookInstalled  = false;
static std::atomic<int>   g_threatHookActive{0};

struct ReportDedupEntry {
    uint32_t susHandle;
    uint32_t callerRva;
    int      reqState;
    DWORD    lastMs;
};
static ReportDedupEntry g_reportDedup[16] = {};
static CRITICAL_SECTION g_reportDedupCs{};
static bool             g_reportDedupCsInit = false;

static bool ShouldLogReportEvent(uint32_t susHandle, uint32_t callerRva, int reqState, DWORD nowMs) {
    if (!g_reportDedupCsInit) return true;
    EnterCriticalSection(&g_reportDedupCs);
    int oldestIdx = 0;
    DWORD oldestAge = 0;
    for (int i = 0; i < 16; ++i) {
        if (g_reportDedup[i].susHandle == susHandle &&
            g_reportDedup[i].callerRva == callerRva &&
            g_reportDedup[i].reqState  == reqState) {
            if (nowMs - g_reportDedup[i].lastMs < 2000) {
                LeaveCriticalSection(&g_reportDedupCs);
                return false;
            }
            g_reportDedup[i].lastMs = nowMs;
            LeaveCriticalSection(&g_reportDedupCs);
            return true;
        }
        DWORD age = nowMs - g_reportDedup[i].lastMs;
        if (g_reportDedup[i].susHandle == 0 || age >= oldestAge) {
            oldestAge = age;
            oldestIdx = i;
            if (g_reportDedup[i].susHandle == 0) break;
        }
    }
    g_reportDedup[oldestIdx] = { susHandle, callerRva, reqState, nowMs };
    LeaveCriticalSection(&g_reportDedupCs);
    return true;
}

static uint64_t Hook_RaiseThreatState(void* inc, int newState) {
    g_threatHookActive.fetch_add(1, std::memory_order_acq_rel);
    int effectiveState = newState;
    if (!g_shutdown.load(std::memory_order_acquire) &&
        !g_missionSuspended.load(std::memory_order_acquire) &&
        inc && reinterpret_cast<uintptr_t>(inc) > 0x10000) {
        uintptr_t incAddr = reinterpret_cast<uintptr_t>(inc);
        uint32_t susHandle = *reinterpret_cast<const uint32_t*>(incAddr + 0x2A78);
        int32_t  oldState  = *reinterpret_cast<const int32_t*>(incAddr + 0xB268);
        int32_t  incWL     = *reinterpret_cast<const int32_t*>(incAddr + 0xB224);

        bool isLocal = (susHandle != 0 && g_fnIsLocalPlayer) ? (g_fnIsLocalPlayer(susHandle) != 0) : false;
        bool isScriptPed = false;
        if (!isLocal && susHandle != 0 && !IsOwnTestArrestHandle(susHandle) && g_gameBase) {
            auto fnResRaw = reinterpret_cast<void* (*)(uint32_t)>(g_gameBase + RVA_RESOLVE_PED_BY_RAW);
            void* susPedObj = fnResRaw(susHandle);
            if (susPedObj) {
                isScriptPed = entity_script_guard::IsBlockedScriptPedDirect(reinterpret_cast<uintptr_t>(susPedObj), g_cfg.filterPop7Peds);
            }
        }
        if (!isLocal && !isScriptPed && susHandle != 0) {
            uint32_t c4aF10 = 0;
            int32_t  c4aWL  = -1;
            void* c4a = g_fnGetECS4A ? g_fnGetECS4A(susHandle) : nullptr;
            if (reinterpret_cast<uintptr_t>(c4a) > 0x10000) {
                c4aF10 = *reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(c4a) + 0x10);
                c4aWL  = *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(c4a) + 0x5F2C);
            }

            bool clamped = false;
            if (g_cfg.clamp1StarNpcThreatState && effectiveState == 3 &&
                incWL <= 1 && c4aWL <= 1 && (c4aF10 & 0x20u) == 0) {
                effectiveState = 2;
                clamped = true;
            }

            if (g_cfg.debugLog && g_logFile && (oldState < newState || clamped)) {
                uintptr_t retAddr   = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
                uintptr_t callerRva = (retAddr >= g_gameBase) ? (retAddr - g_gameBase) : retAddr;
                uintptr_t sub2AB8   = *reinterpret_cast<const uintptr_t*>(incAddr + 0x2AB8);
                uintptr_t subF8 = 0;
                uint8_t   flag87 = 0;
                int       f4c660 = 1;
                if (sub2AB8 > 0x10000) {
                    subF8  = *reinterpret_cast<const uintptr_t*>(sub2AB8 + 0xF8);
                    flag87 = *reinterpret_cast<const uint8_t*>(sub2AB8 + 0x87);
                    if (subF8 != 0 && (flag87 & 0x08u) != 0) f4c660 = 0;
                }
                LogMsg("[HOOK-RAISE] caller=0x%llX inc=%p sus=0x%X state=%d->%d(eff=%d)%s incWL=%d c4aWL=%d f10=0x%08X sub2AB8=0x%llX subF8=0x%llX b87=0x%02X f4c660=%d",
                       static_cast<unsigned long long>(callerRva), inc, susHandle,
                       oldState, newState, effectiveState, clamped ? " [CLAMPED]" : "",
                       incWL, c4aWL, c4aF10,
                       static_cast<unsigned long long>(sub2AB8),
                       static_cast<unsigned long long>(subF8),
                       flag87, f4c660);
            }
        }
    }
    uint64_t ret = g_origRaiseThreatState ? g_origRaiseThreatState(inc, effectiveState) : 0;
    g_threatHookActive.fetch_sub(1, std::memory_order_acq_rel);
    return ret;
}

static uint64_t Hook_ReportPedThreat(void* suspectPed, int reqState, uint8_t isCop, void* witnessPed, uint8_t forceNoClamp) {
    g_threatHookActive.fetch_add(1, std::memory_order_acq_rel);
    if (g_cfg.debugLog && g_logFile &&
        !g_shutdown.load(std::memory_order_acquire) &&
        !g_missionSuspended.load(std::memory_order_acquire) &&
        suspectPed && reinterpret_cast<uintptr_t>(suspectPed) > 0x10000) {
        const uintptr_t susAddr = reinterpret_cast<uintptr_t>(suspectPed);
        const uint32_t susHandle = *reinterpret_cast<const uint32_t*>(susAddr + 0x9C);
        const bool isLocal = (susHandle != 0 && g_fnIsLocalPlayer) ? (g_fnIsLocalPlayer(susHandle) != 0) : false;
        const bool isScriptPed = !IsOwnTestArrestHandle(susHandle) &&
            entity_script_guard::IsBlockedScriptPedDirect(susAddr, g_cfg.filterPop7Peds);
        if (!isLocal && !isScriptPed && susHandle != 0) {
            uintptr_t retAddr = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
            uint32_t callerRva = static_cast<uint32_t>((retAddr >= g_gameBase) ? (retAddr - g_gameBase) : retAddr);
            DWORD nowMs = GetTickCount();
            if (ShouldLogReportEvent(susHandle, callerRva, reqState, nowMs)) {
                uint32_t witHandle = 0;
                if (witnessPed && reinterpret_cast<uintptr_t>(witnessPed) > 0x10000) {
                    witHandle = *reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(witnessPed) + 0x9C);
                }
                uint32_t c4aF10 = 0;
                int32_t  c4aWL  = -1;
                int32_t  cc80   = -1;
                void* c4a = g_fnGetECS4A ? g_fnGetECS4A(susHandle) : nullptr;
                if (reinterpret_cast<uintptr_t>(c4a) > 0x10000) {
                    c4aF10 = *reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(c4a) + 0x10);
                    c4aWL  = *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(c4a) + 0x5F2C);
                    cc80   = *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(c4a) + 0xCC80);
                }
                LogMsg("[HOOK-REPORT] caller=0x%X sus=0x%X req=%d isCop=%u wit=0x%X forceNoClamp=%u | c4aWL=%d cc80=%d f10=0x%08X",
                       callerRva, susHandle, reqState, isCop, witHandle, forceNoClamp,
                       c4aWL, cc80, c4aF10);
            }
        }
    }
    uint64_t ret = g_origReportPedThreat ? g_origReportPedThreat(suspectPed, reqState, isCop, witnessPed, forceNoClamp) : 0;
    g_threatHookActive.fetch_sub(1, std::memory_order_acq_rel);
    return ret;
}

static bool InstallInlineHook(const char* name, uintptr_t rva, const uint8_t* expectedPrologue, size_t stealLen,
                              void* detourFn, uint8_t* savedBytesOut, uint8_t** trampOut, void** origFnOut) {
    uint8_t* target = reinterpret_cast<uint8_t*>(g_gameBase + rva);
    if (memcmp(target, expectedPrologue, stealLen) != 0) {
        LogMsg("[HOOK] Prologue mismatch for %s at RVA 0x%llX — skipping", name, static_cast<unsigned long long>(rva));
        return false;
    }
    uint8_t* tramp = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp) {
        LogMsg("[HOOK] VirtualAlloc failed for %s (%lu)", name, GetLastError());
        return false;
    }
    memcpy(savedBytesOut, target, stealLen);
    memcpy(tramp, savedBytesOut, stealLen);
    uint8_t jmpBack[14] = { 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };
    uint64_t resumeAddr = reinterpret_cast<uint64_t>(target + stealLen);
    memcpy(jmpBack + 6, &resumeAddr, 8);
    memcpy(tramp + stealLen, jmpBack, 14);
    FlushInstructionCache(GetCurrentProcess(), tramp, 64);

    *trampOut = tramp;
    *origFnOut = tramp;

    uint8_t patch[32] = {};
    patch[0] = 0xFF; patch[1] = 0x25;
    uint64_t detourAddr = reinterpret_cast<uint64_t>(detourFn);
    memcpy(patch + 6, &detourAddr, 8);
    for (size_t i = 14; i < stealLen; ++i) patch[i] = 0x90;

    DWORD oldProt = 0;
    if (!VirtualProtect(target, stealLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        LogMsg("[HOOK] VirtualProtect failed for %s (%lu)", name, GetLastError());
        VirtualFree(tramp, 0, MEM_RELEASE);
        *trampOut = nullptr;
        *origFnOut = nullptr;
        return false;
    }
    memcpy(target, patch, stealLen);
    DWORD tmpProt = 0;
    VirtualProtect(target, stealLen, oldProt, &tmpProt);
    FlushInstructionCache(GetCurrentProcess(), target, stealLen);
    LogMsg("[HOOK] Installed %s at RVA 0x%llX (steal=%zu tramp=%p)",
           name, static_cast<unsigned long long>(rva), stealLen, tramp);
    return true;
}

static void InstallThreatStateHooks() {
    if (!g_buildVerified || !g_gameBase) return;
    if (!g_cfg.diagThreatStateHook && !g_cfg.clamp1StarNpcThreatState) {
        LogMsg("[HOOK] diag_threat_state_hook=0 & clamp_1star_npc_threat_state=0 — skipping ThreatState hooks");
        return;
    }
    if (!g_reportDedupCsInit) {
        InitializeCriticalSection(&g_reportDedupCs);
        g_reportDedupCsInit = true;
    }
    if (!g_raiseHookInstalled) {
        void* origFn = nullptr;
        if (InstallInlineHook("CIncident::RaiseThreatState", RVA_RAISE_THREAT_STATE,
                              EXPECTED_RAISE_PROLOGUE, sizeof(EXPECTED_RAISE_PROLOGUE),
                              reinterpret_cast<void*>(&Hook_RaiseThreatState),
                              g_savedRaise, &g_trampRaise, &origFn)) {
            g_origRaiseThreatState = reinterpret_cast<FnRaiseThreatState>(origFn);
            g_raiseHookInstalled = true;
        }
    }
    if (g_cfg.diagThreatStateHook && g_cfg.debugLog && !g_reportHookInstalled) {
        void* origFn = nullptr;
        if (InstallInlineHook("ReportPedThreat", RVA_REPORT_PED_THREAT,
                              EXPECTED_REPORT_PROLOGUE, sizeof(EXPECTED_REPORT_PROLOGUE),
                              reinterpret_cast<void*>(&Hook_ReportPedThreat),
                              g_savedReport, &g_trampReport, &origFn)) {
            g_origReportPedThreat = reinterpret_cast<FnReportPedThreat>(origFn);
            g_reportHookInstalled = true;
        }
    }
}

static void RemoveThreatStateHooks() {
    if (g_raiseHookInstalled && g_gameBase) {
        uint8_t* target = reinterpret_cast<uint8_t*>(g_gameBase + RVA_RAISE_THREAT_STATE);
        DWORD oldProt = 0;
        if (VirtualProtect(target, sizeof(g_savedRaise), PAGE_EXECUTE_READWRITE, &oldProt)) {
            memcpy(target, g_savedRaise, sizeof(g_savedRaise));
            DWORD tmpProt = 0;
            VirtualProtect(target, sizeof(g_savedRaise), oldProt, &tmpProt);
            FlushInstructionCache(GetCurrentProcess(), target, sizeof(g_savedRaise));
        }
        g_raiseHookInstalled = false;
    }
    if (g_reportHookInstalled && g_gameBase) {
        uint8_t* target = reinterpret_cast<uint8_t*>(g_gameBase + RVA_REPORT_PED_THREAT);
        DWORD oldProt = 0;
        if (VirtualProtect(target, sizeof(g_savedReport), PAGE_EXECUTE_READWRITE, &oldProt)) {
            memcpy(target, g_savedReport, sizeof(g_savedReport));
            DWORD tmpProt = 0;
            VirtualProtect(target, sizeof(g_savedReport), oldProt, &tmpProt);
            FlushInstructionCache(GetCurrentProcess(), target, sizeof(g_savedReport));
        }
        g_reportHookInstalled = false;
    }
    for (int i = 0; i < 50 && g_threatHookActive.load(std::memory_order_acquire) > 0; ++i) {
        Sleep(1);
    }
    if (g_threatHookActive.load(std::memory_order_acquire) == 0) {
        if (g_trampRaise)  { VirtualFree(g_trampRaise, 0, MEM_RELEASE);  g_trampRaise = nullptr; }
        if (g_trampReport) { VirtualFree(g_trampReport, 0, MEM_RELEASE); g_trampReport = nullptr; }
        g_origRaiseThreatState = nullptr;
        g_origReportPedThreat  = nullptr;
        if (g_reportDedupCsInit) {
            DeleteCriticalSection(&g_reportDedupCs);
            g_reportDedupCsInit = false;
        }
    }
}

static bool IsGroupInRampageHatedList(uint32_t grp) {
    for (int i = 0; i < g_rampageHatedCount; ++i) {
        if (g_rampageHatedGroups[i] == grp) return true;
    }
    return false;
}

static void EnsureRampageRelGroup(const EntityRef& playerRef, const EntityRef& secondaryRef) {
    const uint32_t wantedHash = Joaat("PEO_TEST_RAMPAGE");
    if (g_rampageRelGroup == 0u) {
        uint32_t created = 0u;
        if (Native_AddRelationshipGroup(wantedHash, &created) && created != 0u) {
            g_rampageRelGroup = created;
        } else {
            g_rampageRelGroup = wantedHash;
        }
    }

    const uint32_t playerRel = CallU32E(N_GET_PED_RELATIONSHIP_GROUP_HASH, playerRef);
    const uint32_t secRel = secondaryRef.valid() ? CallU32E(N_GET_PED_RELATIONSHIP_GROUP_HASH, secondaryRef) : 0u;
    const uint32_t stockPlayer = Joaat("PLAYER");

    // Self & Player groups: Respect (1) in both directions so the NPC NEVER attacks the player.
    Native_SetRelationshipBetweenGroups(1, g_rampageRelGroup, g_rampageRelGroup);
    if (playerRel != 0u && playerRel != g_rampageRelGroup) {
        Native_SetRelationshipBetweenGroups(1, g_rampageRelGroup, playerRel);
        Native_SetRelationshipBetweenGroups(1, playerRel, g_rampageRelGroup);
    }
    if (secRel != 0u && secRel != g_rampageRelGroup && secRel != playerRel) {
        Native_SetRelationshipBetweenGroups(1, g_rampageRelGroup, secRel);
        Native_SetRelationshipBetweenGroups(1, secRel, g_rampageRelGroup);
    }
    if (stockPlayer != g_rampageRelGroup) {
        Native_SetRelationshipBetweenGroups(1, g_rampageRelGroup, stockPlayer);
        Native_SetRelationshipBetweenGroups(1, stockPlayer, g_rampageRelGroup);
    }

    if (!g_rampageStockInit) {
        g_rampageStockInit = true;
        static constexpr uint32_t kStockNonPlayerGroups[] = {
            Joaat("CIVMALE"),
            Joaat("CIVFEMALE"),
            Joaat("COP"),
            Joaat("SECURITY_GUARD"),
            Joaat("PRIVATE_SECURITY"),
            Joaat("ARMY"),
            Joaat("MEDIC"),
            Joaat("FIREMAN"),
            Joaat("DEALER"),
            Joaat("NO_RELATIONSHIP"),
            Joaat("HATES_PLAYER"),
            Joaat("SPECIAL"),
            Joaat("AGGRESSIVE_INVESTIGATE"),
            Joaat("PRISONER"),
            Joaat("BUM"),
            Joaat("GANG_1"),
            Joaat("GANG_2"),
            Joaat("GANG_3"),
            Joaat("GANG_4"),
            Joaat("GANG_5"),
            Joaat("GANG_6"),
            Joaat("GANG_7"),
            Joaat("GANG_8"),
            Joaat("GANG_9"),
            Joaat("GANG_10"),
            Joaat("AMBIENT_GANG_LOST"),
            Joaat("AMBIENT_GANG_MEXICAN"),
            Joaat("AMBIENT_GANG_FAMILY"),
            Joaat("AMBIENT_GANG_BALLAS"),
            Joaat("AMBIENT_GANG_MARABUNTE"),
            Joaat("AMBIENT_GANG_CULT"),
            Joaat("AMBIENT_GANG_SALVA"),
            Joaat("AMBIENT_GANG_WEICHENG"),
            Joaat("AMBIENT_GANG_HILLBILLY"),
        };
        for (uint32_t g : kStockNonPlayerGroups) {
            if (g == 0u || g == g_rampageRelGroup || g == playerRel || g == secRel || g == stockPlayer) continue;
            Native_SetRelationshipBetweenGroups(5, g_rampageRelGroup, g);
            if (g_rampageHatedCount < 64 && !IsGroupInRampageHatedList(g)) {
                g_rampageHatedGroups[g_rampageHatedCount++] = g;
            }
        }
    }
}

static uint64_t PickRandomNearbyAmbientPedModel(const EntityRef& playerRef, const EntityRef& secondaryRef,
                                              uintptr_t playerVt, uint32_t rngSeed) {
    if (!g_buildVerified || !g_fnBuildRef) return 0ULL;
    uintptr_t poolPtr = 0, base = 0, flagsPtr = 0;
    uint32_t  stride = 0, count = 0, mask = 0;
    if (!SafeRead(g_gameBase + RVA_PED_POOL, &poolPtr) || poolPtr <= 0x10000) return 0ULL;
    SafeRead(poolPtr + 0x00, &base);
    SafeRead(poolPtr + 0x08, &stride);
    SafeRead(poolPtr + 0x0C, &count);
    SafeRead(poolPtr + 0x28, &flagsPtr);
    SafeRead(poolPtr + 0x30, &mask);
    if (base <= 0x10000 || stride < 0x100 || count == 0 || count > 4096) return 0ULL;

    uintptr_t playerObj = 0, secondaryObj = 0;
    if (g_fnResolve) {
        if (playerRef.valid()) { EntityRef pr = playerRef; playerObj = reinterpret_cast<uintptr_t>(g_fnResolve(&pr)); }
        if (secondaryRef.valid()) { EntityRef sr = secondaryRef; secondaryObj = reinterpret_cast<uintptr_t>(g_fnResolve(&sr)); }
    }

    uint64_t onFootModels[64] = {};
    int onFootCount = 0;
    uint64_t anyModels[64] = {};
    int anyCount = 0;

    for (uint32_t i = 0; i < count && (onFootCount < 64 || anyCount < 64); ++i) {
        if (flagsPtr > 0x10000 && mask != 0) {
            uint32_t fl = 0;
            if (!SafeRead(flagsPtr + static_cast<uintptr_t>(i) * 4, &fl)) continue;
            if ((fl & mask) != mask) continue;
        }
        uintptr_t pedObj = base + static_cast<uintptr_t>(i) * stride;
        if (playerVt != 0) {
            uintptr_t vt = 0;
            if (!SafeRead(pedObj, &vt) || vt != playerVt) continue;
        } else {
            uint8_t etype = 0;
            if (!SafeRead(pedObj + 0x30, &etype) || etype != 3) continue;
        }
        if (playerObj != 0 && pedObj == playerObj) continue;
        if (secondaryObj != 0 && pedObj == secondaryObj) continue;

        uint32_t handle = 0;
        if (!SafeRead(pedObj + 0x9C, &handle) || handle == 0) continue;
        if (g_fnIsLocalPlayer && g_fnIsLocalPlayer(handle)) continue;
        if (g_fnIsPlayerCompanion && g_fnIsPlayerCompanion(handle)) continue;
        if (IsActiveRampageTestNpc(handle)) continue;

        EntityRef ref{0, 0};
        g_fnBuildRef(reinterpret_cast<void*>(pedObj), &ref, 2);
        if (!ref.valid() || ref == playerRef || (secondaryRef.valid() && ref == secondaryRef)) continue;
        if (!CallBoolE(N_DOES_ENTITY_EXIST, ref) || CallBoolEI(N_IS_PED_DEAD_OR_DYING, ref, 0)) continue;
        if (CallBoolE(N_IS_PED_A_PLAYER, ref)) continue;
        if (IsPedACopFast(handle, ref)) continue;
        if (!CallBoolE(N_IS_PED_HUMAN, ref)) continue;

        const uint64_t model = CallU64E(N_GET_ENTITY_MODEL, ref);
        if (model == 0ULL) continue;
        if (anyCount < 64) anyModels[anyCount++] = model;
        if (!Native_IsPedInAnyVehicle(ref, false) && onFootCount < 64) {
            onFootModels[onFootCount++] = model;
        }
    }

    if (onFootCount > 0) {
        return onFootModels[rngSeed % static_cast<uint32_t>(onFootCount)];
    }
    if (anyCount > 0) {
        return anyModels[rngSeed % static_cast<uint32_t>(anyCount)];
    }
    return 0ULL;
}

static void SyncRampageHateAgainstNearbyPedPool(const EntityRef& playerRef, const EntityRef& secondaryRef,
                                                uintptr_t playerVt) {
    EnsureRampageRelGroup(playerRef, secondaryRef);
    if (!g_buildVerified || !g_fnBuildRef) return;
    uintptr_t poolPtr = 0, base = 0, flagsPtr = 0;
    uint32_t  stride = 0, count = 0, mask = 0;
    if (!SafeRead(g_gameBase + RVA_PED_POOL, &poolPtr) || poolPtr <= 0x10000) return;
    SafeRead(poolPtr + 0x00, &base);
    SafeRead(poolPtr + 0x08, &stride);
    SafeRead(poolPtr + 0x0C, &count);
    SafeRead(poolPtr + 0x28, &flagsPtr);
    SafeRead(poolPtr + 0x30, &mask);
    if (base <= 0x10000 || stride < 0x100 || count == 0 || count > 4096) return;

    uintptr_t playerObj = 0, secondaryObj = 0;
    if (g_fnResolve) {
        if (playerRef.valid()) { EntityRef pr = playerRef; playerObj = reinterpret_cast<uintptr_t>(g_fnResolve(&pr)); }
        if (secondaryRef.valid()) { EntityRef sr = secondaryRef; secondaryObj = reinterpret_cast<uintptr_t>(g_fnResolve(&sr)); }
    }

    const uint32_t playerRel = CallU32E(N_GET_PED_RELATIONSHIP_GROUP_HASH, playerRef);
    const uint32_t secRel = secondaryRef.valid() ? CallU32E(N_GET_PED_RELATIONSHIP_GROUP_HASH, secondaryRef) : 0u;
    const uint32_t stockPlayer = Joaat("PLAYER");

    for (uint32_t i = 0; i < count; ++i) {
        if (flagsPtr > 0x10000 && mask != 0) {
            uint32_t fl = 0;
            if (!SafeRead(flagsPtr + static_cast<uintptr_t>(i) * 4, &fl)) continue;
            if ((fl & mask) != mask) continue;
        }
        uintptr_t pedObj = base + static_cast<uintptr_t>(i) * stride;
        if (playerVt != 0) {
            uintptr_t vt = 0;
            if (!SafeRead(pedObj, &vt) || vt != playerVt) continue;
        } else {
            uint8_t etype = 0;
            if (!SafeRead(pedObj + 0x30, &etype) || etype != 3) continue;
        }
        if (playerObj != 0 && pedObj == playerObj) continue;
        if (secondaryObj != 0 && pedObj == secondaryObj) continue;

        uint32_t handle = 0;
        if (!SafeRead(pedObj + 0x9C, &handle) || handle == 0) continue;
        if (g_fnIsLocalPlayer && g_fnIsLocalPlayer(handle)) continue;
        if (g_fnIsPlayerCompanion && g_fnIsPlayerCompanion(handle)) continue;

        EntityRef ref{0, 0};
        g_fnBuildRef(reinterpret_cast<void*>(pedObj), &ref, 2);
        if (!ref.valid() || ref == playerRef || (secondaryRef.valid() && ref == secondaryRef)) continue;
        if (!CallBoolE(N_DOES_ENTITY_EXIST, ref) || CallBoolEI(N_IS_PED_DEAD_OR_DYING, ref, 0)) continue;

        const uint32_t grp = CallU32E(N_GET_PED_RELATIONSHIP_GROUP_HASH, ref);
        if (grp == 0u || grp == g_rampageRelGroup || grp == playerRel || grp == secRel || grp == stockPlayer) {
            continue;
        }
        if (!IsGroupInRampageHatedList(grp)) {
            Native_SetRelationshipBetweenGroups(5, g_rampageRelGroup, grp);
            if (g_rampageHatedCount < 64) {
                g_rampageHatedGroups[g_rampageHatedCount++] = grp;
            }
        }
    }
}

static constexpr int PCF_NO_CRITICAL_HITS = 209;
static constexpr int32_t RAMPAGE_RAGDOLL_BLOCK_FLAGS = 0x43F;

static void ApplyRampageCombatProfile(const EntityRef& npcRef, uint32_t rifleHash) {
    if (!npcRef.valid()) return;
    if (g_rampageRelGroup != 0u) {
        Native_SetPedRelGroup(npcRef, g_rampageRelGroup);
    }
    Native_SetPedConfigFlag(npcRef, PCF_NO_CRITICAL_HITS, true);
    Native_SetPedHeadshotDamageMultiplier(npcRef, 1.0f);
    Native_DisablePedInjuredOnGroundBehaviour(npcRef);
    Native_SetPedCanRagdoll(npcRef, false);
    Native_SetPedToDisableRagdoll(npcRef, true);
    Native_SetRagdollBlockingFlags(npcRef, RAMPAGE_RAGDOLL_BLOCK_FLAGS);
    // Binary-verified GTA VI v1.0.2.1 eCombatAttributes:
    Native_SetPedCombatAttributes(npcRef, 8, false);   // AlwaysFlee = false
    Native_SetPedCombatAttributes(npcRef, 7, true);    // AlwaysFight = true
    Native_SetPedCombatAttributes(npcRef, 17, true);   // CanChaseTargetOnFoot = true
    Native_SetPedCombatAttributes(npcRef, 23, true);   // CanFightArmedPedsWhenNotArmed = true
    Native_SetPedCombatAttributes(npcRef, 38, true);   // DisableBulletReactions = true
    Native_SetPedCombatAttributes(npcRef, 43, true);   // DisableFleeFromCombat = true
    Native_SetPedCombatAttributes(npcRef, 102, true);  // UseCover = true
    Native_SetPedCombatAttributes(npcRef, 107, true);  // UseInfiniteClips = true
    Native_SetPedFleeAttributes(npcRef, 2, true);      // FLEE_ATTR_NEVER_FLEE = true
    Native_SetPedCombatAbility(npcRef, 2);
    Native_SetPedInfiniteAmmoAll(npcRef, true);
    Native_SetPedInfiniteAmmoClip(npcRef, true);
    Native_SetPedKeepTask(npcRef, true);
    if (rifleHash != 0u && !CallBoolEI(N_IS_PED_ARMED, npcRef, 4)) {
        Native_SetCurrentPedWeapon(npcRef, rifleHash, true);
    }
}

static void TickRampageTestNpcs(const EntityRef& playerRef, const EntityRef& secondaryRef,
                                uintptr_t playerVt, DWORD nowMs) {
    static DWORD s_lastPoolSyncMs = 0;
    for (int i = 0; i < MAX_RAMPAGE_TEST_NPCS; ++i) {
        RampageTestNpc& slot = g_rampageNpcs[i];
        if (!slot.active) continue;
        if (!slot.ref.valid() || !IsEntityAlivePed(slot.ref)) {
            if (g_cfg.debugLog && slot.ref.valid()) {
                LogMsg("[TEST-RAMPAGE-DEAD] npc=0x%X lastHp=%d/%d",
                       slot.handle, Native_GetEntityHealth(slot.ref), Native_GetPedMaxHealth(slot.ref));
            }
            slot = RampageTestNpc{};
            continue;
        }
        if ((nowMs - slot.lastMaintainMs) < 1000u) continue;
        slot.lastMaintainMs = nowMs;
        if (s_lastPoolSyncMs == 0 || (nowMs - s_lastPoolSyncMs) >= 2000u) {
            s_lastPoolSyncMs = nowMs;
            SyncRampageHateAgainstNearbyPedPool(playerRef, secondaryRef, playerVt);
        }
        if (slot.invincible) {
            Native_SetEntityInvincible(slot.ref, true);
        }
        const bool inCombat = CallBoolE(N_IS_PED_IN_COMBAT, slot.ref);
        const bool armed = (slot.weaponHash == 0u) || CallBoolEI(N_IS_PED_ARMED, slot.ref, 4);
        if (!inCombat || !armed) {
            ApplyRampageCombatProfile(slot.ref, slot.weaponHash);
            if (!inCombat) {
                Native_TaskCombatHatedTargets(slot.ref, 120.0f);
            }
        }
        if (g_cfg.debugLog && (slot.lastHpLogMs == 0 || (nowMs - slot.lastHpLogMs) >= 5000u)) {
            slot.lastHpLogMs = nowMs;
            LogMsg("[TEST-RAMPAGE-HP] npc=0x%X hp=%d/%d inv=%d inCombat=%d",
                   slot.handle, Native_GetEntityHealth(slot.ref), Native_GetPedMaxHealth(slot.ref),
                   slot.invincible ? 1 : 0, inCombat ? 1 : 0);
        }
    }
}

static void SpawnRampageCrimeTestNpc(const EntityRef& playerRef, const EntityRef& secondaryRef,
                                     uintptr_t playerVt, const Vec3& playerPos, int pedCount, DWORD nowMs) {
    if (!g_buildVerified || !vh::spawnPed) {
        LogMsg("[TEST-SPAWN] Unavailable (build=%d spawnPed=%d)", g_buildVerified ? 1 : 0, vh::spawnPed ? 1 : 0);
        return;
    }

    for (int i = 0; i < MAX_RAMPAGE_TEST_NPCS; ++i) {
        if (!g_rampageNpcs[i].active || !g_rampageNpcs[i].invincible) continue;
        if (!g_rampageNpcs[i].ref.valid() || !IsEntityAlivePed(g_rampageNpcs[i].ref)) {
            g_rampageNpcs[i] = RampageTestNpc{};
            continue;
        }
        Native_SetEntityInvincible(g_rampageNpcs[i].ref, false);
        g_rampageNpcs[i].invincible = false;
        LogMsg("[TEST-SPAWN] PageDown disabled invincibility on rampage NPC=0x%X (can spawn again)",
               g_rampageNpcs[i].handle);
        if (vh::showNotification) {
            vh::showNotification("PEO Test: rampage NPC invincibility OFF (can spawn again)");
        }
        return;
    }

    Vec3 fwd = Native_GetEntityForwardVector(playerRef);
    float fLen = sqrtf(fwd.x * fwd.x + fwd.y * fwd.y);
    if (fLen < 0.01f) {
        fwd = Vec3{0.0f, 1.0f, 0.0f};
    } else {
        fwd.x /= fLen;
        fwd.y /= fLen;
        fwd.z = 0.0f;
    }
    Vec3 npcPos{ playerPos.x + fwd.x * 4.5f,
                 playerPos.y + fwd.y * 4.5f,
                 playerPos.z };
    float heading = atan2f(-fwd.x, fwd.y);

    static uint32_t s_rng = 0x13579BDFu;
    s_rng = (s_rng * 1664525u + 1013904223u) ^ static_cast<uint32_t>(nowMs);

    uint64_t npcModel = PickRandomNearbyAmbientPedModel(playerRef, secondaryRef, playerVt, s_rng);
    if (npcModel == 0ULL) {
        int candidates[MAX_PEDS];
        int candCount = 0;
        for (int i = 0; i < pedCount && candCount < MAX_PEDS; ++i) {
            if (!g_peds[i].isCop && !g_peds[i].inVehicle) {
                candidates[candCount++] = i;
            }
        }
        if (candCount == 0) {
            for (int i = 0; i < pedCount && candCount < MAX_PEDS; ++i) {
                if (!g_peds[i].isCop) {
                    candidates[candCount++] = i;
                }
            }
        }
        if (candCount > 0) {
            const int chosen = candidates[s_rng % static_cast<uint32_t>(candCount)];
            npcModel = CallU64E(N_GET_ENTITY_MODEL, g_peds[chosen].ref);
        }
    }
    if (npcModel == 0ULL) {
        npcModel = CallU64E(N_GET_ENTITY_MODEL, playerRef);
    }

    alignas(16) float npcPos4[4] = { npcPos.x, npcPos.y, npcPos.z, 0.0f };
    EntityRef npcRef{0, 0};
    int npcRet = vh::spawnPed(npcModel, npcPos4, heading, &npcRef);
    if (!npcRet || !CallBoolE(N_DOES_ENTITY_EXIST, npcRef)) {
        LogMsg("[TEST-SPAWN] Failed (ret=%d model=0x%llX)", npcRet, static_cast<unsigned long long>(npcModel));
        DestroyVirtualAnchor(npcRef);
        return;
    }

    Native_SetEntityVisible(npcRef, true);
    Native_SetEntityAlpha(npcRef, 255, false);
    Native_SetEntityInvincible(npcRef, true);
    Native_SetPedConfigFlag(npcRef, PCF_NO_CRITICAL_HITS, true);
    Native_SetPedHeadshotDamageMultiplier(npcRef, 1.0f);
    Native_DisablePedInjuredOnGroundBehaviour(npcRef);
    Native_SetPedCanRagdoll(npcRef, false);
    Native_SetPedToDisableRagdoll(npcRef, true);
    Native_SetRagdollBlockingFlags(npcRef, RAMPAGE_RAGDOLL_BLOCK_FLAGS);

    const uint32_t rifleHash = kTestAssaultRifles[(s_rng >> 8) % 6u];
    const bool giveOk = GiveWeaponViaVise(npcRef, rifleHash, 240u);

    for (int w = 0; w < 2 && !g_shutdown.load(std::memory_order_acquire); ++w) {
        vh::scriptWait(50);
    }
    if (!IsEntityAlivePed(npcRef)) {
        LogMsg("[TEST-SPAWN] Spawned rampage NPC did not stay alive after wait");
        return;
    }

    Native_SetEntityInvincible(npcRef, true);
    Native_SetCurrentPedWeapon(npcRef, rifleHash, true);

    EnsureRampageRelGroup(playerRef, secondaryRef);
    SyncRampageHateAgainstNearbyPedPool(playerRef, secondaryRef, playerVt);
    ApplyRampageCombatProfile(npcRef, rifleHash);
    Native_TaskCombatHatedTargets(npcRef, 120.0f);

    // Release mission-entity ownership so popType transitions to ambient (discoverable by NpcCrimeReport even with filter_pop7_peds=1).
    Native_SetPedNoLongerNeeded(npcRef);
    Native_SetEntityInvincible(npcRef, true);

    const uint32_t npcHandle = ResolveEntityHandle(npcRef);
    const DWORD stampMs = GetTickCount();
    int storeIdx = -1;
    DWORD oldestMs = MAXDWORD;
    int oldestIdx = 0;
    for (int i = 0; i < MAX_RAMPAGE_TEST_NPCS; ++i) {
        if (!g_rampageNpcs[i].active) {
            storeIdx = i;
            break;
        }
        if (g_rampageNpcs[i].lastMaintainMs < oldestMs) {
            oldestMs = g_rampageNpcs[i].lastMaintainMs;
            oldestIdx = i;
        }
    }
    if (storeIdx < 0) storeIdx = oldestIdx;
    g_rampageNpcs[storeIdx] = RampageTestNpc{};
    g_rampageNpcs[storeIdx].active = true;
    g_rampageNpcs[storeIdx].invincible = true;
    g_rampageNpcs[storeIdx].ref = npcRef;
    g_rampageNpcs[storeIdx].handle = npcHandle;
    g_rampageNpcs[storeIdx].weaponHash = rifleHash;
    g_rampageNpcs[storeIdx].lastMaintainMs = stampMs;
    g_rampageNpcs[storeIdx].lastHpLogMs = stampMs;

    LogMsg("[TEST-SPAWN] PageDown spawned invincible rampage NPC=0x%X model=0x%llX rifle=0x%08X giveOk=%d relGrp=0x%08X",
           npcHandle, static_cast<unsigned long long>(npcModel), rifleHash, giveOk ? 1 : 0, g_rampageRelGroup);
    if (vh::showNotification) {
        vh::showNotification("PEO Test: spawned invincible rampage NPC (PageDown again to cancel)");
    }
}

static bool BindGameAndViceHook() {
    if (!vh::Init()) {
        LogMsg("ERROR: Required ViceHook.dll exports missing");
        return false;
    }
    g_gameBase = vh::getGameBase();
    if (!g_gameBase) {
        g_gameBase = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    }
    g_buildVerified = VerifyGameBuild(g_gameBase);
    if (g_buildVerified) {
        g_fnResolve         = reinterpret_cast<FnResolveEntity>(g_gameBase + RVA_RESOLVE_ENTITY);
        g_fnBuildRef        = reinterpret_cast<FnBuildEntityRef>(g_gameBase + RVA_BUILD_ENTITY_REF);
        g_fnGetLawComp      = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_PED_LAW_COMP);
        g_fnGetCuffComp     = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_CUFF_COMP);
        g_fnGetPedFlagsComp = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_PED_FLAGS_COMP);
        g_fnGetPedBBComp    = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_PED_BB_COMP);
        g_fnSetBBBool       = reinterpret_cast<FnSetBBBool>(g_gameBase + RVA_SET_BB_BOOL);
        g_fnClearBBKey      = reinterpret_cast<FnClearBBKey>(g_gameBase + RVA_CLEAR_BB_KEY);
        g_fnIsPedACop       = reinterpret_cast<FnIsPedACopEng>(g_gameBase + RVA_IS_PED_A_COP);
        g_fnIsLocalPlayer   = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_IS_LOCAL_PLAYER);
        g_fnIsPlayerCompanion = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_IS_PLAYER_COMPANION);
        g_fnHasC4A          = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_HAS_PED_C4A);
        g_fnGetC4A          = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_PED_C4A);
        g_fnHasC40          = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_HAS_PED_C40);
        g_fnAttachC4A       = reinterpret_cast<FnAttachPedComp>(g_gameBase + RVA_ATTACH_PED_C4A);
        g_fnAttachC40       = reinterpret_cast<FnAttachPedComp>(g_gameBase + RVA_ATTACH_PED_C40);
        g_fnClearWanted     = reinterpret_cast<FnClearWanted>(g_gameBase + RVA_CLEAR_WANTED);
        g_fnVehSpatialQuery = reinterpret_cast<FnVehSpatialQuery>(g_gameBase + RVA_VEH_SPATIAL_QUERY);
        g_fnVehResolveEntry = reinterpret_cast<FnVehResolveEntry>(g_gameBase + RVA_VEH_RESOLVE_ENTRY);
        g_fnResolveVeh      = reinterpret_cast<FnResolveEntity>(g_gameBase + RVA_RESOLVE_VEHICLE);
        g_fnIsPoliceVeh          = reinterpret_cast<FnIsPoliceVeh>(g_gameBase + RVA_IS_POLICE_VEH);
        g_fnBuildVehRef          = reinterpret_cast<FnBuildVehRef>(g_gameBase + RVA_BUILD_VEH_REF);
        g_fnLockMutex            = reinterpret_cast<FnMutexOp>(g_gameBase + RVA_LOCK_MUTEX);
        g_fnUnlockMutex          = reinterpret_cast<FnMutexOp>(g_gameBase + RVA_UNLOCK_MUTEX);
        g_fnTaskPoolCommit       = reinterpret_cast<FnTaskPoolCommit>(g_gameBase + RVA_TASK_POOL_COMMIT);
        g_fnCtorPairedArrest     = reinterpret_cast<FnCtorPairedArrest>(g_gameBase + RVA_CTOR_TASK_PAIRED_ARREST);
        g_fnSetGrappleAllow      = reinterpret_cast<FnSetGrappleAllow>(g_gameBase + RVA_SET_GRAPPLE_ALLOW);
        g_fnGivePedTask          = reinterpret_cast<FnGivePedTask>(g_gameBase + RVA_GIVE_PED_TASK);
        g_fnHasRagdollComp       = reinterpret_cast<FnHasRagdollComp>(g_gameBase + RVA_HAS_RAGDOLL_COMP);
        g_fnPostEvent127Forced   = reinterpret_cast<FnPostEvent127Forced>(g_gameBase + RVA_POST_EVENT_127_FORCED);
        g_fnGetECS4A             = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_ECS_4A);
        g_fnCheckC4ACC84         = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_CHECK_C4A_CC84);
        g_fnCanArrestPre         = reinterpret_cast<FnCanArrestPre>(g_gameBase + RVA_CAN_ARREST_PRE);
        g_fnCanArrestTarget      = reinterpret_cast<FnCanArrestTarget>(g_gameBase + RVA_CAN_ARREST_TARGET);
        g_fnCopCanArrest         = reinterpret_cast<FnCopCanArrest>(g_gameBase + RVA_COP_CAN_ARREST);
        g_fnGetLawOrder          = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_PED_LAW_ORDER);
        g_fnGetLawSquad          = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_LAW_SQUAD);
        g_fnGetLawIncident       = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_LAW_INCIDENT);
        g_fnThreshold            = reinterpret_cast<FnWantedThreshold>(g_gameBase + RVA_WANTED_THRESHOLD);
        g_fnCrimeDescHash        = reinterpret_cast<FnResolveCrimeHash>(g_gameBase + RVA_CRIME_DESC_HASH);
        g_fnReportInit           = reinterpret_cast<FnCrimeReportInit>(g_gameBase + RVA_CRIME_REPORT_INIT);
        g_fnReportSetup          = reinterpret_cast<FnCrimeReportSetup>(g_gameBase + RVA_CRIME_REPORT_SETUP);
        g_fnCapturePedDesc       = reinterpret_cast<FnCapturePedDesc>(g_gameBase + RVA_CAPTURE_PED_DESC);
        g_fnCaptureVehDesc       = reinterpret_cast<FnCaptureVehDesc>(g_gameBase + RVA_CAPTURE_VEH_DESC);
        g_fnReportFin            = reinterpret_cast<FnCrimeReportFin>(g_gameBase + RVA_CRIME_REPORT_FIN);
        g_fnReportCrime          = reinterpret_cast<FnLawReportCrime>(g_gameBase + RVA_LAW_REPORT_CRIME);
        g_fnGetPedInjuryComp     = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_PED_INJURY_COMP);
        g_fnFindIncById          = reinterpret_cast<FnFindIncById>(g_gameBase + RVA_FIND_INCIDENT_BY_ID);
        const bool initMission = g_cfg.missionGuardEnabled &&
            (mission_guard::ReadMissionFlag(g_gameBase) || mission_guard::ReadPedSwapActive(g_gameBase));
        g_missionSuspended.store(initMission, std::memory_order_release);
        if (!initMission) {
            ApplyArrestIsLocalPlayerPatches();
        } else {
            LogMsg("[INIT] Mission/PedSwap flag already active — deferring CTaskArrestPed patches until MissionGuard resumes");
        }
        InstallThreatStateHooks();
    } else {
        LogMsg("WARNING: Unsupported game PE build — mod idle");
    }
    return true;
}

static void AbortAllSessions(const char* reason);

static void ReloadRuntimeConfig() {
    auto rdInt = [](const char* key, int defVal) -> int {
        return GetPrivateProfileIntA("Settings", key, defVal, g_iniPath);
    };
    auto rdFloat = [](const char* key, float defVal) -> float {
        char buf[64] = {}, defBuf[64] = {};
        snprintf(defBuf, sizeof(defBuf), "%.2f", defVal);
        GetPrivateProfileStringA("Settings", key, defBuf, buf, sizeof(buf), g_iniPath);
        char* end = nullptr;
        float v = strtof(buf, &end);
        return (end != buf && std::isfinite(v)) ? v : defVal;
    };

    const bool oldEnabled = g_cfg.enabled;
    g_cfg.enabled                = rdInt("enabled", g_cfg.enabled ? 1 : 0) != 0;
    g_cfg.maxConcurrentArrests   = rdInt("max_concurrent_arrests", g_cfg.maxConcurrentArrests);
    g_cfg.ignoreWhenPlayerWanted = rdInt("ignore_when_player_wanted", g_cfg.ignoreWhenPlayerWanted ? 1 : 0) != 0;
    g_cfg.copDetectRadius        = rdFloat("cop_detect_radius", g_cfg.copDetectRadius);
    g_cfg.standoffConfirmMs      = rdInt("standoff_confirm_ms", g_cfg.standoffConfirmMs);
    g_cfg.nativeNonLethalForce   = rdInt("native_nonlethal_force", g_cfg.nativeNonLethalForce ? 1 : 0) != 0;
    g_cfg.callBackupVehicle      = rdInt("call_backup_vehicle", g_cfg.callBackupVehicle ? 1 : 0) != 0;
    g_cfg.searchCruiserRadius    = rdFloat("search_cruiser_radius", g_cfg.searchCruiserRadius);
    g_cfg.backupDriveSpeed       = rdFloat("backup_drive_speed", g_cfg.backupDriveSpeed);
    g_cfg.departDriveSpeed       = rdFloat("depart_drive_speed", g_cfg.departDriveSpeed);
    g_cfg.missionGuardEnabled    = rdInt("mission_guard_enabled", g_cfg.missionGuardEnabled ? 1 : 0) != 0;
    g_cfg.missionGuardResumeDelayMs = rdInt("mission_guard_resume_delay_ms", g_cfg.missionGuardResumeDelayMs);
    g_cfg.filterPop7Peds         = rdInt("filter_pop7_peds", g_cfg.filterPop7Peds ? 1 : 0) != 0;
    g_cfg.testSpawnKeyEnabled    = rdInt("test_spawn_key_enabled", g_cfg.testSpawnKeyEnabled ? 1 : 0) != 0;
    const bool newDebugLog       = rdInt("debug_log", g_cfg.debugLog ? 1 : 0) != 0;

    if (g_cfg.maxConcurrentArrests < 1) g_cfg.maxConcurrentArrests = 1;
    if (g_cfg.maxConcurrentArrests > 4) g_cfg.maxConcurrentArrests = 4;
    if (g_cfg.copDetectRadius < 1.5f)   g_cfg.copDetectRadius = 1.5f;
    if (g_cfg.standoffConfirmMs < 500)  g_cfg.standoffConfirmMs = 500;
    if (g_cfg.searchCruiserRadius < 15.0f) g_cfg.searchCruiserRadius = 15.0f;
    if (g_cfg.backupDriveSpeed < 6.0f)  g_cfg.backupDriveSpeed = 6.0f;
    if (g_cfg.departDriveSpeed < 6.0f)  g_cfg.departDriveSpeed = 6.0f;
    if (g_cfg.missionGuardResumeDelayMs < 0) g_cfg.missionGuardResumeDelayMs = 0;
    if (g_cfg.missionGuardResumeDelayMs > 10000) g_cfg.missionGuardResumeDelayMs = 10000;
    g_missionGuard.enabled = g_cfg.missionGuardEnabled;
    g_missionGuard.resumeDelayMs = static_cast<DWORD>(g_cfg.missionGuardResumeDelayMs);

    if (g_logCsInit) EnterCriticalSection(&g_logCs);
    if (newDebugLog && !g_logFile && g_logPath[0]) {
        g_logFile = fopen(g_logPath, "a");
    } else if (!newDebugLog && g_logFile) {
        fflush(g_logFile);
        fclose(g_logFile);
        g_logFile = nullptr;
    }
    g_cfg.debugLog = newDebugLog;
    if (g_logCsInit) LeaveCriticalSection(&g_logCs);

    if (oldEnabled && !g_cfg.enabled) {
        AbortAllSessions("settings_disabled");
    }
    LogMsg("[SETTINGS] Hot-reloaded ArrestNPC.ini (enabled=%d maxArrests=%d pop7=%d guard=%d debugLog=%d)",
           g_cfg.enabled ? 1 : 0, g_cfg.maxConcurrentArrests, g_cfg.filterPop7Peds ? 1 : 0,
           g_cfg.missionGuardEnabled ? 1 : 0, g_cfg.debugLog ? 1 : 0);
}

static void ScriptMain() {
    LogMsg("ScriptMain v2.0.4 (ArrestNPC) started. enabled=%d maxArrests=%d detectR=%.1f "
           "standoffMs=%d timeoutMs=%d searchCarR=%.1f backup=%d nativeAnim=%d animCapMs=%d pairWaitMs=%d startDist=%.2f allowClose=%d animHash=0x%08X spawnPed=%d testKey=%d(0x%02X) testNativeReport=%d filterPop7=%d",
           g_cfg.enabled ? 1 : 0, g_cfg.maxConcurrentArrests, g_cfg.copDetectRadius,
           g_cfg.standoffConfirmMs, g_cfg.arrestTimeoutMs, g_cfg.searchCruiserRadius,
           g_cfg.callBackupVehicle ? 1 : 0, g_cfg.useNativeArrestAnim ? 1 : 0,
           g_cfg.nativeArrestAnimCapMs, g_cfg.nativeArrestPairWaitMs, g_cfg.nativeArrestStartDist,
           g_cfg.allowCloseArrestFallback ? 1 : 0, g_cfg.nativeArrestHash,
           vh::spawnPed ? 1 : 0, g_cfg.testSpawnKeyEnabled ? 1 : 0, g_cfg.testSpawnKeyVk,
           g_cfg.testSpawnUseNativeReportCrime ? 1 : 0, g_cfg.filterPop7Peds ? 1 : 0);
    LogMsg("[NATIVE-NONLETHAL] nativeNonLethal=%d nativeTaskArrest=%d handToEscort=%d nonLethalR=%.0f",
           g_cfg.nativeNonLethalForce ? 1 : 0,
           g_cfg.nativeTaskArrestMode ? 1 : 0,
           g_cfg.nativeArrestHandToEscort ? 1 : 0,
           g_cfg.nativeNonLethalRadius);
    LogMsg("[ARREST-GRAPPLE] susGrapple=%d unblockSus=%d patchArrestC4A=%d diagThreatHook=%d clamp1Star=%d",
           g_cfg.grappleAllowSuspect ? 1 : 0, g_cfg.unblockSuspectForGrapple ? 1 : 0,
           g_cfg.patchArrestIsLocalPlayer ? 1 : 0,
           g_cfg.diagThreatStateHook ? 1 : 0,
           g_cfg.clamp1StarNpcThreatState ? 1 : 0);
    LogMsg("[MISSION-GUARD] enabled=%d resumeDelayMs=%d flag=%d",
           g_cfg.missionGuardEnabled ? 1 : 0, g_cfg.missionGuardResumeDelayMs,
           (g_buildVerified && mission_guard::ReadMissionFlag(g_gameBase)) ? 1 : 0);

    ArrestCoord::Init();
    const DWORD myPid = GetCurrentProcessId();

    while (!g_shutdown.load(std::memory_order_acquire)) {
        vh::scriptWait(100);

        static uint32_t s_peoSettingsSeq = 0;
        if (PeoSettingsCoord::PollModuleChanged(PeoSettingsCoord::MOD_ARREST_NPC, s_peoSettingsSeq)) {
            ReloadRuntimeConfig();
        }

        if (!g_cfg.enabled || !g_buildVerified) {
            vh::scriptWait(250);
            continue;
        }

        // Shared mission gate: while SET_MISSION_FLAG is active, stop all ArrestNPC
        // scanning/coordination and cleanly abort any active arrest session.
        {
            const DWORD guardNow = GetTickCount();
            fast_mem::BeginTick(guardNow);
            bool cutscenePlaying = false;
            {
                vh::nativeInit(mission_guard::HASH_IS_CUTSCENE_PLAYING);
                uint64_t* r = vh::nativeCall();
                cutscenePlaying = r && ((r[0] & 0xFF) != 0);
            }
            const mission_guard::Transition mt = g_missionGuard.Update(g_gameBase, guardNow, cutscenePlaying);
            static DWORD s_lastPatchRetryMs = 0;
            if (mt == mission_guard::kEntered) {
                LogMsg("[MISSION-GUARD] SUSPEND mission=%d pedSwap=%d cutscene=%d — restoring patches & aborting active arrest sessions; ArrestNPC off",
                       g_missionGuard.lastMissionFlag ? 1 : 0,
                       g_missionGuard.lastPedSwap ? 1 : 0,
                       g_missionGuard.lastCutscene ? 1 : 0);
                g_missionSuspended.store(true, std::memory_order_release);
                RestoreArrestIsLocalPlayerPatches();
                s_lastPatchRetryMs = guardNow;
                AbortAllSessions("mission_guard");
                ResetMissionTransientState();
            } else if (mt == mission_guard::kExited) {
                LogMsg("[MISSION-GUARD] RESUME flag=0 — reinstalling patches & resuming fresh");
                g_missionSuspended.store(false, std::memory_order_release);
                ApplyArrestIsLocalPlayerPatches();
                ResetMissionTransientState();
            }
            if (g_missionGuard.IsSuspended()) {
                if (AnyArrestPatchApplied() && (guardNow - s_lastPatchRetryMs) >= 1000u) {
                    s_lastPatchRetryMs = guardNow;
                    RestoreArrestIsLocalPlayerPatches();
                }
                if (ActiveSessionCount() > 0) AbortAllSessions("mission_guard");
                vh::scriptWait(100);
                continue;
            }
            // Handle edge where mission cleared between DllMain and the first ScriptMain tick.
            if (g_missionSuspended.load(std::memory_order_acquire)) {
                g_missionSuspended.store(false, std::memory_order_release);
                ApplyArrestIsLocalPlayerPatches();
            }
        }

        EntityRef playerRef = CallEntity0(N_PLAYER_PED_ID);
        if (!playerRef.valid() || !CallBoolE(N_DOES_ENTITY_EXIST, playerRef)) {
            AbortAllSessions("no_player");
            continue;
        }

        DWORD nowMs = GetTickCount();
        Vec3 playerPos = Native_GetEntityCoords(playerRef);

        int playerWL = CallIntE(N_GET_PLAYER_WANTED_LEVEL, playerRef);
        bool ignoreWanted = (g_cfg.ignoreWhenPlayerWanted && playerWL > 0);
        int activeSess = ActiveSessionCount();
        int pedCount = 0;

        if (activeSess > 0 || !ignoreWanted) {
            uintptr_t playerObj = g_fnResolve ? g_fnResolve(&playerRef) : 0;
            uintptr_t playerVt = 0;
            if (playerObj > 0x10000) {
                SafeRead(playerObj, &playerVt);
            }
            EntityRef secondaryRef = CallEntity0(N_SECONDARY_PLAYER_PED);
            bool hasRampage = false;
            for (int ri = 0; ri < MAX_RAMPAGE_TEST_NPCS; ++ri) {
                if (g_rampageNpcs[ri].active) { hasRampage = true; break; }
            }
            const bool forceResolveCops = (activeSess > 0) || (g_copStyleCount > 0) || hasRampage;
            pedCount = ScanPeds(playerRef, secondaryRef, playerVt, nowMs, forceResolveCops);

            if (g_cfg.testSpawnKeyEnabled && g_cfg.testSpawnKeyVk > 0) {
                static bool s_testKeyWasDown = false;
                static DWORD s_lastTestSpawnMs = 0;
                HWND fg = GetForegroundWindow();
                DWORD fgPid = 0;
                if (fg) GetWindowThreadProcessId(fg, &fgPid);
                bool keyDown = (fgPid == myPid) &&
                               ((GetAsyncKeyState(g_cfg.testSpawnKeyVk) & 0x8000) != 0);
                if (keyDown && !s_testKeyWasDown && (nowMs - s_lastTestSpawnMs) >= 2500u) {
                    s_lastTestSpawnMs = nowMs;
                    SpawnRampageCrimeTestNpc(playerRef, secondaryRef, playerVt, playerPos, pedCount, nowMs);
                    pedCount = ScanPeds(playerRef, secondaryRef, playerVt, GetTickCount(), true);
                    nowMs = GetTickCount();
                }
                s_testKeyWasDown = keyDown;
            }
            if (pedCount > 0) {
                TickRampageTestNpcs(playerRef, secondaryRef, playerVt, nowMs);
            }
        }

        if (g_cfg.debugLog && g_logFile && pedCount > 0 && g_fnGetECS4A && g_fnCheckC4ACC84 &&
            g_fnCanArrestPre && g_fnCanArrestTarget && g_fnCopCanArrest) {
            static DWORD s_lastDiagMs = 0;
            if (nowMs - s_lastDiagMs >= 1500) {
                bool loggedAny = false;
                for (int i = 0; i < pedCount; ++i) {
                    const PedSnap& s = g_peds[i];
                    if (s.isCop || !s.hasWantedOrIncident || s.obj <= 0x10000) continue;
                    void* c4a = g_fnGetECS4A(s.handle);
                    uint32_t f10 = 0, cc84 = 0;
                    int32_t  wl = -1;
                    uint8_t  cc8c = 0;
                    if (reinterpret_cast<uintptr_t>(c4a) > 0x10000) {
                        uintptr_t base = reinterpret_cast<uintptr_t>(c4a);
                        SafeRead(base + 0x10, &f10);
                        SafeRead(base + 0xCC80, &wl);
                        SafeRead(base + 0xCC84, &cc84);
                        SafeRead(base + 0xCC8C, &cc8c);
                    }
                    uint8_t chk84 = g_fnCheckC4ACC84(s.handle);
                    uint8_t pre0  = g_fnCanArrestPre(reinterpret_cast<void*>(s.obj), 0);
                    uint8_t pre1  = g_fnCanArrestPre(reinterpret_cast<void*>(s.obj), 1);

                    int bestCop = -1;
                    float bestD2 = 45.0f * 45.0f;
                    for (int j = 0; j < pedCount; ++j) {
                        const PedSnap& c = g_peds[j];
                        if (!c.isCop || c.obj <= 0x10000) continue;
                        float d2 = DistSq(s.pos, c.pos);
                        if (d2 < bestD2) {
                            bestD2 = d2;
                            bestCop = j;
                        }
                    }
                    if (bestCop >= 0) {
                        const PedSnap& c = g_peds[bestCop];
                        uint8_t copAllow = g_fnCopCanArrest(reinterpret_cast<void*>(c.obj), s.handle);
                        uint8_t canArr   = g_fnCanArrestTarget(reinterpret_cast<void*>(c.obj), reinterpret_cast<void*>(s.obj));
                        bool cbt = CallBoolE(N_IS_PED_IN_COMBAT, c.ref);
                        LogMsg("[DIAG-ARREST] sus=0x%X inVeh=%d gun=%d | C4A=%p f10=0x%08X wl=%d cc84=0x%08X cc8c=0x%02X | chk84=%u pre0=%u pre1=%u | cop=0x%X d=%.1fm veh=%d cbt=%d sht=%d copAllow=%u canArr=%u",
                               s.handle, s.inVehicle ? 1 : 0, s.isArmedGun ? 1 : 0,
                               c4a, f10, wl, cc84, cc8c,
                               chk84, pre0, pre1,
                               c.handle, sqrtf(bestD2), c.inVehicle ? 1 : 0, cbt ? 1 : 0, c.isShooting ? 1 : 0,
                               copAllow, canArr);
                    } else {
                        LogMsg("[DIAG-ARREST] sus=0x%X inVeh=%d gun=%d | C4A=%p f10=0x%08X wl=%d cc84=0x%08X cc8c=0x%02X | chk84=%u pre0=%u pre1=%u | cop=NONE",
                               s.handle, s.inVehicle ? 1 : 0, s.isArmedGun ? 1 : 0,
                               c4a, f10, wl, cc84, cc8c,
                               chk84, pre0, pre1);
                    }
                    loggedAny = true;
                }
                if (loggedAny) s_lastDiagMs = nowMs;
            }
        }

        TickSessions(playerRef, playerPos, pedCount, nowMs);
        TickMedGuards(playerPos, pedCount, nowMs);

        if (pedCount > 0 && g_cfg.nativeNonLethalForce) {
            MaintainNativeNonLethalForce(pedCount, ignoreWanted, nowMs);
        } else if (ignoreWanted && g_copStyleCount > 0) {
            PruneCopCombatStyles(pedCount, false, true, nowMs);
        }
        if (pedCount > 0 && !ignoreWanted && g_cfg.nativeTaskArrestMode) {
            TickNativeTaskArrest(pedCount, nowMs);
            if (g_cfg.nativeArrestHandToEscort) {
                TryStartEscortForNativelyCuffed(pedCount, nowMs);
            }
        }

        if (pedCount > 0 && !ignoreWanted) {
            if (TryStartNewMedGuard(pedCount, nowMs)) {
                DisengageBystanderCops(pedCount, nowMs);
            }
        }

        activeSess = ActiveSessionCount();
        if (pedCount > 0 && activeSess > 0) {
            DisengageBystanderCops(pedCount, nowMs);
        }
        if (pedCount > 0 && !ignoreWanted) {
            if (TryStartNewArrest(pedCount, nowMs)) {
                DisengageBystanderCops(pedCount, nowMs);
            }
        }
    }

    ClearAllNonLethalOverrides();
    AbortAllSessions("script_exit");
    ArrestCoord::Shutdown(true);
    LogMsg("ScriptMain exiting cleanly");
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*lpReserved*/) {
    switch (reason) {
    case DLL_PROCESS_ATTACH:
        DisableThreadLibraryCalls(hModule);
        InitializeCriticalSection(&g_logCs);
        g_logCsInit = true;
        g_hModule = hModule;
        InitPathsAndConfig();
        LogMsg("=== ArrestNPC v2.0.5 loaded ===");
        LogMsg("INI: %s | LOG: %s", g_iniPath, g_logPath);
        if (BindGameAndViceHook()) {
            vh::scriptRegister(hModule, ScriptMain);
            LogMsg("Registered script fiber with ViceHook successfully");
        }
        break;

    case DLL_PROCESS_DETACH:
        g_shutdown.store(true, std::memory_order_release);
        if (vh::scriptUnregister) {
            vh::scriptUnregister(hModule);
        }
        RemoveThreatStateHooks();
        RestoreArrestIsLocalPlayerPatches();
        PeoSettingsCoord::Shutdown();
        if (g_logFile) {
            LogMsg("=== ArrestNPC v2.0.5 unloaded ===");
            if (g_logCsInit) EnterCriticalSection(&g_logCs);
            if (g_logFile) {
                fclose(g_logFile);
                g_logFile = nullptr;
            }
            if (g_logCsInit) LeaveCriticalSection(&g_logCs);
        }
        if (g_logCsInit) {
            DeleteCriticalSection(&g_logCs);
            g_logCsInit = false;
        }
        break;
    }
    return TRUE;
}
