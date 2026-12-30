# PoliceEcologyOptimize (PEO)

<img width="1040" height="240" alt="1PEO_LOGO" src="https://github.com/user-attachments/assets/5b15a361-05c1-4149-b84e-ec62af88cf12" />


![Version](https://img.shields.io/badge/Version-v1.57-blue)
![Game](https://img.shields.io/badge/GTA%20VI-v1.0.2.1-orange)
![Platform](https://img.shields.io/badge/Platform-Windows%20x64-lightgrey)
![Framework](https://img.shields.io/badge/Framework-VODKA%20%2B%20VISE%201.2.2%20%2F%20ViceHook-green)

**An external, memory-only police ecosystem overhaul suite for GTA VI (`v1.0.2.1`) — zero game file modifications.**

<p align="center">
  <a href="#english">English</a> •
  <a href="#简体中文">简体中文</a>
</p>

---

<a id="english"></a>

## English

### Overview

**PoliceEcologyOptimize (PEO)** is a 6-module external ASI suite built for **GTA VI `v1.0.2.1`** (PE `TimeDateStamp = 1794606036`) running on **VODKA (VodkaContinued) + VISE 1.2.2 / ViceHook**. It enhances ambient law enforcement in freeroam—bringing civilian crime reporting, dynamic pursuit escalation, blue-circle combat fixes, 1–2 star non-lethal arrests with cruiser transport, a standalone 3D in-game **911 Emergency Call** phone app (Police, Fire, and EMS), and a native Pause Menu settings page—while automatically suspending or isolating itself during missions, cutscenes, protagonist swaps, and random events.

### Modules & Features

| Module | Description |
| --- | --- |
| **`PEO_Settings`** | Native Pause Menu settings page (*"PoliceEcologyOptimize"* / *"警察生态优化"*) with live hot-reload, debounced INI writeback (UTF-8 with BOM), bilingual UI, strict `filter_pop7_peds` toggle, and one-click master log switch (default off). |
| **`NpcCrimeReport`** | Civilians witnessing NPC gunfire (including vehicle occupants), real-damage melee brawls, or carjackings report crimes with randomized delays (3–10s) and configurable probability. Renders native dual-ring wanted zones using real last-known positions and unlocked dynamic radius expansion (unified flashing red/blue when spotted, native dual-red search circle when out of sight via `0xBA51183D`/`0x914F7B04` + `0x291894AD`, **3D map building-occluded** via `shapeType=3`), simplified HUD notification toggle (`0=off, 1=native HUD`), and keeps 1–2 star unarmed suspects eligible for non-lethal arrest. |
| **`PursuitDispatch`** | Escalates fleeing NPC suspects from 1 to 5 stars over time, dynamically boosts patrol car dispatch quotas, and unlocks nearby idle cops & stale patrol orders in freeroam with preset/scripted incident protection. Includes conservative wanted-NPC persistence defaults (`persist_load_collision=0`, `persist_max_count=1`, `180–500m`, `90s` cap), cross-script safe entity release (`SafeEntityRelease.h`), test-vehicle lifecycle cleanup, armed on-foot NPC no-flee, and 1–2 star arrest eligibility alignment. |
| **`PoliceAiFix`** | Fixes officers ignoring active shooters while inside a blue search circle (smooth native multi-target combat), adds direct line-of-sight cop witnessing for real-damage melee assaults, and adds dedicated 360° auditory gunfire detection (works inside patrol vehicles and across doorways). |
| **`ArrestNPC`** | Enforces a strict **1–2 star arrest-only policy** (0-star and 3+ star suspects are forbidden; escalating to 3+ stars aborts pre-cuff attempts and switches officers to lethal force). Applies non-lethal force to unarmed/non-firearm suspects (with vehicle-exit combat-style refresh and live-firearm-to-Taser guard), transitions downed targets to guarded medical dispatch (`5–8s` ambulance delay with immediate release on pickup/recovery), executes native paired cuffing (`Task 0x89` / `CTaskArrestPed`), clears wanted state, escorts cuffed suspects to cruisers, and uses cross-script safe entity release. |
| **`callVCPD`** | Adds a standalone 3D in-game **911** phone app (`Emercall_icon.png`, `Space` to confirm, `Ctrl` to exit) with three dispatch services: **Police**, **Fire** (real-fire-only dispatch with a 2.5s *"No fire nearby / Try again later"* notice), and **EMS / Medical** (ambulance dispatch for injured peds and corpses with virtual-anchor cleanup on arrival). Supports in-app cancellation, cross-script safe entity release, and unified 2D dispatch radio coverage. |

### Shared Safety & Quality-of-Life Systems (`common/`)

- **Mission & Script Entity Protection (`MissionGuard.h`, `EntityScriptGuard.h`)**: Automatically suspends all modules and restores runtime patches during missions, cutscenes, and protagonist swaps, while isolating mission, permanent, and random-event script NPCs/cops in freeroam (with configurable `filter_pop7_peds`).
- **Cross-Script Safe Release (`SafeEntityRelease.h`)**: Cold-path fallback invoked only when native `SET_*_AS_NO_LONGER_NEEDED` silently fails across VISE script threads; detaches `POPTYPE_MISSION (7)` entities via `CEntity::ReleaseFromScript` (`RVA 0x05253D10`) under the native lock with zero hot-path overhead.
- **Cross-Mod Coordination & Performance (`ArrestCoordination.h`, `BlueCircleScanner.h`, `NpcWantedReport.h`, `WantedPersistCoord.h`, `PeoSettingsCoord.h`, `FastMem.h`)**: Coordinates arrest ownership, unified 2D police scanner radio hold, consistent `CCrimeReport` entries, wanted-NPC persistence slots, live settings hot-reload signaling, and amortized TTL memory-page caching (`FastMem.h`).
- **Automatic Language Detection (`GameLanguage.h`)**: Follows the in-game language automatically—Simplified and Traditional Chinese display Chinese UI/notifications; all other languages display English.

### What's New in v1.57

- **Native Pause Menu Settings (`PEO_Settings.asi`)**: Added an in-game Pause Menu page (*PoliceEcologyOptimize* / *警察生态优化*) supporting hot-reload, debounced UTF-8 BOM INI writeback, strict `popType=7` filtering, and a one-click master log toggle.
- **VISE 1.2.2 Runtime Upgrade**: Bundled the latest VISE 1.2.2 runtime (`ViceHook.dll`, `vise_core.dll`, `xinput1_4.dll`, and updated `profiles`) and standardized all `.ini` files to `UTF-8 with BOM`.
- **Native Dual-Red Search Circle & 3D Map Occlusion (`NpcCrimeReport`)**: Switched out-of-sight NPC search circles to the native player dual-red style (`0xBA51183D` / `0x914F7B04` + `0x291894AD`), enabled 3D building depth occlusion (`RadiusBlipTarget` `shapeType=3`, `z=2000.0f`), and simplified notifications to a clean native HUD toggle (*"他人犯罪行为已被上报"*).
- **World Texture/LOD Streaming Fix & Safe Entity Release (`SafeEntityRelease.h`, `PursuitDispatch`, `ArrestNPC`, `callVCPD`)**: Lowered persistence defaults to eliminate freeroam LOD/streaming pressure (`persist_load_collision=0`, `persist_max_count=1`, `persist_min_distance=180.0`, `persist_max_distance=500.0`, `persist_max_duration_sec=90`), fixed cross-script silent failure of `SET_*_AS_NO_LONGER_NEEDED` via `CEntity::ReleaseFromScript`, and fixed test-vehicle mission-entity leakage and timeout exemption.
- **Combat, Arrest & Stability Fixes**: Improved wanted-NPC flee recovery & ambulance stretcher cleanup, preserved wanted state during ragdoll knockdowns, reworked the `PageDown` test spawn into an invincible armed rampage NPC toggle, hardened stale `C4A` slot recovery after gang firefights, and reduced scan overhead for steadier frame pacing.

### Requirements

- **Game**: GTA VI `v1.0.2.1`
- **Loader & Framework**: **VODKA (VodkaContinued)** + **VISE 1.2.2 / ViceHook**
  > The full release package (`PEO1.57_VISE.Ver.zip`) bundles all required framework files (`ViceHook.dll`, `vise_core.dll`, `xinput1_4.dll`, and `profiles`).
- **OS**: Windows 10 / 11 (64-bit). Compiled binaries depend strictly on standard Windows system DLLs (no extra runtime DLLs required).

### Installation (Release Package)

1. Download and extract `PEO1.57_VISE.Ver.zip`.
2. *(Optional)* Back up your existing `VODKA\plugins\` directory if upgrading from an older version.
3. Open the **`放入VODKA根目录`** folder inside the archive and copy all files and subfolders into your **VODKA root directory**, overwriting when prompted.
4. Verify that `VODKA\plugins\` contains:
   - `ArrestNPC.asi` / `ArrestNPC.ini`
   - `callVCPD.asi` / `callVCPD.ini` / `Emercall_icon.png`
   - `NpcCrimeReport.asi` / `NpcCrimeReport.ini`
   - `PEO_Settings.asi`
   - `PoliceAiFix.asi` / `PoliceAiFix.ini`
   - `PursuitDispatch.asi` / `PursuitDispatch.ini`
5. Launch the game via VODKA. Release `.ini` files disable all debug, logging, diagnostic, and test-key options by default; every module can be tuned in-game via the **PoliceEcologyOptimize** pause menu page or directly in its `.ini` file (file checksums are provided in `SHA256SUMS.txt`).

### Building from Source

#### Prerequisites
- Windows 10 / 11 (x64)
- **MinGW-w64 `g++`** (GCC 14+, e.g. Scoop `mingw` or MSYS2 UCRT64)
- PowerShell 5.1+ / PowerShell 7+

#### Compile All Modules
```powershell
.\build_all.ps1
```
Each module can also be built independently via its own `build.ps1`.

### Repository Structure

```text
PoliceEcologyOptimize/
├── build_all.ps1                 # One-click build script for all 6 ASI modules
├── common/                       # Shared headers (guards, coordination, scanner, persistence, SafeEntityRelease, FastMem, i18n)
├── third_party/vise/headers/     # VISE GameUI C ABI headers
├── licenses/                     # Third-party licenses (VISE, ViceHook)
├── ArrestNPC/                    # ArrestNPC.cpp, ArrestNPC.ini, build.ps1
├── callVCPD/                     # callVCPD.cpp, callVCPD.ini, Emercall_icon.png, build.ps1
├── NpcCrimeReport/               # NpcCrimeReport.cpp, NpcCrimeReport.ini, build.ps1
├── PEO_Settings/                 # PEO_Settings.cpp, build.ps1
├── PoliceAiFix/                  # PoliceAiFix.cpp, PoliceAiFix.ini, build.ps1
└── PursuitDispatch/              # PursuitDispatch.cpp, PursuitDispatch.ini, build.ps1
```

### Licenses & Credits

- Third-party framework licenses are located in [`licenses/`](licenses/) (`VISE.txt`, `vicehook.txt`).
- Built for the **VISE / ViceHook** ecosystem on **VODKA**.

---

<a id="简体中文"></a>

## 简体中文

### 项目简介

**PoliceEcologyOptimize（PEO）** 是一套面向 **GTA VI `v1.0.2.1`**（PE `TimeDateStamp = 1794606036`、`VODKA (VodkaContinued) + VISE 1.2.2 / ViceHook`）的全内存外挂式警察生态增强套件，**零游戏本体文件修改**。项目由 6 个协同工作的 `.asi` 模块组成，全面增强自由模式下的路人报警、追捕升星与警力增援、蓝圈交火修复、1~2 星非致命逮捕押送、独立 3D 手机 **紧急呼叫（911）** 应用（警察、消防、医疗）以及原生暂停菜单设置页，并在主线任务、过场动画、角色切换与随机事件期间自动暂停或隔离，避免任务异常。

### 模块与核心特色

| 模块 | 功能说明 |
| --- | --- |
| **`PEO_Settings`** | 原生暂停菜单设置页（“警察生态优化” / *PoliceEcologyOptimize*），支持游戏内热更改、防抖回写 UTF-8 BOM `.ini`、中英文自动跟随、严格模式 `filter_pop7_peds` 开关及一键总日志开关（默认关）。 |
| **`NpcCrimeReport`** | 路人目击 NPC 枪击（含车内开火）、造成实际伤害的近战斗殴或劫车后，按 3~10 秒随机延迟及可调概率自动向警方报案；地图使用真实最后目击位置与原生动态扩散半径显示双环通缉圈（被目击时红蓝闪烁，脱离视野后使用原生双层红圈 `0xBA51183D`/`0x914F7B04` + `0x291894AD`，并启用 **3D 地图建筑深度遮挡** `shapeType=3`），屏幕提示精简为原生 HUD 开关（“他人犯罪行为已被上报”），并将 1~2 星徒手嫌疑人保持为可非致命逮捕。 |
| **`PursuitDispatch`** | NPC 逃逸期间按时长梯度自动升星（1~5 星）并动态提升巡逻车增援配额；自由模式下激活周边闲置警力与陈旧巡逻订单的转派响应，同时保护预设/脚本警情。保活默认参数已保守调优（`persist_load_collision=0`、`persist_max_count=1`、`180~500m`、`90s` 超时），接入跨脚本安全卸载（`SafeEntityRelease.h`）并修复测试车辆漏管泄漏。 |
| **`PoliceAiFix`** | 修复警察在蓝圈搜捕期间无视周边枪手的问题（原生多目标平滑交火），增加警察直视目击实际伤害斗殴的上报机制，并独立增强枪击的 360° 听觉目击检测（支持巡逻车内及跨越门口触发）。 |
| **`ArrestNPC`** | 严格执行 **仅允许 1~2 星逮捕**（禁止 0 星与 3 星及以上逮捕；上铐前若目标升至 3 星及以上则立即中止并切换致命武力）。面对徒手/非火器嫌疑人强制启用非致命压制（支持下车瞬间刷新非致命风格与实弹换装电击枪护栏），倒地目标交由看守警员并按 `5~8` 秒自然延迟调度救护车，站立目标执行原生双人上铐（`Task 0x89` / `CTaskArrestPed`）、清除通缉并押送上警车带离现场，接入跨脚本安全卸载。 |
| **`callVCPD`** | 在游戏 3D 手机桌面新增独立 **紧急呼叫 / 911** 应用（`Emercall_icon.png`，`Space` 确认、`Ctrl` 退出），提供三项出警服务：**警察**（原生巡逻车调度）、**消防**（仅在存在真实火情时调度，无火情时灰底提示“附近无火情 / 请稍后再试”并于 2.5 秒后恢复）、**医疗**（救护车响应伤员与尸体，到场停稳后清理虚拟锚点）。支持应用内一键取消、跨脚本安全卸载及 2D 调度电台覆盖。 |

### 跨模块公共护栏与体验优化（`common/`）

- **任务与脚本实体保护（`MissionGuard.h`、`EntityScriptGuard.h`）**：主线任务、过场动画或角色切换期间自动暂停全部模块并无痕还原内存补丁；自由模式下同步过滤任务、常驻及随机事件脚本 NPC/警察（支持通过 `filter_pop7_peds` 按需开关）。
- **跨脚本安全卸载（`SafeEntityRelease.h`）**：仅在冷路径（原生 `SET_*_AS_NO_LONGER_NEEDED` 未清零句柄时）触发，在原生锁下调用 `CEntity::ReleaseFromScript`（`RVA 0x05253D10`）安全释放 `POPTYPE_MISSION (7)` 实体，正常游玩零热路径开销。
- **跨模块协同与性能优化（`ArrestCoordination.h`、`BlueCircleScanner.h`、`NpcWantedReport.h`、`WantedPersistCoord.h`、`PeoSettingsCoord.h`、`FastMem.h`）**：共享逮捕占用状态、统一 2D 调度电台语音、统一构造 `CCrimeReport`、通缉保活协调、设置热重载同步及均摊式 TTL 内存页缓存（`FastMem.h`）。
- **自动跟随游戏语言（`GameLanguage.h`）**：自动读取游戏当前语言设置——简体/繁体中文显示中文界面与提示，其余语言自动切换为英文。

### v1.57 主要更新

- **原生暂停菜单设置页（`PEO_Settings.asi`）**：新增“警察生态优化”原生设置页，支持游戏内热更改、防抖回写 UTF-8 BOM `.ini`、严格模式开关与一键总日志开关。
- **前置升级至 VISE 1.2.2**：整合最新 VISE 1.2.2 运行时（`ViceHook.dll`、`vise_core.dll`、`xinput1_4.dll` 与 `profiles`），全部 `.ini` 统一为 `UTF-8 with BOM`。
- **原生双层红圈与 3D 地图遮挡（`NpcCrimeReport`）**：脱离警察视野的搜索圈改为调用玩家原生双层红圈样式（`0xBA51183D` / `0x914F7B04` + `0x291894AD`），启用 3D 地图建筑深度遮挡（`RadiusBlipTarget` `shapeType=3`、`z=2000.0f`），并精简屏幕提示为原生 HUD 开关（“他人犯罪行为已被上报”）。
- **LOD/纹理流式优化与跨脚本安全卸载（`SafeEntityRelease.h`、`PursuitDispatch`、`ArrestNPC`、`callVCPD`）**：下调远距保活默认值（`persist_load_collision=0`、`persist_max_count=1`、`180~500m`、`90s` 超时），修复 `SET_*_AS_NO_LONGER_NEEDED` 在 VISE 下的跨脚本静默失效，并修复测试生成车辆永久滞留与超时豁免问题。
- **战斗、逮捕与稳定性修复**：优化被通缉路人脱离后静止/救护车抬担架异常，修复 ragdoll 误清通缉，重做 `PageDown` 测试 NPC 为无敌持枪开关模式，改进帮派火拼后异常 `C4A` 槽位回收，并进一步降低扫描开销以稳定帧率。

### 前置需求

- **游戏版本**：GTA VI `v1.0.2.1`
- **加载器与框架**：**VODKA（VodkaContinued）** + **VISE 1.2.2 / ViceHook**
  > 完整发布包（`PEO1.57_VISE.Ver.zip`）内**已完整附带**所需前置文件（`ViceHook.dll`、`vise_core.dll`、`xinput1_4.dll` 与 `profiles`）。
- **系统环境**：Windows 10 / 11（64 位）。编译产物仅依赖 Windows 系统自带 DLL，无需额外安装运行库。

### 安装方法（发布包）

1. 下载并解压 `PEO1.57_VISE.Ver.zip`。
2. *（可选）* 如曾安装旧版 PEO 或其他插件，建议先备份原有的 `VODKA\plugins\` 文件夹。
3. 打开压缩包内的 **`放入VODKA根目录`** 文件夹，将其中的全部文件与子文件夹复制到你的 **VODKA 根目录**并选择覆盖。
4. 确认 `VODKA\plugins\` 目录下包含以下文件：
   - `ArrestNPC.asi` / `ArrestNPC.ini`
   - `callVCPD.asi` / `callVCPD.ini` / `Emercall_icon.png`
   - `NpcCrimeReport.asi` / `NpcCrimeReport.ini`
   - `PEO_Settings.asi`
   - `PoliceAiFix.asi` / `PoliceAiFix.ini`
   - `PursuitDispatch.asi` / `PursuitDispatch.ini`
5. 通过 VODKA 正常启动游戏即可生效。发布版 `.ini` 默认已关闭全部调试、日志、诊断与测试热键选项，可在暂停菜单“警察生态优化”或对应 `.ini` 文件中按需调整（完整 SHA-256 校验值见 `SHA256SUMS.txt`）。

### 从源码编译

#### 编译环境
- Windows 10 / 11（64 位）
- **MinGW-w64 `g++`**（GCC 14+，如 Scoop `mingw` 或 MSYS2 UCRT64）
- PowerShell 5.1+ / PowerShell 7+

#### 一键编译全部模块
```powershell
.\build_all.ps1
```
每个模块也可以通过各自目录内的 `build.ps1` 单独编译。

### 仓库目录结构

```text
PoliceEcologyOptimize/
├── build_all.ps1                 # 一键编译全部 6 个 ASI 模块
├── common/                       # 公共头文件（任务/脚本护栏、逮捕协同、调度电台、保活、SafeEntityRelease、FastMem、多语言等）
├── third_party/vise/headers/     # VISE GameUI C ABI 头文件
├── licenses/                     # 第三方框架许可协议（VISE、ViceHook）
├── ArrestNPC/                    # ArrestNPC.cpp、ArrestNPC.ini、build.ps1
├── callVCPD/                     # callVCPD.cpp、callVCPD.ini、Emercall_icon.png、build.ps1
├── NpcCrimeReport/               # NpcCrimeReport.cpp、NpcCrimeReport.ini、build.ps1
├── PEO_Settings/                 # PEO_Settings.cpp、build.ps1
├── PoliceAiFix/                  # PoliceAiFix.cpp、PoliceAiFix.ini、build.ps1
└── PursuitDispatch/              # PursuitDispatch.cpp、PursuitDispatch.ini、build.ps1
```

### 许可与致谢

- 第三方框架许可文件位于 [`licenses/`](licenses/)（`VISE.txt`、`vicehook.txt`）。
- 基于 **VODKA** 与 **VISE / ViceHook** 生态构建。
