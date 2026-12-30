// ============================================================================
// PEO_Settings.asi — Native VISE 1.2.1 Settings Page Plugin for PEO
//
// Registers a top-level native GTA VI Settings Page
// ("警察生态优化" / "PoliceEcologyOptimize") with 6 tabs and 81 curated
// player-facing settings covering all 5 PEO modules:
//   Tab 0: 常规 / General       (cross-INI guards, audio, master log, hotkeys)
//   Tab 1: 目击报警 / Crime Report (NpcCrimeReport.ini)
//   Tab 2: 警察 AI / Police AI     (PoliceAiFix.ini)
//   Tab 3: 逮捕押送 / Arrest       (ArrestNPC.ini)
//   Tab 4: 追逐增援 / Pursuit      (PursuitDispatch.ini)
//   Tab 5: 911 呼叫 / 911 Call     (callVCPD.ini)
//
// Architecture:
//   - Event-driven sleeper worker thread (0% CPU while page is closed;
//     100ms active poll even while the game is paused).
//   - Byte-safe batched INI read/write preserving UTF-8 BOM, comments, and
//     line endings.
//   - Publishes per-module version bumps via PeoSettingsCoord schema v2.
//   - Supports native VISE "Restore Defaults" via int_default / float_default.
// ============================================================================

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstddef>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <atomic>

#include <vise.h>
#include <vise/game_ui.hpp>
#include "../common/GameLanguage.h"
#include "../common/PeoSettingsCoord.h"

// ============================================================================
// VISE 1.2.1 Native Settings Pages C ABI (verified against vise_core.dll 1.2.1)
// ============================================================================
struct ViseSettingsRowDescV1 {
    uint32_t           size;          // +0x00: 0x50
    uint32_t           kind;          // +0x04: 0=bool, 1=int, 2=float, 3=choice, 4=action
    const char*        label;         // +0x08: UTF-8 row label
    const char*        description;   // +0x10: UTF-8 description text
    int32_t            int_value;     // +0x18: initial bool (0/1) or int/choice value
    int32_t            int_min;       // +0x1C
    int32_t            int_max;       // +0x20
    int32_t            int_step;      // +0x24
    int32_t            int_default;   // +0x28: default bool/int/choice (Restore Defaults)
    float              float_value;   // +0x2C
    float              float_min;     // +0x30
    float              float_max;     // +0x34
    float              float_step;    // +0x38
    float              float_default; // +0x3C: default float (Restore Defaults)
    const char* const* choices;       // +0x40
    uint32_t           choice_count;  // +0x48
    uint32_t           reserved;      // +0x4C: MUST be 0
};
static_assert(sizeof(ViseSettingsRowDescV1) == 0x50, "ViseSettingsRowDescV1 must be 0x50 bytes");
static_assert(offsetof(ViseSettingsRowDescV1, kind) == 0x04, "kind offset");
static_assert(offsetof(ViseSettingsRowDescV1, label) == 0x08, "label offset");
static_assert(offsetof(ViseSettingsRowDescV1, description) == 0x10, "description offset");
static_assert(offsetof(ViseSettingsRowDescV1, int_value) == 0x18, "int_value offset");
static_assert(offsetof(ViseSettingsRowDescV1, int_default) == 0x28, "int_default offset");
static_assert(offsetof(ViseSettingsRowDescV1, float_default) == 0x3C, "float_default offset");
static_assert(offsetof(ViseSettingsRowDescV1, choices) == 0x40, "choices offset");
static_assert(offsetof(ViseSettingsRowDescV1, choice_count) == 0x48, "choice_count offset");
static_assert(offsetof(ViseSettingsRowDescV1, reserved) == 0x4C, "reserved offset");

static constexpr uint32_t VISE_GAMEUI_API_121_SIZE = 0x3B8u;

struct ViseGameUiApi121 {
    vise_gameui_api_v1 base; // 0x000..0x317 (ends with glyph_atlas at 0x310)
    vise_status_t (VISE_CALL* settings_page_add)(void* ctx, const char* title, uint32_t* out_page_id);
    vise_status_t (VISE_CALL* settings_page_remove)(void* ctx, uint32_t page_id);
    vise_status_t (VISE_CALL* settings_page_tab_add)(void* ctx, uint32_t page_id, const char* name, uint32_t* out_tab_id);
    vise_status_t (VISE_CALL* settings_page_group_add)(void* ctx, uint32_t tab_id, const char* name, uint32_t* out_group_id);
    vise_status_t (VISE_CALL* settings_page_row_add)(void* ctx, uint32_t group_id, const ViseSettingsRowDescV1* desc, uint32_t* out_row_id);
    vise_status_t (VISE_CALL* settings_page_row_set_int)(void* ctx, uint32_t row_id, int32_t value);
    void*              reserved_348;
    void*              reserved_350;
    vise_status_t (VISE_CALL* settings_page_row_poll)(void* ctx, uint32_t row_id, int32_t* out_int, float* out_float, int32_t* out_changed);
    vise_status_t (VISE_CALL* settings_page_open)(void* ctx, uint32_t page_id);
    vise_status_t (VISE_CALL* settings_page_is_open)(void* ctx, uint32_t page_id, int32_t* out_is_open);
    uint8_t            tail_pad[0x3B8 - 0x370];
};
static_assert(sizeof(ViseGameUiApi121) == VISE_GAMEUI_API_121_SIZE, "ViseGameUiApi121 must be 0x3B8 bytes");
static_assert(offsetof(ViseGameUiApi121, settings_page_add) == 0x318, "settings_page_add offset");
static_assert(offsetof(ViseGameUiApi121, settings_page_remove) == 0x320, "settings_page_remove offset");
static_assert(offsetof(ViseGameUiApi121, settings_page_tab_add) == 0x328, "settings_page_tab_add offset");
static_assert(offsetof(ViseGameUiApi121, settings_page_group_add) == 0x330, "settings_page_group_add offset");
static_assert(offsetof(ViseGameUiApi121, settings_page_row_add) == 0x338, "settings_page_row_add offset");
static_assert(offsetof(ViseGameUiApi121, settings_page_row_set_int) == 0x340, "settings_page_row_set_int offset");
static_assert(offsetof(ViseGameUiApi121, settings_page_row_poll) == 0x358, "settings_page_row_poll offset");
static_assert(offsetof(ViseGameUiApi121, settings_page_open) == 0x360, "settings_page_open offset");
static_assert(offsetof(ViseGameUiApi121, settings_page_is_open) == 0x368, "settings_page_is_open offset");

using FnGetGameUiApi = int32_t (VISE_CALL*)(void* out_table, uint32_t table_size);

// ============================================================================
// Target INI Table (matches PeoSettingsCoord::ModuleId)
// ============================================================================
enum TargetIni : uint32_t {
    INI_ARREST_NPC       = 0u,
    INI_CALL_VCPD        = 1u,
    INI_NPC_CRIME        = 2u,
    INI_POLICE_AI_FIX    = 3u,
    INI_PURSUIT_DISPATCH = 4u,
    INI_COUNT            = 5u
};
static_assert(static_cast<uint32_t>(INI_COUNT) == static_cast<uint32_t>(PeoSettingsCoord::MOD_COUNT), "TargetIni must match PeoSettingsCoord::ModuleId");

static constexpr const wchar_t* kIniFiles[INI_COUNT] = {
    L"ArrestNPC.ini",
    L"callVCPD.ini",
    L"NpcCrimeReport.ini",
    L"PoliceAiFix.ini",
    L"PursuitDispatch.ini"
};

struct KeyTarget {
    TargetIni   ini;
    const char* key;
};

struct KeyUpdate {
    const char* key;
    std::string value;
};

// ============================================================================
// Declarative Catalog Types
// ============================================================================
enum SettingKind : uint32_t {
    KIND_BOOL   = 0u,
    KIND_INT    = 1u,
    KIND_FLOAT  = 2u,
    KIND_CHOICE = 3u
};

struct SettingDef {
    const char*        labelZh;
    const char*        labelEn;
    const char*        descZh;
    const char*        descEn;
    SettingKind        kind;
    int32_t            iMin;
    int32_t            iMax;
    int32_t            iStep;
    int32_t            iDefault;
    float              fMin;
    float              fMax;
    float              fStep;
    float              fDefault;
    const char* const* choicesZh;
    const char* const* choicesEn;
    const int32_t*     choiceValues;
    uint32_t           choiceCount;
    const KeyTarget*   targets;
    uint32_t           targetCount;
    bool               isMasterLogToggle;
};

struct GroupDef {
    const char*       nameZh;
    const char*       nameEn;
    const SettingDef* rows;
    uint32_t          rowCount;
};

struct TabDef {
    const char*     nameZh;
    const char*     nameEn;
    const GroupDef* groups;
    uint32_t        groupCount;
};

struct RuntimeRow {
    uint32_t          rowId;
    const SettingDef* def;
    int32_t           curInt;
    float             curFloat;
};

// ============================================================================
// Setting Target Lists & Choice Tables
// ============================================================================
static const KeyTarget kT_FilterPop7[] = {
    { INI_ARREST_NPC, "filter_pop7_peds" }, { INI_NPC_CRIME, "filter_pop7_peds" },
    { INI_POLICE_AI_FIX, "filter_pop7_peds" }, { INI_PURSUIT_DISPATCH, "filter_pop7_peds" }
};
static const KeyTarget kT_MissionGuard[] = {
    { INI_ARREST_NPC, "mission_guard_enabled" }, { INI_NPC_CRIME, "mission_guard_enabled" },
    { INI_POLICE_AI_FIX, "mission_guard_enabled" }, { INI_PURSUIT_DISPATCH, "mission_guard_enabled" }
};
static const KeyTarget kT_MissionResumeDelay[] = {
    { INI_ARREST_NPC, "mission_guard_resume_delay_ms" }, { INI_NPC_CRIME, "mission_guard_resume_delay_ms" },
    { INI_POLICE_AI_FIX, "mission_guard_resume_delay_ms" }, { INI_PURSUIT_DISPATCH, "mission_guard_resume_delay_ms" }
};
static const KeyTarget kT_MeleeMinDmg[] = {
    { INI_NPC_CRIME, "melee_min_damage" }, { INI_POLICE_AI_FIX, "melee_min_damage" }
};
static const KeyTarget kT_ScannerAudio[] = {
    { INI_CALL_VCPD, "blue_circle_scanner_audio" }, { INI_NPC_CRIME, "blue_circle_scanner_audio" },
    { INI_POLICE_AI_FIX, "blue_circle_scanner_audio" }
};
static const KeyTarget kT_MasterLog[] = {
    { INI_ARREST_NPC, "debug_log" }, { INI_CALL_VCPD, "debug" },
    { INI_NPC_CRIME, "log_level" }, { INI_POLICE_AI_FIX, "debug_log" },
    { INI_PURSUIT_DISPATCH, "debug_log" }
};

#define SINGLE_TARGET(id, iniEnum, keyStr) static const KeyTarget id[] = { { iniEnum, keyStr } }

// General hotkeys
SINGLE_TARGET(kT_ArrTestKey,      INI_ARREST_NPC,       "test_spawn_key_enabled");
SINGLE_TARGET(kT_PurTestKey,      INI_PURSUIT_DISPATCH, "test_spawn_key_enabled");
SINGLE_TARGET(kT_PurTestStars,    INI_PURSUIT_DISPATCH, "test_spawn_stars");

