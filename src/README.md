# PoliceEcologyOptimize (PEO)

<img width="1040" height="240" alt="1PEO_LOGO" src="https://github.com/user-attachments/assets/5b15a361-05c1-4149-b84e-ec62af88cf12" />


![Version](https://img.shields.io/badge/Version-v1.55-blue)
![Game](https://img.shields.io/badge/GTA%20VI-v1.0.2.1-orange)
![Platform](https://img.shields.io/badge/Platform-Windows%20x64-lightgrey)
![Framework](https://img.shields.io/badge/Framework-VODKA%20%2B%20VISE%201.1.0%20%2F%20ViceHook-green)

**An external, memory-only police ecosystem overhaul suite for GTA VI (`v1.0.2.1`) — zero game file modifications.**

<p align="center">
  <a href="#english">English</a> •
  <a href="#简体中文">简体中文</a>
</p>

---

<a id="english"></a>

## English

### Overview

**PoliceEcologyOptimize (PEO)** is a 5-module external ASI suite built for **GTA VI `v1.0.2.1`** (PE `TimeDateStamp = 1794606036`) running on **VODKA (VodkaContinued) + VISE 1.1.0 / ViceHook**. It enhances ambient law enforcement in freeroam—bringing civilian crime reporting, dynamic pursuit escalation, blue-circle combat fixes, 1–2 star non-lethal arrests with cruiser transport, and a standalone 3D in-game **911 Emergency Call** phone app (Police, Fire, and EMS)—while automatically suspending or isolating itself during missions, cutscenes, protagonist swaps, and random events.

### Modules & Features

| Module | Description |
| --- | --- |
| **`NpcCrimeReport`** | Civilians witnessing NPC gunfire (including vehicle occupants), real-damage melee brawls, or carjackings report crimes with randomized delays (3–10s) and configurable probability. Renders synchronized dual-ring wanted zones & star badges using real last-known positions and unlocked native dynamic radius expansion (unified flashing red/blue when spotted, holding initial spotted state until first cop sighting), and keeps 1–2 star unarmed suspects eligible for non-lethal arrest. |
| **`PursuitDispatch`** | Escalates fleeing NPC suspects from 1 to 5 stars over time, dynamically boosts patrol car dispatch quotas, and unlocks nearby idle cops & stale patrol orders in freeroam with preset/scripted incident protection (prevents infinite backup loops at gang hideouts). Also persists wanted NPCs up to `2500m`, keeps armed on-foot NPCs from fleeing, and aligns arrest eligibility to 1–2 stars. |
| **`PoliceAiFix`** | Fixes officers ignoring active shooters while inside a blue search circle (smooth native multi-target combat), adds direct line-of-sight cop witnessing for real-damage melee assaults, and adds dedicated 360° auditory gunfire detection (works inside patrol vehicles and across doorways). |
| **`ArrestNPC`** | Enforces a strict **1–2 star arrest-only policy** (0-star and 3+ star suspects are forbidden; escalating to 3+ stars aborts pre-cuff attempts and switches officers to lethal force). Applies non-lethal force to unarmed/non-firearm suspects, wakes downed targets, executes native paired cuffing (`Task 0x89` / `CTaskArrestPed`), clears wanted state, and escorts cuffed suspects to their own cruiser, a nearby police car, or a dispatched backup unit. |
| **`callVCPD`** | Adds a standalone 3D in-game **911** phone app (`Emercall_icon.png`, `Space` to confirm, `Ctrl` to exit) with three dispatch services: **Police** (patrol unit dispatch), **Fire** (4-seat MTL Pumper fire truck with official livery, full emergency lights/siren, and true road-graph navigation-distance spawning/routing), and **EMS / Medical** (ambulance dispatch for injured peds and corpses with virtual-anchor cleanup on arrival). Supports in-app cancellation and unified 2D dispatch radio coverage across all three services. |

### Shared Safety & Quality-of-Life Systems (`common/`)

- **Mission & Script Entity Protection (`MissionGuard.h`, `EntityScriptGuard.h`)**: Automatically suspends all modules and restores runtime patches during missions, cutscenes, and protagonist swaps, while isolating mission, permanent, and random-event script NPCs/cops in freeroam (with configurable `filter_pop7_peds`).
- **Cross-Mod Coordination (`ArrestCoordination.h`, `BlueCircleScanner.h`, `NpcWantedReport.h`, `WantedPersistCoord.h`)**: Coordinates arrest ownership across mods so officers never fight over the same suspect, shares a unified 2D police scanner radio hold across Police/Fire/EMS and blue-circle events, builds consistent `CCrimeReport` entries with ped/vehicle descriptions, and persists wanted NPCs at long distances (`2500m` cap).
- **Automatic Language Detection (`GameLanguage.h`)**: Follows the in-game language automatically—Simplified and Traditional Chinese display Chinese UI/notifications; all other languages display English.

### What's New in v1.55

- **VISE 1.1.0 Upgrade**: Updated the bundled framework prerequisite from older VISE builds to **VISE 1.1.0** on VodkaContinued.
- **911 Emergency Call App Overhaul (`callVCPD` v7.3)**: Rebuilt as a standalone 3D phone app (`Emercall_icon.png`, red splash screen, `Space`/`Ctrl` controls) covering **Police**, **Fire** (4-seat MTL Pumper with official livery, full emergency lightbar/siren, and true road-graph `150m–230m` navigation-distance spawning/routing), and **EMS / Medical** (fixes corpse targeting by clearing stale injury flags and removes virtual anchors on arrival without air-kneeling). All three services are integrated into the 2D dispatch radio.
- **Wanted Zone & Witnessing Overhaul (`NpcCrimeReport`, `PoliceAiFix`)**: Unlocked native dynamic wanted radius expansion with real last-known position centering, unified dual-ring spotted flashing style, initial spotted hold until first cop sighting, randomized witness delays (3–10s) and probability, real-damage melee filtering, and dedicated 360° auditory gunfire cop-witnessing (works inside patrol cars and across doorways).
- **Pursuit Persistence, Armed No-Flee & Gang Hideout Fix (`PursuitDispatch` v1.32)**: Added `2500m` wanted NPC persistence, fixed armed on-foot NPC no-flee behavior using verified GTA VI combat/flee attributes, and protected preset/scripted law incidents from cop reassignment/quota boosts to eliminate infinite backup loops at gang hideouts.
- **1–2 Star Arrest-Only Policy (`ArrestNPC` v2.0.5, `PursuitDispatch`, `NpcCrimeReport`)**: Restricted arrests strictly to 1–2 star suspects across all modules; 3+ star suspects now trigger lethal combat and abort in-progress pre-cuff attempts.

### Requirements

- **Game**: GTA VI `v1.0.2.1`
- **Loader & Framework**: **VODKA (VodkaContinued)** + **VISE 1.1.0 / ViceHook**
  > The full release package (`PEO1.55_VISE.Ver.zip`) bundles all required framework files (`ViceHook.dll`, `vise_core.dll`, `xinput1_4.dll`, and `profiles`). A mod-only package (`PEO1.55_ModOnly.zip`) is also available if you already have VISE 1.1.0 installed.
- **OS**: Windows 10 / 11 (64-bit). Compiled binaries depend strictly on standard Windows system DLLs (no extra runtime DLLs required).

### Installation (Release Package)

1. Download and extract `PEO1.55_VISE.Ver.zip` (or `PEO1.55_ModOnly.zip` if VISE 1.1.0 is already installed).
2. *(Optional)* Back up your existing `VODKA\plugins\` directory if upgrading from an older version.
3. Open the **`放入VODKA根目录`** folder inside the archive and copy all files and subfolders into your **VODKA root directory**, overwriting when prompted.
4. Verify that `VODKA\plugins\` contains:
   - `ArrestNPC.asi` / `ArrestNPC.ini`
   - `callVCPD.asi` / `callVCPD.ini` / `Emercall_icon.png`
   - `NpcCrimeReport.asi` / `NpcCrimeReport.ini`
   - `PoliceAiFix.asi` / `PoliceAiFix.ini`
   - `PursuitDispatch.asi` / `PursuitDispatch.ini`
5. Launch the game via VODKA. Release `.ini` files disable all debug, logging, diagnostic, and test-key options by default; every module can be tuned or toggled in its `.ini` file (file checksums are provided in `SHA256SUMS.txt`).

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
├── build_all.ps1                 # One-click build script for all 5 ASI modules
├── common/                       # Shared headers (guards, coordination, scanner, persistence, i18n)
├── third_party/vise/headers/     # VISE GameUI C ABI headers
├── licenses/                     # Third-party licenses (VISE, ViceHook)
├── ArrestNPC/                    # ArrestNPC.cpp, ArrestNPC.ini, build.ps1
├── callVCPD/                     # callVCPD.cpp, callVCPD.ini, Emercall_icon.png, build.ps1
├── NpcCrimeReport/               # NpcCrimeReport.cpp, NpcCrimeReport.ini, build.ps1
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

**PoliceEcologyOptimize（PEO）** 是一套面向 **GTA VI `v1.0.2.1`**（PE `TimeDateStamp = 1794606036`、`VODKA (VodkaContinued) + VISE 1.1.0 / ViceHook`）的全内存外挂式警察生态增强套件，**零游戏本体文件修改**。项目由 5 个协同工作的 `.asi` 模块组成，全面增强自由模式下的路人报警、追捕升星与警力增援、蓝圈交火修复、1~2 星非致命逮捕押送以及独立 3D 手机 **紧急呼叫（911）** 应用（警察、消防、医疗），并在主线任务、过场动画、角色切换与随机事件期间自动暂停或隔离，避免任务异常。

### 模块与核心特色

| 模块 | 功能说明 |
| --- | --- |
| **`NpcCrimeReport`** | 路人目击 NPC 枪击（含车内开火）、造成实际伤害的近战斗殴或劫车后，按 3~10 秒随机延迟及可调概率自动向警方报案；地图使用真实最后目击位置与原生动态扩散半径显示双环通缉圈及星级标识（未目击为蓝色搜索圈，首次被警目击前保持目击状态，目击后统一红蓝闪烁），并将 1~2 星徒手嫌疑人保持为可非致命逮捕。 |
| **`PursuitDispatch`** | NPC 逃逸期间按时长梯度自动升星（1~5 星）并动态提升巡逻车增援配额；自由模式下激活周边闲置警力与陈旧巡逻订单的转派响应，同时保护预设/脚本警情（防止帮派据点无限补警）。另外支持通缉 NPC 远距离保活（上限 `2500m`）、持械徒步 NPC 不逃跑，并将逮捕许可对齐为仅限 1~2 星。 |
| **`PoliceAiFix`** | 修复警察在蓝圈搜捕期间无视周边枪手的问题（原生多目标平滑交火），增加警察直视目击实际伤害斗殴的上报机制，并独立增强枪击的 360° 听觉目击检测（支持巡逻车内及跨越门口触发）。 |
| **`ArrestNPC`** | 严格执行 **仅允许 1~2 星逮捕**（禁止 0 星与 3 星及以上逮捕；上铐前若目标升至 3 星及以上则立即中止并切换致命武力）。面对徒手/非火器嫌疑人优先启用非致命压制，支持拉起倒地目标、执行原生双人上铐动作（`Task 0x89` / `CTaskArrestPed`）、清除通缉状态，并将嫌犯押送至自身警车、附近警车或呼叫增援巡逻车带离现场。 |
| **`callVCPD`** | 在游戏 3D 手机桌面新增独立 **紧急呼叫 / 911** 应用（`Emercall_icon.png`，`Space` 确认、`Ctrl` 退出），提供三项出警服务：**警察**（原生巡逻车调度）、**消防**（4 座 MTL Pumper 官方涂装消防车，完整警灯警笛，按真实道路导航距离生成与寻路）、**医疗**（救护车响应伤员与尸体，到场停稳后清理虚拟锚点）。支持应用内一键取消，三类单位全部纳入 2D 调度电台覆盖。 |

### 跨模块公共护栏与体验优化（`common/`）

- **任务与脚本实体保护（`MissionGuard.h`、`EntityScriptGuard.h`）**：主线任务、过场动画或角色切换期间自动暂停全部模块并无痕还原内存补丁；自由模式下同步过滤任务、常驻及随机事件脚本 NPC/警察（支持通过 `filter_pop7_peds` 按需开关）。
- **跨模块协同（`ArrestCoordination.h`、`BlueCircleScanner.h`、`NpcWantedReport.h`、`WantedPersistCoord.h`）**：共享逮捕占用状态防止多模块争抢目标；跨模块统一维护警察/消防/医疗与蓝圈的 2D 调度电台语音；统一构造附带人物/车辆外貌特征的 `CCrimeReport`；统一维护通缉 NPC 的远距离保活（上限 `2500m`）。
- **自动跟随游戏语言（`GameLanguage.h`）**：自动读取游戏当前语言设置——简体/繁体中文显示中文界面与提示，其余语言自动切换为英文。

### v1.55 主要更新

- **升级前置至 VISE 1.1.0**：完整发布包前置框架同步升级至 VodkaContinued + **VISE 1.1.0**。
- **911 紧急呼叫应用重构（`callVCPD` v7.3）**：仅保留 3D 手机 App 模式（`Emercall_icon.png` 红色开屏无文字，`Space`/`Ctrl` 操作），内置**警察**、**消防**（4 座 MTL Pumper 官方涂装、完整警灯警笛、`150m~230m` 真实道路导航距离生成与寻路）与**医疗**（修复尸体无法标记问题，到场停稳清理虚拟锚点避免对着空气跪下）三项服务，并全部纳入 2D 调度电台。
- **通缉圈与目击报警升级（`NpcCrimeReport`、`PoliceAiFix`）**：解锁原生动态通缉圈半径并同步真实最后目击位置；统一双环被目击闪烁样式并在首次被警目击前保持目击状态；新增 3~10 秒随机报警延迟与概率开关、近战实际伤害门槛，以及警察 360° 枪击听觉目击（车内与门口均可触发）。
- **远距离保活、持械不逃跑与据点无限补警修复（`PursuitDispatch` v1.32）**：新增通缉 NPC `2500m` 远距离保活；基于已验证的 GTA VI 战斗/逃跑属性修复持械徒步 NPC 不逃跑；保护预设/脚本 `LAW` 警情不被偷警或异常提额，解决帮派据点无限补警问题。
- **仅允许 1~2 星逮捕（`ArrestNPC` v2.0.5、`PursuitDispatch`、`NpcCrimeReport`）**：全模块统一严格限制仅对 1~2 星目标实施逮捕，3 星及以上强制禁止逮捕并切换致命交火（上铐前升至 3 星立即中止）。

### 前置需求

- **游戏版本**：GTA VI `v1.0.2.1`
- **加载器与框架**：**VODKA（VodkaContinued）** + **VISE 1.1.0 / ViceHook**
  > 完整发布包（`PEO1.55_VISE.Ver.zip`）内**已完整附带**所需前置文件（`ViceHook.dll`、`vise_core.dll`、`xinput1_4.dll` 与 `profiles`）；若已自行安装 VISE 1.1.0，也可使用纯 Mod 包（`PEO1.55_ModOnly.zip`）。
- **系统环境**：Windows 10 / 11（64 位）。编译产物仅依赖 Windows 系统自带 DLL，无需额外安装运行库。

### 安装方法（发布包）

1. 下载并解压 `PEO1.55_VISE.Ver.zip`（如已安装 VISE 1.1.0，也可解压 `PEO1.55_ModOnly.zip`）。
2. *（可选）* 如曾安装旧版 PEO 或其他插件，建议先备份原有的 `VODKA\plugins\` 文件夹。
3. 打开压缩包内的 **`放入VODKA根目录`** 文件夹，将其中的全部文件与子文件夹复制到你的 **VODKA 根目录**并选择覆盖。
4. 确认 `VODKA\plugins\` 目录下包含以下文件：
   - `ArrestNPC.asi` / `ArrestNPC.ini`
   - `callVCPD.asi` / `callVCPD.ini` / `Emercall_icon.png`
   - `NpcCrimeReport.asi` / `NpcCrimeReport.ini`
   - `PoliceAiFix.asi` / `PoliceAiFix.ini`
   - `PursuitDispatch.asi` / `PursuitDispatch.ini`
5. 通过 VODKA 正常启动游戏即可生效。发布版 `.ini` 默认已关闭全部调试、日志、诊断与测试热键选项，各模块开关与参数可在对应的 `.ini` 文件中按需调整（完整 SHA-256 校验值见 `SHA256SUMS.txt`）。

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
├── build_all.ps1                 # 一键编译全部 5 个 ASI 模块
├── common/                       # 公共头文件（任务/脚本护栏、逮捕协同、调度电台、保活、多语言等）
├── third_party/vise/headers/     # VISE GameUI C ABI 头文件
├── licenses/                     # 第三方框架许可协议（VISE、ViceHook）
├── ArrestNPC/                    # ArrestNPC.cpp、ArrestNPC.ini、build.ps1
├── callVCPD/                     # callVCPD.cpp、callVCPD.ini、Emercall_icon.png、build.ps1
├── NpcCrimeReport/               # NpcCrimeReport.cpp、NpcCrimeReport.ini、build.ps1
├── PoliceAiFix/                  # PoliceAiFix.cpp、PoliceAiFix.ini、build.ps1
└── PursuitDispatch/              # PursuitDispatch.cpp、PursuitDispatch.ini、build.ps1
```

### 许可与致谢

- 第三方框架许可文件位于 [`licenses/`](licenses/)（`VISE.txt`、`vicehook.txt`）。
- 基于 **VODKA** 与 **VISE / ViceHook** 生态构建。