// Crime Report
SINGLE_TARGET(kT_CrEnabled,       INI_NPC_CRIME, "enabled");
SINGLE_TARGET(kT_CrShooting,      INI_NPC_CRIME, "report_shooting");
SINGLE_TARGET(kT_CrMelee,         INI_NPC_CRIME, "report_melee");
SINGLE_TARGET(kT_CrCarjack,       INI_NPC_CRIME, "report_carjack");
SINGLE_TARGET(kT_CrAllowWanted,   INI_NPC_CRIME, "allow_report_when_player_wanted");
SINGLE_TARGET(kT_CrOneCircle,     INI_NPC_CRIME, "one_blue_circle_at_a_time");
SINGLE_TARGET(kT_CrChance,        INI_NPC_CRIME, "report_chance_percent");
SINGLE_TARGET(kT_CrDelayMin,      INI_NPC_CRIME, "report_delay_min_ms");
SINGLE_TARGET(kT_CrDelayMax,      INI_NPC_CRIME, "report_delay_max_ms");
SINGLE_TARGET(kT_CrPostCd,        INI_NPC_CRIME, "post_circle_cooldown_ms");
SINGLE_TARGET(kT_CrStarsShoot,    INI_NPC_CRIME, "stars_shooting");
SINGLE_TARGET(kT_CrStarsMelee,    INI_NPC_CRIME, "stars_melee");
SINGLE_TARGET(kT_CrStarsCarjack,  INI_NPC_CRIME, "stars_carjack");
SINGLE_TARGET(kT_CrWitRad,        INI_NPC_CRIME, "witness_radius");
SINGLE_TARGET(kT_CrGunWitRad,     INI_NPC_CRIME, "gun_witness_radius");
SINGLE_TARGET(kT_CrWitLos,        INI_NPC_CRIME, "witness_require_los");
SINGLE_TARGET(kT_CrBlipEnabled,   INI_NPC_CRIME, "wanted_map_blip_enabled");
SINGLE_TARGET(kT_CrNotifyMode,    INI_NPC_CRIME, "notify_mode");
SINGLE_TARGET(kT_CrNotifyHud,     INI_NPC_CRIME, "notify_hud_type");
SINGLE_TARGET(kT_CrNotifyDetail,  INI_NPC_CRIME, "notify_show_detail");

// Police AI
SINGLE_TARGET(kT_AiEnabled,       INI_POLICE_AI_FIX, "enabled");
SINGLE_TARGET(kT_AiFixShooters,   INI_POLICE_AI_FIX, "fix_blue_circle_shooters");
SINGLE_TARGET(kT_AiOnlyInBlue,    INI_POLICE_AI_FIX, "only_in_blue_circle");
SINGLE_TARGET(kT_AiFixMelee,      INI_POLICE_AI_FIX, "fix_npc_melee_player");
SINGLE_TARGET(kT_AiWitNpcCrimes,  INI_POLICE_AI_FIX, "cop_witness_npc_crimes");
SINGLE_TARGET(kT_AiMeleeSkipW,    INI_POLICE_AI_FIX, "melee_ignore_when_player_wanted");
SINGLE_TARGET(kT_AiCopAtkBlue,    INI_POLICE_AI_FIX, "cop_attack_npc_create_blue_circle");
SINGLE_TARGET(kT_AiReactRad,      INI_POLICE_AI_FIX, "react_radius");
SINGLE_TARGET(kT_AiMeleeWitRad,   INI_POLICE_AI_FIX, "melee_witness_radius");
SINGLE_TARGET(kT_AiGunWitRad,     INI_POLICE_AI_FIX, "cop_gun_witness_radius");
SINGLE_TARGET(kT_AiMeleeLos,      INI_POLICE_AI_FIX, "melee_witness_require_los");
SINGLE_TARGET(kT_AiMaxCops,       INI_POLICE_AI_FIX, "max_engaged_cops");
SINGLE_TARGET(kT_AiCombatMode,    INI_POLICE_AI_FIX, "combat_mode");
SINGLE_TARGET(kT_AiAtkMeleeSt,    INI_POLICE_AI_FIX, "cop_attack_melee_stars");
SINGLE_TARGET(kT_AiAtkGunSt,      INI_POLICE_AI_FIX, "cop_attack_gun_stars");

// Arrest
SINGLE_TARGET(kT_ArEnabled,       INI_ARREST_NPC, "enabled");
SINGLE_TARGET(kT_ArMaxConc,       INI_ARREST_NPC, "max_concurrent_arrests");
SINGLE_TARGET(kT_ArIgnoreWanted,  INI_ARREST_NPC, "ignore_when_player_wanted");
SINGLE_TARGET(kT_ArNonLethal,     INI_ARREST_NPC, "native_nonlethal_force");
SINGLE_TARGET(kT_ArDetectRad,     INI_ARREST_NPC, "cop_detect_radius");
SINGLE_TARGET(kT_ArStandoffMs,    INI_ARREST_NPC, "standoff_confirm_ms");
SINGLE_TARGET(kT_ArCallBackup,    INI_ARREST_NPC, "call_backup_vehicle");
SINGLE_TARGET(kT_ArSearchRad,     INI_ARREST_NPC, "search_cruiser_radius");
SINGLE_TARGET(kT_ArBackupSpd,     INI_ARREST_NPC, "backup_drive_speed");
SINGLE_TARGET(kT_ArDepartSpd,     INI_ARREST_NPC, "depart_drive_speed");

// Pursuit
SINGLE_TARGET(kT_PuEnabled,       INI_PURSUIT_DISPATCH, "enabled");
SINGLE_TARGET(kT_PuReqFlee,       INI_PURSUIT_DISPATCH, "require_fleeing");
SINGLE_TARGET(kT_PuStar12,        INI_PURSUIT_DISPATCH, "star_1_to_2_sec");
SINGLE_TARGET(kT_PuStar23,        INI_PURSUIT_DISPATCH, "star_2_to_3_sec");
SINGLE_TARGET(kT_PuStar34,        INI_PURSUIT_DISPATCH, "star_3_to_4_sec");
SINGLE_TARGET(kT_PuStar45,        INI_PURSUIT_DISPATCH, "star_4_to_5_sec");
SINGLE_TARGET(kT_PuQuotaBoost,    INI_PURSUIT_DISPATCH, "patrol_quota_boost_enabled");
SINGLE_TARGET(kT_PuQuota1,        INI_PURSUIT_DISPATCH, "patrol_quota_1star");
SINGLE_TARGET(kT_PuQuota2,        INI_PURSUIT_DISPATCH, "patrol_quota_2star");
SINGLE_TARGET(kT_PuQuota3,        INI_PURSUIT_DISPATCH, "patrol_quota_3star");
SINGLE_TARGET(kT_PuQuota4,        INI_PURSUIT_DISPATCH, "patrol_quota_4star");
SINGLE_TARGET(kT_PuQuota5,        INI_PURSUIT_DISPATCH, "patrol_quota_5star");
SINGLE_TARGET(kT_PuEscTask,       INI_PURSUIT_DISPATCH, "escape_task_enabled");
SINGLE_TARGET(kT_PuEscSpeed,      INI_PURSUIT_DISPATCH, "escape_speed");
SINGLE_TARGET(kT_PuPersist,       INI_PURSUIT_DISPATCH, "persist_wanted_npcs");
SINGLE_TARGET(kT_PuPersistMax,    INI_PURSUIT_DISPATCH, "persist_max_count");
SINGLE_TARGET(kT_PuPersistMinDist, INI_PURSUIT_DISPATCH, "persist_min_distance");
SINGLE_TARGET(kT_PuPersistDist,   INI_PURSUIT_DISPATCH, "persist_max_distance");
SINGLE_TARGET(kT_PuPersistCol,    INI_PURSUIT_DISPATCH, "persist_load_collision");
SINGLE_TARGET(kT_PuArmedW,        INI_PURSUIT_DISPATCH, "armed_noflee_wanted");
SINGLE_TARGET(kT_PuArmedF,        INI_PURSUIT_DISPATCH, "armed_noflee_freeroam");
SINGLE_TARGET(kT_PuArmedBrk,      INI_PURSUIT_DISPATCH, "armed_noflee_break_flee");

// 911 Call
SINGLE_TARGET(kT_911Enabled,      INI_CALL_VCPD, "enabled");
SINGLE_TARGET(kT_911RadioMode,    INI_CALL_VCPD, "scanner_radio_mode");
SINGLE_TARGET(kT_911StaySec,      INI_CALL_VCPD, "police_stay_seconds");
SINGLE_TARGET(kT_911DispLvl,      INI_CALL_VCPD, "police_dispatch_level");
SINGLE_TARGET(kT_911ScanRad,      INI_CALL_VCPD, "emergency_scan_radius");

#undef SINGLE_TARGET

static const char* const kHudStyleZh[] = { u8"弹窗提示", u8"左上角小提示" };
static const char* const kHudStyleEn[] = { "Toast Banner", "Top-Left Tip" };
static const int32_t     kHudStyleVal[] = { 11, 4 };

static const char* const kCombatModeZh[] = { u8"自主选敌（推荐）", u8"锁定单目标" };
static const char* const kCombatModeEn[] = { "Auto Target (Recommended)", "Lock Single Target" };
static const int32_t     kCombatModeVal[] = { 0, 1 };

static const char* const kRadioModeZh[] = { u8"自动", u8"常开", u8"关闭" };
static const char* const kRadioModeEn[] = { "Auto", "Always On", "Off" };
static const int32_t     kRadioModeVal[] = { 0, 1, -1 };

#define ARR_COUNT(a) static_cast<uint32_t>(sizeof(a) / sizeof((a)[0]))
#define MAKE_BOOL(lz, le, dz, de, defV, tgt, isLog) \
    { lz, le, dz, de, KIND_BOOL, 0, 1, 1, (defV), 0.f, 0.f, 0.f, 0.f, nullptr, nullptr, nullptr, 0u, (tgt), ARR_COUNT(tgt), (isLog) }
#define MAKE_INT(lz, le, dz, de, mn, mx, st, defV, tgt) \
    { lz, le, dz, de, KIND_INT, (mn), (mx), (st), (defV), 0.f, 0.f, 0.f, 0.f, nullptr, nullptr, nullptr, 0u, (tgt), ARR_COUNT(tgt), false }
#define MAKE_FLOAT(lz, le, dz, de, mn, mx, st, defV, tgt) \
    { lz, le, dz, de, KIND_FLOAT, 0, 0, 0, 0, (mn), (mx), (st), (defV), nullptr, nullptr, nullptr, 0u, (tgt), ARR_COUNT(tgt), false }
#define MAKE_CHOICE(lz, le, dz, de, cz, ce, cv, defIdx, tgt) \
    { lz, le, dz, de, KIND_CHOICE, 0, static_cast<int32_t>(ARR_COUNT(cv)) - 1, 1, (defIdx), 0.f, 0.f, 0.f, 0.f, (cz), (ce), (cv), ARR_COUNT(cv), (tgt), ARR_COUNT(tgt), false }

// ============================================================================
// Tab 0: 常规 / General
// ============================================================================
static const SettingDef kGenGuards[] = {
    MAKE_BOOL(
        u8"严格模式", "Strict Mode",
        u8"开启后，警察不会插手部分由脚本生成的随机事件人物，避免干扰剧情和随机事件；关闭则允许自由模式下正常互动。",
        "When enabled, police leave script-spawned random-event NPCs alone to avoid interfering with events. Turn off to allow normal freeroam interactions.",
        0, kT_FilterPop7, false),
    MAKE_BOOL(
        u8"任务保护", "Mission Guard",
        u8"进行主线或支线任务、过场动画时自动暂停插件，避免影响任务流程，任务结束后自动恢复。",
        "Automatically pauses PEO during missions and cutscenes so story scripts stay unaffected, then resumes afterward.",
        1, kT_MissionGuard, false),
    MAKE_INT(
        u8"任务结束恢复延迟 (毫秒)", "Mission Resume Delay (ms)",
        u8"任务结束后等待多久再恢复插件功能，留出一点缓冲时间更稳定。",
        "How long to wait after a mission ends before resuming PEO features.",
        0, 10000, 500, 2000, kT_MissionResumeDelay),
    MAKE_INT(
        u8"近战报警最小扣血阈值", "Melee Report Min Damage",
        u8"打架造成多少点实际伤害才会被当成殴打报警。调高可避免轻微推搡误报。",
        "Minimum real HP damage needed for a brawl to trigger reporting. Raise this to ignore harmless shoves.",
        0, 30, 1, 5, kT_MeleeMinDmg),
};

static const SettingDef kGenTools[] = {
    MAKE_BOOL(
        u8"警情调度电台语音", "Dispatch Radio Audio",
        u8"出现警情蓝圈或紧急出警时播放警察电台语音，增强临场感。",
        "Plays police dispatch radio chatter when an incident blue circle or emergency call is active.",
        1, kT_ScannerAudio, false),
    MAKE_BOOL(
        u8"调试日志总开关", "Debug Logging (All Modules)",
        u8"一键开启或关闭所有插件的日志文件输出，平时玩游戏建议保持关闭，排障时再打开。",
        "Master toggle for all PEO module log files. Keep OFF during normal play; enable only when troubleshooting.",
        0, kT_MasterLog, true),
    MAKE_BOOL(
        u8"目击报警测试热键 (PageDown)", "Crime Test NPC Hotkey (PageDown)",
        u8"开启后按 PageDown 可在前方生成 1 名无敌、不带通缉、持无限子弹步枪且攻击除玩家外所有目标的随机 NPC。无敌期间无法再次生成，再按一次 PageDown 取消该 NPC 无敌后才能继续生成。",
        "Press PageDown to spawn 1 invincible, unwanted armed NPC ahead who attacks everyone except you. While invincible, further spawns are blocked; press PageDown again to disable invincibility so you can spawn another.",
        1, kT_ArrTestKey, false),
    MAKE_BOOL(
        u8"追逐测试热键 (Shift + =)", "Pursuit Test Hotkey (Shift + =)",
        u8"开启后按 Shift + = 可在前方生成一辆逃逸通缉车，方便测试追逐和增援。",
        "Press Shift + = to spawn a fleeing wanted car ahead for quick pursuit testing.",
        1, kT_PurTestKey, false),
    MAKE_INT(
        u8"追逐测试初始星级", "Pursuit Test Initial Stars",
        u8"用测试热键生成逃逸车辆时，初始给予的通缉星级。",
        "Initial wanted star level given to the test fleeing vehicle.",
        1, 5, 1, 3, kT_PurTestStars),
};

static const GroupDef kTabGeneralGroups[] = {
    { u8"全局护栏", "Global Guards", kGenGuards, ARR_COUNT(kGenGuards) },
    { u8"音频、日志与测试工具", "Audio, Logging & Dev Tools", kGenTools, ARR_COUNT(kGenTools) },
};

// ============================================================================
// Tab 1: 目击报警 / Crime Report (NpcCrimeReport.ini)
// ============================================================================
static const SettingDef kCrBasics[] = {
    MAKE_BOOL(
        u8"启用目击报警", "Enable Crime Reporting",
        u8"控制路人是否会目击 NPC 犯罪并向警方报警。~n~修改后需重启游戏生效。",
        "Controls whether bystanders report NPC crimes to the police.~n~Requires game restart to take effect.",
        1, kT_CrEnabled, false),
    MAKE_BOOL(
        u8"开枪报警", "Report Gunfire",
        u8"允许路人在看到或听到 NPC 开枪时报警。",
        "Allow bystanders to report NPCs firing weapons.",
        1, kT_CrShooting, false),
    MAKE_BOOL(
        u8"斗殴报警", "Report Brawls",
        u8"允许路人在目击 NPC 真实斗殴时报警。",
        "Allow bystanders to report real NPC brawls.",
        1, kT_CrMelee, false),
    MAKE_BOOL(
        u8"劫车报警", "Report Carjacking",
        u8"允许路人在目击 NPC 抢车时报警。",
        "Allow bystanders to report NPC carjackings.",
        1, kT_CrCarjack, false),
    MAKE_BOOL(
        u8"玩家被通缉时仍允许报警", "Report While Player Wanted",
        u8"开启后，即使你自己正在被通缉，路人依然会继续上报其他 NPC 的犯罪。",
        "When enabled, bystanders still report NPC crimes even while you are wanted.",
        1, kT_CrAllowWanted, false),
    MAKE_BOOL(
        u8"同时仅限一个警情蓝圈", "Single Active Incident",
        u8"开启后，上一场警情蓝圈彻底消失前不会触发新的 NPC 报警，让街面更清爽。",
        "When enabled, no new NPC incident starts until the previous blue circle clears.",
        0, kT_CrOneCircle, false),
};

static const SettingDef kCrTiming[] = {
    MAKE_INT(
        u8"目击报警概率 (%)", "Report Chance (%)",
        u8"路人看到犯罪后真正打电话报警的概率，设为 100 表示必报。",
        "Chance that a bystander actually calls the police after witnessing a crime. 100 = always report.",
        0, 100, 5, 85, kT_CrChance),
    MAKE_INT(
        u8"最短报警延迟 (毫秒)", "Min Report Delay (ms)",
        u8"路人目击犯罪后，最快隔多久警方才会接到报警。",
        "Minimum delay before police receive a bystander's report.",
        500, 15000, 500, 3000, kT_CrDelayMin),
    MAKE_INT(
        u8"最长报警延迟 (毫秒)", "Max Report Delay (ms)",
        u8"路人目击犯罪后，最晚隔多久警方才会接到报警。",
        "Maximum delay before police receive a bystander's report.",
        1000, 30000, 500, 10000, kT_CrDelayMax),
    MAKE_INT(
        u8"警情结束后冷却 (毫秒)", "Post-Incident Cooldown (ms)",
        u8"上一个警情蓝圈消失后，间隔多久才允许触发下一次新报警。",
        "Cooldown after an incident circle clears before a new NPC report can trigger.",
        0, 60000, 1000, 9000, kT_CrPostCd),
    MAKE_INT(
        u8"开枪通缉星级", "Gunfire Wanted Stars",
        u8"NPC 因开枪被报警时赋予的通缉星级。",
        "Wanted stars assigned to an NPC reported for gunfire.",
        1, 5, 1, 3, kT_CrStarsShoot),
    MAKE_INT(
        u8"斗殴通缉星级", "Brawl Wanted Stars",
        u8"NPC 因斗殴被报警时赋予的通缉星级。",
        "Wanted stars assigned to an NPC reported for brawling.",
        1, 5, 1, 1, kT_CrStarsMelee),
    MAKE_INT(
        u8"劫车通缉星级", "Carjacking Wanted Stars",
        u8"NPC 因劫车被报警时赋予的通缉星级。",
        "Wanted stars assigned to an NPC reported for carjacking.",
        1, 5, 1, 2, kT_CrStarsCarjack),
};

static const SettingDef kCrBlip[] = {
    MAKE_FLOAT(
        u8"斗殴目击半径 (米)", "Brawl Witness Radius (m)",
        u8"多近范围内的路人能看到并举报斗殴。",
        "How close bystanders must be to notice and report a brawl.",
        10.0f, 100.0f, 5.0f, 45.0f, kT_CrWitRad),
    MAKE_FLOAT(
        u8"开枪感知半径 (米)", "Gunfire Hearing Radius (m)",
        u8"多远范围内的路人能听到或看到开枪并报警。",
        "How far away bystanders can hear or see gunfire and report it.",
        20.0f, 150.0f, 5.0f, 70.0f, kT_CrGunWitRad),
    MAKE_BOOL(
        u8"目击需要同室内外校验", "Require Same Interior/Exterior",
        u8"开启后，路人与嫌犯必须在同一室内或室外且高度相近，防止隔墙或跨楼层误报。",
        "Requires the witness and suspect to share interior/exterior space and similar elevation.",
        1, kT_CrWitLos, false),
    MAKE_BOOL(
        u8"动态地图警情蓝圈", "Dynamic Incident Map Blip",
        u8"在小地图和大地图上显示动态警情圆圈：未发现时为蓝圈，发现时红蓝闪烁并跟随。",
        "Shows a dynamic circle on the map: steady blue when searching, flashing red/blue when spotted.",
        1, kT_CrBlipEnabled, false),
    MAKE_BOOL(
        u8"屏幕提示", "On-Screen Alert",
        u8"开启后，NPC 犯罪被上报时显示游戏原生 HUD 提示（“他人犯罪行为已被上报”）；关闭则不显示。",
        "Shows a native GTA VI HUD notice when an NPC crime is reported.",
        1, kT_CrNotifyMode, false),
    MAKE_CHOICE(
        u8"原生 HUD 提示样式", "Native HUD Style",
        u8"开启屏幕提示时生效，可选择弹窗提示或左上角小提示。",
        "Used when On-Screen Alert is enabled: choose between a toast banner or top-left tip.",
        kHudStyleZh, kHudStyleEn, kHudStyleVal, 0, kT_CrNotifyHud),
    MAKE_BOOL(
        u8"提示显示副标题详情", "Show Alert Details",
        u8"开启后提示框会附带更多详情；关闭则只显示简洁的“他人犯罪行为已被上报”。",
        "Shows extra subtitle details in alerts; turn off for a clean minimal message.",
        0, kT_CrNotifyDetail, false),
};

static const GroupDef kTabCrimeGroups[] = {
    { u8"基础与触发类型", "Basics & Crime Types", kCrBasics, ARR_COUNT(kCrBasics) },
    { u8"概率、延迟与通缉星级", "Chance, Delay & Wanted Stars", kCrTiming, ARR_COUNT(kCrTiming) },
    { u8"感知范围、地图蓝圈与提示", "Detection, Map Blip & HUD", kCrBlip, ARR_COUNT(kCrBlip) },
};

// ============================================================================
// Tab 2: 警察 AI / Police AI (PoliceAiFix.ini)
// ============================================================================
static const SettingDef kAiCore[] = {
    MAKE_BOOL(
        u8"启用警察 AI 修复", "Enable Police AI Fix",
        u8"控制是否修复警察对 NPC 开枪、斗殴发呆不反应的问题。关闭后会立刻释放当前接管的警察。",
        "Fixes police ignoring NPC gunfire and brawls. Disabling immediately releases engaged officers.",
        1, kT_AiEnabled, false),
    MAKE_BOOL(
        u8"蓝圈内反击开枪 NPC", "Engage Shooting Suspects",
        u8"开启后，警察遇到朝周围开枪的 NPC 会及时反击，而不是站在原地发愣。",
        "Allows police to actively fight back against shooting NPCs instead of idling.",
        1, kT_AiFixShooters, false),
    MAKE_BOOL(
        u8"反开枪仅限蓝圈内生效", "Limit Anti-Shooter to Incidents",
        u8"开启后只在有警情蓝圈时介入；关闭后日常巡逻的警察遇到枪手也会主动反击。",
        "Only intervenes during active incident circles; turn off so patrolling cops also engage shooters.",
        1, kT_AiOnlyInBlue, false),
    MAKE_BOOL(
        u8"警察视线直击直接上报", "Direct Police Sight Reporting",
        u8"警察亲眼看到犯罪行为时会立刻反应并上报，不需要等路人打电话。",
        "Officers who directly witness a crime react and report it immediately without waiting for bystanders.",
        1, kT_AiFixMelee, false),
    MAKE_BOOL(
        u8"直击也上报 NPC 间犯罪", "Report NPC-on-NPC Crimes",
        u8"开启后，警察不仅管针对玩家的袭击，也会管 NPC 之间的互殴或枪战。",
        "Officers react to crimes between NPCs as well as attacks on the player.",
        1, kT_AiWitNpcCrimes, false),
    MAKE_BOOL(
        u8"玩家通缉时跳过近战直击", "Skip Melee Sight While Wanted",
        u8"你本人被通缉时，不让正在追你的警察分心去管旁边的近战冲突。",
        "Prevents officers chasing you from getting distracted by nearby melee fights.",
        1, kT_AiMeleeSkipW, false),
    MAKE_BOOL(
        u8"警察攻击 NPC 自动生成蓝圈", "Auto Incident on Police Attack",
        u8"场上没有蓝圈时，如果警察主动开枪或挥拳攻击 NPC，自动为该 NPC 生成警情蓝圈。",
        "Creates an incident circle when police attack an NPC while no blue circle is active.",
        1, kT_AiCopAtkBlue, false),
};

static const SettingDef kAiCombat[] = {
    MAKE_FLOAT(
        u8"反开枪响应距离 (米)", "Shooter Response Radius (m)",
        u8"多远距离内的警察会听到并赶来反击开枪的 NPC。",
        "How far away officers respond to NPCs firing weapons.",
        30.0f, 150.0f, 5.0f, 85.0f, kT_AiReactRad),
    MAKE_FLOAT(
        u8"近战直击目击距离 (米)", "Melee Sight Radius (m)",
        u8"警察在多近的距离内能亲眼发现近战袭击。",
        "Maximum distance at which an officer directly spots a melee assault.",
        10.0f, 60.0f, 5.0f, 25.0f, kT_AiMeleeWitRad),
    MAKE_FLOAT(
        u8"开枪直击目击距离 (米)", "Gunfire Sight Radius (m)",
        u8"警察在多远的距离内能亲眼发现 NPC 开枪。",
        "Maximum distance at which an officer directly spots NPC gunfire.",
        15.0f, 100.0f, 5.0f, 45.0f, kT_AiGunWitRad),
    MAKE_BOOL(
        u8"直击需要无遮挡视线", "Require Clear Line of Sight",
        u8"开启后，警察必须真能看到目标（不被墙挡住）才算直击。",
        "Requires an unobstructed line of sight for an officer to directly witness a crime.",
        1, kT_AiMeleeLos, false),
    MAKE_INT(
        u8"单场景最多参战警察数", "Max Engaged Officers",
        u8"同一场冲突中最多调动多少名警察参与反击。",
        "Maximum number of officers engaged in a single firefight or incident.",
        2, 32, 2, 16, kT_AiMaxCops),
    MAKE_CHOICE(
        u8"战斗任务模式", "Combat Task Mode",
        u8"推荐“自主选敌”，警察会自然切换多个目标并找掩体。",
        "Auto Target (recommended) lets officers naturally switch targets and use cover.",
        kCombatModeZh, kCombatModeEn, kCombatModeVal, 0, kT_AiCombatMode),
    MAKE_INT(
        u8"警察近战触发星级", "Police Melee Incident Stars",
        u8"警察因近战攻击 NPC 自动生成蓝圈时赋予的星级。",
        "Wanted stars assigned when a police melee attack creates an incident.",
        1, 5, 1, 1, kT_AiAtkMeleeSt),
    MAKE_INT(
        u8"警察开枪触发星级", "Police Gunfire Incident Stars",
        u8"警察因开枪攻击 NPC 自动生成蓝圈时赋予的星级。",
        "Wanted stars assigned when police gunfire creates an incident.",
        1, 5, 1, 3, kT_AiAtkGunSt),
};

static const GroupDef kTabAiGroups[] = {
    { u8"核心修复开关", "Core AI Fixes", kAiCore, ARR_COUNT(kAiCore) },
    { u8"感知范围与交火参数", "Perception & Combat", kAiCombat, ARR_COUNT(kAiCombat) },
};

// ============================================================================
// Tab 3: 逮捕押送 / Arrest (ArrestNPC.ini)
// ============================================================================
static const SettingDef kArCore[] = {
    MAKE_BOOL(
        u8"启用 NPC 逮捕押送", "Enable NPC Arrests",
        u8"开启后，警察会对未持枪的通缉 NPC 执行逮捕并押送上警车。关闭时会中止当前正在进行的逮捕。",
        "Enables police arresting and escorting unarmed wanted NPCs. Disabling aborts active arrests.",
        1, kT_ArEnabled, false),
    MAKE_INT(
        u8"最大同时逮捕数", "Max Concurrent Arrests",
        u8"同一时间最多允许进行几场 NPC 逮捕行动。",
        "Maximum number of NPC arrests that can run at the same time.",
        1, 4, 1, 2, kT_ArMaxConc),
    MAKE_BOOL(
        u8"玩家通缉时暂停新逮捕", "Pause Arrests While Wanted",
        u8"你本人被通缉时不触发新的 NPC 逮捕，避免警力被分走。",
        "Pauses starting new NPC arrests while you are wanted.",
        1, kT_ArIgnoreWanted, false),
    MAKE_BOOL(
        u8"启用非致命电击控制", "Non-Lethal Taser Force",
        u8"开启后，警察对非火器嫌犯优先使用电击等非致命手段制服，而不是直接开枪。",
        "Officers prefer non-lethal force such as tasers against unarmed suspects.",
        1, kT_ArNonLethal, false),
    MAKE_FLOAT(
        u8"徒步警察触发逮捕距离 (米)", "On-Foot Arrest Range (m)",
        u8"警察要贴近到多少米内才启动逮捕，距离越短给嫌犯逃跑和追逐的空间越大。",
        "How close an on-foot officer must get to start an arrest. Shorter gives more chase time.",
        1.5f, 10.0f, 0.5f, 3.5f, kT_ArDetectRad),
    MAKE_INT(
        u8"举枪对峙确认时间 (毫秒)", "Standoff Confirm Time (ms)",
        u8"警察控制住嫌犯并对峙多久后再正式开始上铐动作。",
        "How long officers hold a standoff before starting the arrest sequence.",
        500, 8000, 500, 2500, kT_ArStandoffMs),
};

static const SettingDef kArEscort[] = {
    MAKE_BOOL(
        u8"无警车时呼叫增援警车", "Call Backup Cruiser",
        u8"现场附近没有空警车时，自动派一辆增援警车来接走嫌犯。",
        "Automatically dispatches a backup cruiser to pick up the suspect if none is nearby.",
        1, kT_ArCallBackup, false),
    MAKE_FLOAT(
        u8"搜寻可用警车半径 (米)", "Cruiser Search Radius (m)",
        u8"在现场多大范围内寻找可以直接使用的四门警车。",
        "Radius used to look for an available four-door police cruiser nearby.",
        20.0f, 120.0f, 5.0f, 55.0f, kT_ArSearchRad),
    MAKE_FLOAT(
        u8"增援警车赶赴速度 (米/秒)", "Backup Arrival Speed (m/s)",
        u8"增援警车开往现场接收嫌犯时的行驶速度。",
        "Driving speed of the backup cruiser heading to the arrest scene.",
        8.0f, 30.0f, 1.0f, 15.0f, kT_ArBackupSpd),
    MAKE_FLOAT(
        u8"押送驶离速度 (米/秒)", "Escort Departure Speed (m/s)",
        u8"嫌犯上车后，警车驶离现场时的行驶速度。",
        "Driving speed when the cruiser departs with the arrested suspect.",
        8.0f, 30.0f, 1.0f, 14.0f, kT_ArDepartSpd),
};

static const GroupDef kTabArrestGroups[] = {
    { u8"逮捕控制", "Arrest Behavior", kArCore, ARR_COUNT(kArCore) },
    { u8"押送与增援警车", "Escort & Backup Cruiser", kArEscort, ARR_COUNT(kArEscort) },
};

// ============================================================================
// Tab 4: 追逐增援 / Pursuit (PursuitDispatch.ini)
// ============================================================================
static const SettingDef kPuCore[] = {
    MAKE_BOOL(
        u8"启用追逐增援与升星", "Enable Pursuit Dispatch",
        u8"控制是否启用 NPC 追逐增援、动态巡逻车配额与追捕升星。~n~修改后需重启游戏生效。",
        "Controls NPC pursuit reinforcement, cruiser quota boosting, and star escalation.~n~Requires game restart to take effect.",
        1, kT_PuEnabled, false),
    MAKE_BOOL(
        u8"仅追踪正在逃跑的嫌犯", "Track Fleeing Suspects Only",
        u8"开启后，只有正在逃跑的通缉 NPC 才会开始追捕计时与升星。",
        "Only starts pursuit tracking and escalation for wanted NPCs who are actively fleeing.",
        1, kT_PuReqFlee, false),
    MAKE_INT(
        u8"1→2 星升级耗时 (秒)", "1→2 Stars Time (sec)",
        u8"追逐持续多少秒后从 1 星升至 2 星。设为 0 可关闭该档自动升星。",
        "Seconds of pursuit before escalating from 1 to 2 stars. Set 0 to disable.",
        0, 300, 5, 45, kT_PuStar12),
    MAKE_INT(
        u8"2→3 星升级耗时 (秒)", "2→3 Stars Time (sec)",
        u8"追逐持续多少秒后从 2 星升至 3 星。设为 0 可关闭该档自动升星。",
        "Seconds of pursuit before escalating from 2 to 3 stars. Set 0 to disable.",
        0, 300, 10, 100, kT_PuStar23),
    MAKE_INT(
        u8"3→4 星升级耗时 (秒)", "3→4 Stars Time (sec)",
        u8"追逐持续多少秒后从 3 星升至 4 星。设为 0 可关闭该档自动升星。",
        "Seconds of pursuit before escalating from 3 to 4 stars. Set 0 to disable.",
        0, 300, 10, 120, kT_PuStar34),
    MAKE_INT(
        u8"4→5 星升级耗时 (秒)", "4→5 Stars Time (sec)",
        u8"追逐持续多少秒后从 4 星升至 5 星。设为 0 可关闭该档自动升星。",
        "Seconds of pursuit before escalating from 4 to 5 stars. Set 0 to disable.",
        0, 300, 10, 150, kT_PuStar45),
};

static const SettingDef kPuQuota[] = {
    MAKE_BOOL(
        u8"动态巡逻车配额提升", "Dynamic Cruiser Quota Boost",
        u8"根据通缉星级动态增加追捕 NPC 的巡逻车数量（不影响玩家自己的通缉）。",
        "Boosts patrol cruiser count for NPC pursuits by star level without affecting player wanted level.",
        1, kT_PuQuotaBoost, false),
    MAKE_INT(u8"1 星巡逻车数量", "1-Star Cruiser Quota", u8"1 星 NPC 追逐期望出动的巡逻车数（0=原版默认）。", "Target patrol cruisers for 1-star NPC pursuits (0 = stock default).", 0, 12, 1, 4, kT_PuQuota1),
    MAKE_INT(u8"2 星巡逻车数量", "2-Star Cruiser Quota", u8"2 星 NPC 追逐期望出动的巡逻车数（0=原版默认）。", "Target patrol cruisers for 2-star NPC pursuits (0 = stock default).", 0, 12, 1, 6, kT_PuQuota2),
    MAKE_INT(u8"3 星巡逻车数量", "3-Star Cruiser Quota", u8"3 星 NPC 追逐期望出动的巡逻车数（0=原版默认）。", "Target patrol cruisers for 3-star NPC pursuits (0 = stock default).", 0, 12, 1, 8, kT_PuQuota3),
    MAKE_INT(u8"4 星巡逻车数量", "4-Star Cruiser Quota", u8"4 星 NPC 追逐期望出动的巡逻车数（0=原版默认）。", "Target patrol cruisers for 4-star NPC pursuits (0 = stock default).", 0, 12, 1, 10, kT_PuQuota4),
    MAKE_INT(u8"5 星巡逻车数量", "5-Star Cruiser Quota", u8"5 星 NPC 追逐期望出动的巡逻车数（0=原版默认）。", "Target patrol cruisers for 5-star NPC pursuits (0 = stock default).", 0, 12, 1, 12, kT_PuQuota5),
    MAKE_BOOL(
        u8"驾车沿路逃逸续航", "Road-Following Vehicle Escape",
        u8"让逃逸嫌犯沿道路正常行驶和避障，避免卡死、乱撞或掉头。",
        "Keeps fleeing suspect vehicles driving smoothly along roads instead of stalling or going off-road.",
        1, kT_PuEscTask, false),
    MAKE_INT(
        u8"逃逸速度上限 (米/秒)", "Escape Speed Cap (m/s)",
        u8"控制逃逸车辆的最高车速，设为 0 使用默认速度（约 20 米/秒）。",
        "Top speed cap for fleeing suspect vehicles. Set 0 for default (~20 m/s).",
        0, 60, 5, 0, kT_PuEscSpeed),
};

static const SettingDef kPuPersist[] = {
    MAKE_BOOL(
        u8"通缉 NPC 远距离保活", "Keep Distant Suspects Loaded",
        u8"防止正在被追捕的嫌犯和车辆因为离你太远而被刷掉。~n~如出现贴图加载慢或模型低清，请关闭此项或调小最大距离。",
        "Prevents active wanted NPCs and their vehicles from despawning when far away.~n~Disable or lower max distance if you notice slow texture/LOD streaming.",
        1, kT_PuPersist, false),
    MAKE_INT(
        u8"最大同时保活数", "Max Persisted Suspects",
        u8"最多同时保留多少名远距离通缉嫌犯不被卸载（建议 1~2，过高会影响流式加载）。",
        "Maximum number of distant wanted suspects kept loaded at once (1-2 recommended).",
        1, 16, 1, 1, kT_PuPersistMax),
    MAKE_FLOAT(
        u8"保活触发距离 (米)", "Persistence Start Distance (m)",
        u8"通缉 NPC 离你超过这个距离后才开启远距保活，避免近处路人被提前接管而在原地站立（0=立即开启）。",
        "Distance from the player before a wanted NPC is locked against despawning. Prevents nearby NPCs from standing idle (0 = immediate).",
        0.0f, 500.0f, 20.0f, 180.0f, kT_PuPersistMinDist),
    MAKE_FLOAT(
        u8"保活最大距离 (米)", "Persistence Max Distance (m)",
        u8"超过该距离后不再继续保活，及时释放流式与内存预算。",
        "Beyond this distance suspects are allowed to despawn normally to protect streaming budget.",
        200.0f, 2500.0f, 100.0f, 500.0f, kT_PuPersistDist),
    MAKE_BOOL(
        u8"远距碰撞流加载（慎开）", "Remote Collision Streaming",
        u8"为远处保活的嫌犯强制加载碰撞体以防穿地。~n~注意：会明显争抢贴图与 LOD 流式预算，建议保持关闭。",
        "Forces distant collision streaming for persisted suspects.~n~Warning: competes with world texture/LOD streaming; keep off unless needed.",
        0, kT_PuPersistCol, false),
    MAKE_BOOL(
        u8"步行持械通缉犯不逃跑", "Armed Wanted Stand Ground",
        u8"步行且携带武器的通缉嫌犯更倾向于原地迎战，而不是背身逃跑（驾车时仍会逃逸）。",
        "On-foot armed wanted suspects stand and fight rather than flee (car chases still flee).",
        1, kT_PuArmedW, false),
    MAKE_BOOL(
        u8"自由模式持械路人不逃跑", "Armed Civilians Stand Ground",
        u8"自由模式下带枪或持武器的帮派、路人遭遇冲突时不再轻易逃跑。",
        "Armed civilians and gang members in freeroam stand their ground during conflicts.",
        1, kT_PuArmedF, false),
    MAKE_BOOL(
        u8"打断持械逃跑并拔枪迎战", "Interrupt Armed Fleeing",
        u8"如果步行持械 NPC 已经开始逃跑，会自动让其停下拔枪反击。",
        "Interrupts armed on-foot NPCs who are already fleeing so they draw and fight back.",
        1, kT_PuArmedBrk, false),
};

static const GroupDef kTabPursuitGroups[] = {
    { u8"追逐与动态升星", "Pursuit & Escalation", kPuCore, ARR_COUNT(kPuCore) },
    { u8"巡逻车配额与车辆逃逸", "Cruiser Quota & Escape Driving", kPuQuota, ARR_COUNT(kPuQuota) },
    { u8"远距保活与持械不逃跑", "Persistence & Armed Stand-Ground", kPuPersist, ARR_COUNT(kPuPersist) },
};

// ============================================================================
// Tab 5: 911 呼叫 / 911 Call (callVCPD.ini)
// ============================================================================
static const SettingDef k911Rows[] = {
    MAKE_BOOL(
        u8"启用 911 手机应用", "Enable 911 Phone App",
        u8"控制是否在游戏中挂载 Emercall 紧急呼叫手机应用。~n~修改后需重启游戏生效。",
        "Controls whether the Emercall 911 phone app is loaded.~n~Requires game restart to take effect.",
        1, kT_911Enabled, false),
    MAKE_CHOICE(
        u8"调度电台监听模式", "Dispatch Radio Mode",
        u8"自动：有警情时播放；常开：一直保持收听；关闭：完全静音。",
        "Auto: play during incidents; Always On: continuous; Off: muted.",
        kRadioModeZh, kRadioModeEn, kRadioModeVal, 0, kT_911RadioMode),
    MAKE_INT(
        u8"警车到达后停留时间 (秒)", "Patrol Stay Duration (sec)",
        u8"呼叫来的警察到达你身边后停留多久再离开。",
        "How long a called police patrol stays near you before departing.",
        5, 180, 5, 25, kT_911StaySec),
    MAKE_INT(
        u8"警察调度响应等级", "Police Dispatch Level",
        u8"呼叫 911 警方时派出的增援强度等级，等级越高阵仗越大。",
        "Response strength level when calling police through 911.",
        1, 5, 1, 1, kT_911DispLvl),
    MAKE_FLOAT(
        u8"消防/医疗事件扫描半径 (米)", "EMS/Fire Scan Radius (m)",
        u8"在多大范围内扫描原生消防或医疗突发事件。",
        "Radius used to scan for nearby native fire or medical emergencies.",
        20.0f, 250.0f, 10.0f, 100.0f, kT_911ScanRad),
};

static const GroupDef kTab911Groups[] = {
    { u8"Emercall 紧急呼叫", "Emercall Emergency Services", k911Rows, ARR_COUNT(k911Rows) },
};

static const TabDef kAllTabs[] = {
    { u8"常规",     "General",      kTabGeneralGroups, ARR_COUNT(kTabGeneralGroups) },
    { u8"目击报警", "Crime Report", kTabCrimeGroups,   ARR_COUNT(kTabCrimeGroups) },
    { u8"警察 AI",  "Police AI",    kTabAiGroups,      ARR_COUNT(kTabAiGroups) },
    { u8"逮捕押送", "Arrest",       kTabArrestGroups,  ARR_COUNT(kTabArrestGroups) },
    { u8"追逐增援", "Pursuit",      kTabPursuitGroups, ARR_COUNT(kTabPursuitGroups) },
    { u8"911 呼叫", "911 Call",     kTab911Groups,     ARR_COUNT(kTab911Groups) },
};

// ============================================================================
// Globals
// ============================================================================
static const vise_host_api_v1* g_host            = nullptr;
static FnGetGameUiApi          g_fnGetGameUiApi  = nullptr;
static ViseGameUiApi121        g_ui{};
static bool                    g_uiReady         = false;

static vise_handle_t           g_scriptHandle{};
static vise_handle_t           g_pauseEntryHandle{};
static uint32_t                g_pageId          = 0u;
static std::vector<RuntimeRow> g_runtimeRows;
static bool                    g_valuesLoaded    = false;

static bool                    g_isZh            = false;
static bool                    g_langInitialized = false;
static uint32_t                g_lastLangHash    = 0u;
static ULONGLONG               g_lastLangPollMs  = 0ULL;
static uintptr_t               g_gameBase        = 0;

static std::atomic<bool>       g_debugLog{false};
static std::atomic<bool>       g_stopRequested{false};
static std::atomic<bool>       g_pageSessionActive{false};
static std::atomic<ULONGLONG>  g_pageOpenedAtMs{0ULL};
static CRITICAL_SECTION        g_uiCs{};
static bool                    g_uiCsInit        = false;
static HANDLE                  g_wakeEvent       = nullptr;
static HANDLE                  g_stopEvent       = nullptr;
static HANDLE                  g_pollThread      = nullptr;
static wchar_t                 g_pluginDir[MAX_PATH] = {};
static char                    g_logPath[MAX_PATH]   = {};
static CRITICAL_SECTION        g_logCs{};
static bool                    g_logCsInit       = false;
static FILE*                   g_logFile         = nullptr;

// ============================================================================
// Logging (gated by master debugLog toggle, default OFF)
// ============================================================================
static void InitLogPath() {
    char tmp[MAX_PATH] = {};
    DWORD len = GetTempPathA(MAX_PATH, tmp);
    if (len == 0 || len >= MAX_PATH) {
        std::strcpy(g_logPath, "PEO_Settings.log");
    } else {
        std::snprintf(g_logPath, sizeof(g_logPath), "%sPEO_Settings.log", tmp);
    }
}

static void SetPeoSettingsLogEnabled(bool enabled) {
    g_debugLog.store(enabled, std::memory_order_release);
    if (g_logCsInit) EnterCriticalSection(&g_logCs);
    if (enabled && !g_logFile) {
        g_logFile = std::fopen(g_logPath, "a");
    } else if (!enabled && g_logFile) {
        std::fflush(g_logFile);
        std::fclose(g_logFile);
        g_logFile = nullptr;
    }
    if (g_logCsInit) LeaveCriticalSection(&g_logCs);
}

static void LogMsg(const char* fmt, ...) {
    if (!g_debugLog.load(std::memory_order_acquire)) return;

    char buf[1024] = {};
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    SYSTEMTIME st{};
    GetLocalTime(&st);

    if (g_logCsInit) EnterCriticalSection(&g_logCs);
    if (g_logFile) {
        std::fprintf(g_logFile, "[%02u:%02u:%02u.%03u] %s\n",
                     st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, buf);
        std::fflush(g_logFile);
    }
    if (g_logCsInit) LeaveCriticalSection(&g_logCs);

    if (g_host && g_host->log) {
        std::string line = std::string("[PEO_Settings] ") + buf;
        vise_str_view_t sv{ line.c_str(), line.size() };
        g_host->log(g_host->ctx, VISE_LOG_INFO, sv);
    }
}

// ============================================================================
// Byte-Safe Multi-Key INI Read / Write Helpers
// ============================================================================
static bool BuildIniPath(TargetIni ini, wchar_t* outPath, size_t cap) {
    if (static_cast<uint32_t>(ini) >= INI_COUNT || g_pluginDir[0] == L'\0' || !outPath || cap == 0) {
        return false;
    }
    int n = std::swprintf(outPath, cap, L"%ls%ls", g_pluginDir, kIniFiles[ini]);
    return n > 0 && static_cast<size_t>(n) < cap;
}

static bool ReadFileAllBytes(const wchar_t* path, std::vector<uint8_t>& outBytes) {
    outBytes.clear();
    HANDLE hFile = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER li{};
    if (!GetFileSizeEx(hFile, &li) || li.QuadPart < 0 || li.QuadPart > (4 * 1024 * 1024)) {
        CloseHandle(hFile);
        return false;
    }

    const DWORD sz = static_cast<DWORD>(li.QuadPart);
    outBytes.resize(sz);
    DWORD totalRead = 0;
    while (totalRead < sz) {
        DWORD got = 0;
        if (!ReadFile(hFile, outBytes.data() + totalRead, sz - totalRead, &got, nullptr) || got == 0) {
            CloseHandle(hFile);
            outBytes.clear();
            return false;
        }
        totalRead += got;
    }
    CloseHandle(hFile);
    return true;
}

static bool WriteFileAtomic(const wchar_t* path, const uint8_t* data, size_t len) {
    wchar_t tmpPath[MAX_PATH] = {};
    int n = std::swprintf(tmpPath, MAX_PATH, L"%ls.peotmp", path);
    if (n <= 0 || n >= MAX_PATH) return false;

    HANDLE hFile = CreateFileW(tmpPath, GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    DWORD written = 0;
    BOOL ok = WriteFile(hFile, data, static_cast<DWORD>(len), &written, nullptr);
    if (ok && written == len) {
        FlushFileBuffers(hFile);
    }
    CloseHandle(hFile);

    if (!ok || written != len) {
        DeleteFileW(tmpPath);
        return false;
    }

    if (!MoveFileExW(tmpPath, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmpPath);
        HANDLE hDirect = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                     CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hDirect == INVALID_HANDLE_VALUE) return false;
        DWORD dw = 0;
        BOOL dok = WriteFile(hDirect, data, static_cast<DWORD>(len), &dw, nullptr);
        CloseHandle(hDirect);
        return dok && dw == len;
    }
    return true;
}

static bool FindKeyValueSpan(const std::vector<uint8_t>& bytes, const char* key,
                             size_t& outValStart, size_t& outValEnd) {
    const size_t n = bytes.size();
    const size_t kKeyLen = std::strlen(key);
    size_t pos = 0;
    if (n >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) {
        pos = 3;
    }

    while (pos < n) {
        size_t lineStart = pos;
        size_t lineEnd = pos;
        while (lineEnd < n && bytes[lineEnd] != '\r' && bytes[lineEnd] != '\n') {
            ++lineEnd;
        }
        size_t nextPos = lineEnd;
        if (nextPos < n && bytes[nextPos] == '\r') ++nextPos;
        if (nextPos < n && bytes[nextPos] == '\n') ++nextPos;

        size_t s = lineStart;
        while (s < lineEnd && (bytes[s] == ' ' || bytes[s] == '\t')) ++s;
        if (s < lineEnd && bytes[s] != ';' && bytes[s] != '#' && bytes[s] != '[') {
            const size_t rem = lineEnd - s;
            if (rem > kKeyLen && std::memcmp(bytes.data() + s, key, kKeyLen) == 0) {
                size_t eq = s + kKeyLen;
                while (eq < lineEnd && (bytes[eq] == ' ' || bytes[eq] == '\t')) ++eq;
                if (eq < lineEnd && bytes[eq] == '=') {
                    outValStart = eq + 1;
                    while (outValStart < lineEnd &&
                           (bytes[outValStart] == ' ' || bytes[outValStart] == '\t')) {
                        ++outValStart;
                    }
                    outValEnd = lineEnd;
                    while (outValEnd > outValStart &&
                           (bytes[outValEnd - 1] == ' ' || bytes[outValEnd - 1] == '\t')) {
                        --outValEnd;
                    }
                    return true;
                }
            }
        }
        pos = nextPos;
    }
    return false;
}

static bool ReadIniKeyString(const std::vector<uint8_t>& bytes, const char* key, std::string& outVal) {
    size_t vs = 0, ve = 0;
    if (!FindKeyValueSpan(bytes, key, vs, ve)) return false;
    outVal.assign(reinterpret_cast<const char*>(bytes.data() + vs), ve - vs);
    return true;
}

static void ApplyKeyUpdatesToBytes(std::vector<uint8_t>& bytes, const std::vector<KeyUpdate>& updates) {
    for (const KeyUpdate& u : updates) {
        size_t vs = 0, ve = 0;
        if (FindKeyValueSpan(bytes, u.key, vs, ve)) {
            std::vector<uint8_t> out;
            out.reserve(bytes.size() + u.value.size() + 4);
            out.insert(out.end(), bytes.begin(), bytes.begin() + static_cast<ptrdiff_t>(vs));
            out.insert(out.end(), u.value.begin(), u.value.end());
            out.insert(out.end(), bytes.begin() + static_cast<ptrdiff_t>(ve), bytes.end());
            bytes.swap(out);
        } else {
            if (!bytes.empty() && bytes.back() != '\n' && bytes.back() != '\r') {
                bytes.push_back('\r');
                bytes.push_back('\n');
            }
            const std::string line = std::string(u.key) + "=" + u.value + "\r\n";
            bytes.insert(bytes.end(), line.begin(), line.end());
        }
    }
}

static std::string FormatFloatClean(float v) {
    char buf[48] = {};
    std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(v));
    char* dot = std::strchr(buf, '.');
    if (dot) {
        size_t len = std::strlen(buf);
        while (len > static_cast<size_t>(dot - buf + 2) && buf[len - 1] == '0') {
            buf[--len] = '\0';
        }
    }
    return std::string(buf);
}

static std::string FormatSettingValue(const SettingDef& def, int32_t intVal, float floatVal) {
    switch (def.kind) {
        case KIND_BOOL:
            return (intVal != 0) ? "1" : "0";
        case KIND_INT:
            return std::to_string(intVal);
        case KIND_FLOAT:
            return FormatFloatClean(floatVal);
        case KIND_CHOICE: {
            int32_t idx = intVal;
            if (idx < 0) idx = 0;
            if (idx >= static_cast<int32_t>(def.choiceCount)) {
                idx = static_cast<int32_t>(def.choiceCount) - 1;
            }
            return std::to_string(def.choiceValues[idx]);
        }
    }
    return "0";
}

// ============================================================================
// Initial Value Loader (reads all 5 INIs once at startup)
// ============================================================================
static void LoadInitialValuesFromInis() {
    std::vector<uint8_t> iniBytes[INI_COUNT];
    for (uint32_t i = 0u; i < INI_COUNT; ++i) {
        wchar_t path[MAX_PATH] = {};
        if (BuildIniPath(static_cast<TargetIni>(i), path, MAX_PATH)) {
            ReadFileAllBytes(path, iniBytes[i]);
        }
    }

    // Master debug log initial state: ON if any of the 5 module logs is non-zero
    bool anyLogOn = false;
    for (uint32_t i = 0u; i < ARR_COUNT(kT_MasterLog); ++i) {
        std::string v;
        if (ReadIniKeyString(iniBytes[kT_MasterLog[i].ini], kT_MasterLog[i].key, v)) {
            if (std::strtol(v.c_str(), nullptr, 0) != 0) {
                anyLogOn = true;
                break;
            }
        }
    }
    SetPeoSettingsLogEnabled(anyLogOn);

    g_runtimeRows.clear();
    for (uint32_t t = 0u; t < ARR_COUNT(kAllTabs); ++t) {
        const TabDef& tab = kAllTabs[t];
        for (uint32_t g = 0u; g < tab.groupCount; ++g) {
            const GroupDef& grp = tab.groups[g];
            for (uint32_t r = 0u; r < grp.rowCount; ++r) {
                const SettingDef& def = grp.rows[r];
                RuntimeRow rr{};
                rr.rowId    = 0u;
                rr.def      = &def;
                rr.curInt   = def.iDefault;
                rr.curFloat = def.fDefault;

                if (def.isMasterLogToggle) {
                    rr.curInt = anyLogOn ? 1 : 0;
                } else if (def.targetCount > 0u) {
                    for (uint32_t k = 0u; k < def.targetCount; ++k) {
                        std::string valStr;
                        if (!ReadIniKeyString(iniBytes[def.targets[k].ini], def.targets[k].key, valStr)) {
                            continue;
                        }
                        if (def.kind == KIND_BOOL) {
                            rr.curInt = (std::strtol(valStr.c_str(), nullptr, 0) != 0) ? 1 : 0;
                            if (rr.curInt != 0 || def.targetCount == 1u) break;
                        } else if (def.kind == KIND_INT) {
                            int32_t v = static_cast<int32_t>(std::strtol(valStr.c_str(), nullptr, 0));
                            if (v < def.iMin) v = def.iMin;
                            if (v > def.iMax) v = def.iMax;
                            rr.curInt = v;
                            break;
                        } else if (def.kind == KIND_FLOAT) {
                            char* end = nullptr;
                            float v = std::strtof(valStr.c_str(), &end);
                            if (end != valStr.c_str() && std::isfinite(v)) {
                                if (v < def.fMin) v = def.fMin;
                                if (v > def.fMax) v = def.fMax;
                                rr.curFloat = v;
                            }
                            break;
                        } else if (def.kind == KIND_CHOICE) {
                            int32_t raw = static_cast<int32_t>(std::strtol(valStr.c_str(), nullptr, 0));
                            int32_t foundIdx = def.iDefault;
                            for (uint32_t c = 0u; c < def.choiceCount; ++c) {
                                if (def.choiceValues[c] == raw) {
                                    foundIdx = static_cast<int32_t>(c);
                                    break;
                                }
                            }
                            rr.curInt = foundIdx;
                            break;
                        }
                    }
                }
                g_runtimeRows.push_back(rr);
            }
        }
    }
    g_valuesLoaded = true;
}

// ============================================================================
// Game Language Detection (via VISE native invocation)
// ============================================================================
static bool RefreshGameLanguage(ULONGLONG nowMs, bool force) {
    if (!g_host || !g_host->invoke_native) return false;
    if (!force && g_langInitialized && (nowMs - g_lastLangPollMs) < 10000ULL) return false;
    g_lastLangPollMs = nowMs;

    vise_native_ctx_v1 ctx{};
    ctx.size = sizeof(ctx);
    vise_status_t st = g_host->invoke_native(g_host->ctx, game_lang::HASH_GET_CURRENT_LANGUAGE, &ctx);
    if (st != VISE_OK || ctx.return_count == 0) return false;

    const uint32_t h = static_cast<uint32_t>(ctx.returns[0] & 0xFFFFFFFFULL);
    if (h == 0u && !g_langInitialized) return false;
    if (g_langInitialized && h == g_lastLangHash) return false;

    char iso[32] = {};
    const bool haveIso = (g_gameBase > 0x10000ULL) &&
                         game_lang::ResolveIsoFromEngine(g_gameBase, h, iso, sizeof(iso));
    const bool zh = haveIso ? (game_lang::IsChineseIsoTag(iso) || game_lang::IsChineseLangHash(h))
                            : game_lang::IsChineseLangHash(h);

    const bool changed = (!g_langInitialized || zh != g_isZh);
    g_langInitialized = true;
    g_lastLangHash    = h;
    g_isZh            = zh;
    LogMsg("Game language detected: hash=0x%08X iso='%s' -> %s", h, haveIso ? iso : "", zh ? "zh" : "en");
    return changed;
}

// ============================================================================
// Native VISE Settings Page & Pause Menu Entry
// ============================================================================
static bool IsUiReady() {
    bool ready = false;
    if (g_uiCsInit) EnterCriticalSection(&g_uiCs);
    ready = g_uiReady;
    if (g_uiCsInit) LeaveCriticalSection(&g_uiCs);
    return ready;
}

static int32_t VISE_CALL OnPauseEntrySelect(void* /*user*/, vise_handle_t /*entry*/) {
    vise_status_t (VISE_CALL* fnOpen)(void*, uint32_t) = nullptr;
    void* uiCtx = nullptr;
    uint32_t pageId = 0u;

    if (g_uiCsInit) EnterCriticalSection(&g_uiCs);
    if (g_uiReady && g_ui.settings_page_open && g_pageId != 0u) {
        fnOpen = g_ui.settings_page_open;
        uiCtx  = g_ui.base.ctx;
        pageId = g_pageId;
    }
    if (g_uiCsInit) LeaveCriticalSection(&g_uiCs);

    if (!fnOpen || pageId == 0u) return 0;

    vise_status_t st = fnOpen(uiCtx, pageId);
    if (st == VISE_OK) {
        g_pageOpenedAtMs.store(GetTickCount64(), std::memory_order_release);
        g_pageSessionActive.store(true, std::memory_order_release);
        if (g_wakeEvent) SetEvent(g_wakeEvent);
        LogMsg("Opened native Settings page (pageId=%u)", pageId);
        return 1;
    }
    LogMsg("settings_page_open failed: status=%d (%s)", static_cast<int>(st), vise_status_name(st));
    return 0;
}

static void TeardownUi() {
    g_pageSessionActive.store(false, std::memory_order_release);

    vise_handle_t oldPauseHandle{ 0, 0 };
    uint32_t oldPageId = 0u;
    vise_status_t (VISE_CALL* fnRemove)(void*, uint32_t) = nullptr;
    void* uiCtx = nullptr;

    if (g_uiCsInit) EnterCriticalSection(&g_uiCs);
    if (g_uiReady) {
        fnRemove = g_ui.settings_page_remove;
        uiCtx    = g_ui.base.ctx;
    }
    oldPauseHandle     = g_pauseEntryHandle;
    oldPageId          = g_pageId;
    g_pauseEntryHandle = vise_handle_t{ 0, 0 };
    g_pageId           = 0u;
    g_uiReady          = false;
    for (RuntimeRow& rr : g_runtimeRows) {
        rr.rowId = 0u;
    }
    if (g_uiCsInit) LeaveCriticalSection(&g_uiCs);

    if (g_host && vise_handle_valid(oldPauseHandle) && g_host->unregister_pause_entry) {
        g_host->unregister_pause_entry(g_host->ctx, oldPauseHandle);
    }
    if (fnRemove && oldPageId != 0u) {
        fnRemove(uiCtx, oldPageId);
    }
}

static bool TryRegisterUi() {
    if (IsUiReady()) return true;
    if (!g_host) return false;
    if (!g_valuesLoaded) LoadInitialValuesFromInis();

    if (!g_fnGetGameUiApi) {
        HMODULE hCore = GetModuleHandleW(L"vise_core.dll");
        if (!hCore) return false;
        g_fnGetGameUiApi = reinterpret_cast<FnGetGameUiApi>(
            reinterpret_cast<void*>(GetProcAddress(hCore, "vise_core_get_gameui_api")));
        if (!g_fnGetGameUiApi) {
            LogMsg("vise_core_get_gameui_api not exported by vise_core.dll");
            return false;
        }
    }

    ViseGameUiApi121 localUi{};
    if (!g_fnGetGameUiApi(&localUi, static_cast<uint32_t>(sizeof(localUi)))) {
        return false;
    }
    if (localUi.base.size < offsetof(ViseGameUiApi121, settings_page_open) + sizeof(localUi.settings_page_open) ||
        !localUi.base.ctx || !localUi.settings_page_add || !localUi.settings_page_remove ||
        !localUi.settings_page_tab_add || !localUi.settings_page_group_add ||
        !localUi.settings_page_row_add || !localUi.settings_page_row_poll ||
        !localUi.settings_page_open) {
        LogMsg("GameUI table too small or missing settings_page slots (size=0x%X)", localUi.base.size);
        return false;
    }

    const char* title = g_isZh ? u8"警察生态优化" : "PoliceEcologyOptimize";
    uint32_t pageId = 0u;
    vise_status_t st = localUi.settings_page_add(localUi.base.ctx, title, &pageId);
    if (st != VISE_OK || pageId == 0u) {
        LogMsg("settings_page_add failed: status=%d (%s)", static_cast<int>(st), vise_status_name(st));
        return false;
    }

    std::vector<uint32_t> newRowIds(g_runtimeRows.size(), 0u);
    size_t rowCursor = 0u;
    uint32_t registeredCount = 0u;

    for (uint32_t t = 0u; t < ARR_COUNT(kAllTabs); ++t) {
        const TabDef& tab = kAllTabs[t];
        uint32_t tabId = 0u;
        st = localUi.settings_page_tab_add(localUi.base.ctx, pageId, g_isZh ? tab.nameZh : tab.nameEn, &tabId);
        if (st != VISE_OK || tabId == 0u) {
            LogMsg("settings_page_tab_add failed (tab=%u): status=%d", t, static_cast<int>(st));
            localUi.settings_page_remove(localUi.base.ctx, pageId);
            return false;
        }
        for (uint32_t g = 0u; g < tab.groupCount; ++g) {
            const GroupDef& grp = tab.groups[g];
            uint32_t groupId = 0u;
            st = localUi.settings_page_group_add(localUi.base.ctx, tabId, g_isZh ? grp.nameZh : grp.nameEn, &groupId);
            if (st != VISE_OK || groupId == 0u) {
                LogMsg("settings_page_group_add failed (tab=%u grp=%u): status=%d", t, g, static_cast<int>(st));
                localUi.settings_page_remove(localUi.base.ctx, pageId);
                return false;
            }
            for (uint32_t r = 0u; r < grp.rowCount; ++r) {
                const SettingDef& def = grp.rows[r];
                if (rowCursor >= g_runtimeRows.size()) break;
                const RuntimeRow& rr = g_runtimeRows[rowCursor];

                ViseSettingsRowDescV1 desc{};
                desc.size        = sizeof(ViseSettingsRowDescV1);
                desc.kind        = static_cast<uint32_t>(def.kind);
                desc.label       = g_isZh ? def.labelZh : def.labelEn;
                desc.description = g_isZh ? def.descZh : def.descEn;
                desc.reserved    = 0u;

                if (def.kind == KIND_BOOL) {
                    desc.int_value   = rr.curInt ? 1 : 0;
                    desc.int_default = def.iDefault ? 1 : 0;
                } else if (def.kind == KIND_INT) {
                    desc.int_value   = rr.curInt;
                    desc.int_min     = def.iMin;
                    desc.int_max     = def.iMax;
                    desc.int_step    = def.iStep;
                    desc.int_default = def.iDefault;
                } else if (def.kind == KIND_FLOAT) {
                    desc.float_value   = rr.curFloat;
                    desc.float_min     = def.fMin;
                    desc.float_max     = def.fMax;
                    desc.float_step    = def.fStep;
                    desc.float_default = def.fDefault;
                } else if (def.kind == KIND_CHOICE) {
                    desc.int_value    = rr.curInt;
                    desc.int_min      = 0;
                    desc.int_max      = static_cast<int32_t>(def.choiceCount) - 1;
                    desc.int_step     = 1;
                    desc.int_default  = def.iDefault;
                    desc.choices      = g_isZh ? def.choicesZh : def.choicesEn;
                    desc.choice_count = def.choiceCount;
                }

                uint32_t rowId = 0u;
                st = localUi.settings_page_row_add(localUi.base.ctx, groupId, &desc, &rowId);
                if (st != VISE_OK || rowId == 0u) {
                    LogMsg("settings_page_row_add failed (key=%s): status=%d (%s)",
                           def.labelEn, static_cast<int>(st), vise_status_name(st));
                } else {
                    newRowIds[rowCursor] = rowId;
                    ++registeredCount;
                }
                ++rowCursor;
            }
        }
    }

    vise_handle_t pauseHandle{ 0, 0 };
    if (g_host->register_pause_entry) {
        vise_pause_entry_desc_v1 pdesc{};
        pdesc.size       = sizeof(vise_pause_entry_desc_v1);
        pdesc.flags      = VISE_PAUSE_ENTRY_FLAG_TOP_LEVEL;
        pdesc.label      = vise_str_view_t{ title, std::strlen(title) };
        pdesc.on_select  = &OnPauseEntrySelect;
        pdesc.on_command = nullptr;
        pdesc.user       = nullptr;
        pdesc.icon_kind  = VISE_PAUSE_ICON_DEFAULT;
        vise_status_t pst = g_host->register_pause_entry(g_host->ctx, &pdesc, &pauseHandle);
        if (pst != VISE_OK) {
            LogMsg("register_pause_entry failed: status=%d (%s)", static_cast<int>(pst), vise_status_name(pst));
            localUi.settings_page_remove(localUi.base.ctx, pageId);
            return false;
        }
    }

    if (g_uiCsInit) EnterCriticalSection(&g_uiCs);
    g_ui               = localUi;
    g_pageId           = pageId;
    g_pauseEntryHandle = pauseHandle;
    for (size_t i = 0u; i < g_runtimeRows.size(); ++i) {
        g_runtimeRows[i].rowId = newRowIds[i];
    }
    g_uiReady          = true;
    if (g_uiCsInit) LeaveCriticalSection(&g_uiCs);

    LogMsg("Native Settings page registered OK: title='%s' pageId=%u tabs=%u rows=%u/%zu",
           title, pageId, ARR_COUNT(kAllTabs), registeredCount, g_runtimeRows.size());
    return true;
}

// ============================================================================
// Batched Row Polling, 350ms Debounce & Atomic INI Writer
// ============================================================================
struct PollSample {
    bool    ok;
    int32_t intVal;
    float   floatVal;
};

struct PendingBatch {
    std::vector<KeyUpdate> byIni[INI_COUNT];
    uint32_t               modMask     = 0u;
    ULONGLONG              lastDirtyMs = 0ULL;
};

static void UpsertKeyUpdate(std::vector<KeyUpdate>& list, const char* key, const std::string& val) {
    for (KeyUpdate& u : list) {
        if (std::strcmp(u.key, key) == 0) {
            u.value = val;
            return;
        }
    }
    list.push_back(KeyUpdate{ key, val });
}

static void FlushPendingBatch(PendingBatch& batch) {
    if (batch.modMask == 0u) return;

    for (uint32_t i = 0u; i < INI_COUNT; ++i) {
        if (batch.byIni[i].empty()) continue;
        wchar_t path[MAX_PATH] = {};
        if (BuildIniPath(static_cast<TargetIni>(i), path, MAX_PATH)) {
            std::vector<uint8_t> bytes;
            if (!ReadFileAllBytes(path, bytes)) {
                LogMsg("INI update skipped (missing/unreadable): %ls", kIniFiles[i]);
            } else {
                ApplyKeyUpdatesToBytes(bytes, batch.byIni[i]);
                if (WriteFileAtomic(path, bytes.data(), bytes.size())) {
                    LogMsg("INI updated: %ls (%zu keys)", kIniFiles[i], batch.byIni[i].size());
                } else {
                    LogMsg("INI write FAILED: %ls", kIniFiles[i]);
                }
            }
        }
        batch.byIni[i].clear();
    }

    PeoSettingsCoord::PublishModuleChanged(batch.modMask);
    batch.modMask     = 0u;
    batch.lastDirtyMs = 0ULL;
}

static void PollAllRowsOnce(PendingBatch& batch) {
    std::vector<PollSample> samples;
    size_t rowCount = 0u;

    if (g_uiCsInit) EnterCriticalSection(&g_uiCs);
    if (g_uiReady && g_ui.settings_page_row_poll) {
        rowCount = g_runtimeRows.size();
        samples.resize(rowCount);
        for (size_t i = 0u; i < rowCount; ++i) {
            const uint32_t rowId = g_runtimeRows[i].rowId;
            if (rowId == 0u) continue;
            int32_t iv = 0;
            float   fv = 0.0f;
            int32_t ch = 0;
            if (g_ui.settings_page_row_poll(g_ui.base.ctx, rowId, &iv, &fv, &ch) == VISE_OK) {
                samples[i].ok       = true;
                samples[i].intVal   = iv;
                samples[i].floatVal = fv;
            }
        }
    }
    if (g_uiCsInit) LeaveCriticalSection(&g_uiCs);

    if (samples.empty()) return;

    bool anyChanged       = false;
    bool logToggleChanged = false;
    bool newLogEnabled    = false;

    for (size_t i = 0u; i < rowCount; ++i) {
        if (!samples[i].ok) continue;
        RuntimeRow& rr = g_runtimeRows[i];
        const SettingDef& def = *rr.def;
        bool changed = false;

        if (def.kind == KIND_FLOAT) {
            float fv = samples[i].floatVal;
            if (!std::isfinite(fv)) continue;
            if (fv < def.fMin) fv = def.fMin;
            if (fv > def.fMax) fv = def.fMax;
            if (std::fabs(fv - rr.curFloat) > 1e-4f) {
                rr.curFloat = fv;
                changed = true;
            }
        } else {
            int32_t iv = samples[i].intVal;
            if (def.kind == KIND_BOOL) iv = (iv != 0) ? 1 : 0;
            else if (def.kind == KIND_INT) {
                if (iv < def.iMin) iv = def.iMin;
                if (iv > def.iMax) iv = def.iMax;
            } else if (def.kind == KIND_CHOICE) {
                if (iv < 0) iv = 0;
                if (iv >= static_cast<int32_t>(def.choiceCount)) {
                    iv = static_cast<int32_t>(def.choiceCount) - 1;
                }
            }
            if (iv != rr.curInt) {
                rr.curInt = iv;
                changed = true;
            }
        }

        if (!changed) continue;

        anyChanged = true;
        const std::string valStr = FormatSettingValue(def, rr.curInt, rr.curFloat);
        if (def.isMasterLogToggle) {
            logToggleChanged = true;
            newLogEnabled    = (rr.curInt != 0);
        }
        for (uint32_t k = 0u; k < def.targetCount; ++k) {
            const TargetIni ini = def.targets[k].ini;
            UpsertKeyUpdate(batch.byIni[ini], def.targets[k].key, valStr);
            batch.modMask |= (1u << static_cast<uint32_t>(ini));
        }
        LogMsg("Setting queued: '%s' -> %s (targets=%u)", def.labelEn, valStr.c_str(), def.targetCount);
    }

    if (anyChanged) {
        batch.lastDirtyMs = GetTickCount64();
    }

    if (logToggleChanged) {
        SetPeoSettingsLogEnabled(newLogEnabled);
        if (newLogEnabled) {
            LogMsg("Master debug logging enabled via Settings Page");
        }
    }
}

// ============================================================================
// Event-Driven Settings Poll Worker Thread (0% CPU while page is closed)
// ============================================================================
static DWORD WINAPI SettingsPollThread(LPVOID /*param*/) {
    PendingBatch batch{};
    while (!g_stopRequested.load(std::memory_order_acquire)) {
        HANDLE waitHandles[2] = { g_stopEvent, g_wakeEvent };
        DWORD wr = WaitForMultipleObjects(2, waitHandles, FALSE, INFINITE);
        if (wr == WAIT_OBJECT_0 || wr == WAIT_FAILED ||
            g_stopRequested.load(std::memory_order_acquire)) {
            FlushPendingBatch(batch);
            break;
        }

        ULONGLONG closedSinceMs = 0ULL;
        while (!g_stopRequested.load(std::memory_order_acquire) &&
               g_pageSessionActive.load(std::memory_order_acquire)) {
            PollAllRowsOnce(batch);

            const ULONGLONG now = GetTickCount64();
            if (batch.modMask != 0u && (now - batch.lastDirtyMs) >= 350ULL) {
                FlushPendingBatch(batch);
            }

            const ULONGLONG openedAt = g_pageOpenedAtMs.load(std::memory_order_acquire);
            if ((now - openedAt) >= 1500ULL) {
                bool haveIsOpen = false;
                int32_t isOpen = 0;
                vise_status_t st = VISE_ERR_UNAVAILABLE;

                if (g_uiCsInit) EnterCriticalSection(&g_uiCs);
                if (g_uiReady && g_ui.settings_page_is_open && g_pageId != 0u) {
                    haveIsOpen = true;
                    st = g_ui.settings_page_is_open(g_ui.base.ctx, g_pageId, &isOpen);
                }
                if (g_uiCsInit) LeaveCriticalSection(&g_uiCs);

                if (haveIsOpen && st == VISE_OK && isOpen == 0) {
                    if (closedSinceMs == 0ULL) {
                        closedSinceMs = now;
                    } else if ((now - closedSinceMs) >= 500ULL) {
                        PollAllRowsOnce(batch);
                        FlushPendingBatch(batch);
                        closedSinceMs = 0ULL;
                        g_pageSessionActive.store(false, std::memory_order_release);
                        break;
                    }
                } else {
                    closedSinceMs = 0ULL;
                }
            }

            if (WaitForSingleObject(g_stopEvent, 100) == WAIT_OBJECT_0) {
                FlushPendingBatch(batch);
                break;
            }
        }
        FlushPendingBatch(batch);
    }
    FlushPendingBatch(batch);
    return 0;
}

// ============================================================================
// Script Fiber (registers UI and handles language switching)
// ============================================================================
static void VISE_CALL ScriptFiber(void* /*user*/) {
    LogMsg("ScriptFiber started");
    if (g_host && g_host->target_image) {
        vise_target_image_info_v1 img{};
        img.size = sizeof(img);
        if (g_host->target_image(g_host->ctx, &img) == VISE_OK) {
            g_gameBase = static_cast<uintptr_t>(img.base_address);
            LogMsg("Target image base=0x%llX ts=0x%X",
                   static_cast<unsigned long long>(g_gameBase), img.coff_timestamp);
        }
    }

    RefreshGameLanguage(GetTickCount64(), true);
    ULONGLONG lastTryMs = 0ULL;

    while (!g_stopRequested.load(std::memory_order_acquire)) {
        const ULONGLONG now = GetTickCount64();

        if (!IsUiReady()) {
            if (lastTryMs == 0ULL || (now - lastTryMs) >= 500ULL) {
                lastTryMs = now;
                RefreshGameLanguage(now, false);
                TryRegisterUi();
            }
            if (g_host && g_host->script_wait) {
                g_host->script_wait(g_host->ctx, 250.0);
            }
            continue;
        }

        if (RefreshGameLanguage(now, false)) {
            LogMsg("Language changed -> rebuilding native Settings page");
            TeardownUi();
            TryRegisterUi();
        }

        if (g_host && g_host->script_wait) {
            g_host->script_wait(g_host->ctx, 500.0);
        }
    }

    TeardownUi();
    LogMsg("ScriptFiber exiting");
}

// ============================================================================
// VISE Plugin Entrypoints & DllMain
// ============================================================================
VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info) {
    if (!host || !info) return VISE_ERR_INVALID_ARG;
    if (host->abi_major != VISE_ABI_MAJOR || host->abi_minor < 5 ||
        host->size < offsetof(vise_host_api_v1, return_to_pause_entry) + sizeof(host->return_to_pause_entry)) {
        return VISE_ERR_ABI_MISMATCH;
    }

    g_host = host;
    static const char kName[]   = "PEO_Settings";
    static const char kVer[]    = "1.0.0";
    static const char kAuthor[] = "PEO";
    info->size      = sizeof(*info);
    info->abi_major = VISE_ABI_MAJOR;
    info->abi_minor = 5;
    info->name      = vise_str_view_t{ kName, sizeof(kName) - 1 };
    info->version   = vise_str_view_t{ kVer, sizeof(kVer) - 1 };
    info->author    = vise_str_view_t{ kAuthor, sizeof(kAuthor) - 1 };

    PeoSettingsCoord::Init();
    LoadInitialValuesFromInis();
    LogMsg("PEO_Settings v1.0.0 initialized (rows=%zu, debugLog=%d, log='%s')",
           g_runtimeRows.size(), g_debugLog.load(std::memory_order_acquire) ? 1 : 0, g_logPath);

    g_stopRequested.store(false, std::memory_order_release);
    g_pageSessionActive.store(false, std::memory_order_release);

    g_wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (g_wakeEvent && g_stopEvent) {
        g_pollThread = CreateThread(nullptr, 0, &SettingsPollThread, nullptr, 0, nullptr);
        if (!g_pollThread) {
            LogMsg("WARNING: CreateThread(SettingsPollThread) failed (err=%lu)", GetLastError());
        }
    } else {
        LogMsg("WARNING: CreateEventW failed for settings poll worker (err=%lu)", GetLastError());
    }

    if (host->register_script) {
        vise_status_t st = host->register_script(host->ctx, &ScriptFiber, nullptr, &g_scriptHandle);
        if (st != VISE_OK) {
            LogMsg("register_script failed: status=%d (%s)", static_cast<int>(st), vise_status_name(st));
            return st;
        }
    } else {
        LogMsg("host->register_script unavailable");
        return VISE_ERR_NOT_SUPPORTED;
    }
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host) {
    g_stopRequested.store(true, std::memory_order_release);
    g_pageSessionActive.store(false, std::memory_order_release);
    if (g_stopEvent) SetEvent(g_stopEvent);
    if (g_pollThread) {
        WaitForSingleObject(g_pollThread, 2000);
        CloseHandle(g_pollThread);
        g_pollThread = nullptr;
    }
    if (g_wakeEvent) {
        CloseHandle(g_wakeEvent);
        g_wakeEvent = nullptr;
    }
    if (g_stopEvent) {
        CloseHandle(g_stopEvent);
        g_stopEvent = nullptr;
    }
    if (host && vise_handle_valid(g_scriptHandle) && host->unregister_script) {
        host->unregister_script(host->ctx, g_scriptHandle);
        g_scriptHandle = vise_handle_t{ 0, 0 };
    }
    TeardownUi();
    PeoSettingsCoord::Shutdown();
    LogMsg("PEO_Settings shutdown complete");
    SetPeoSettingsLogEnabled(false);
    g_host = nullptr;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*lpReserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        InitializeCriticalSection(&g_logCs);
        g_logCsInit = true;
        InitializeCriticalSection(&g_uiCs);
        g_uiCsInit = true;
        wchar_t modPath[MAX_PATH] = {};
        DWORD n = GetModuleFileNameW(hModule, modPath, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            wchar_t* slash = std::wcsrchr(modPath, L'\\');
            if (!slash) slash = std::wcsrchr(modPath, L'/');
            if (slash) {
                *(slash + 1) = L'\0';
                std::wcsncpy(g_pluginDir, modPath, MAX_PATH - 1);
                g_pluginDir[MAX_PATH - 1] = L'\0';
            }
        }
        InitLogPath();
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_uiCsInit) {
            DeleteCriticalSection(&g_uiCs);
            g_uiCsInit = false;
        }
        if (g_logCsInit) {
            DeleteCriticalSection(&g_logCs);
            g_logCsInit = false;
        }
    }
    return TRUE;
}
