# PoliceEcologyOptimize (PEO)

<img width="1040" height="240" alt="1PEO_LOGO" src="https://github.com/user-attachments/assets/5b15a361-05c1-4149-b84e-ec62af88cf12" />


![Version](https://img.shields.io/badge/Version-v1.56-blue)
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
| **`ArrestNPC`** | Enforces a strict **1–2 star arrest-only policy** (0-star and 3+ star suspects are forbidden; escalating to 3+ stars aborts pre-cuff attempts and switches officers to lethal force). Applies non-lethal force to unarmed/non-firearm suspects (with vehicle-exit combat-style refresh and live-firearm-to-Taser guard), transitions downed targets to guarded medical dispatch (`5–8s` ambulance delay with immediate release on pickup/recovery), executes native paired cuffing (`Task 0x89` / `CTaskArrestPed`), clears wanted state, and escorts cuffed suspects to their own cruiser, a nearby police car, or a dispatched backup unit. |
| **`callVCPD`** | Adds a standalone 3D in-game **911** phone app (`Emercall_icon.png`, `Space` to confirm, `Ctrl` to exit) with three dispatch services: **Police** (patrol unit dispatch), **Fire** (real-fire-only dispatch with a 2.5s "No fire nearby / Try again later" button notice when no active fire is present), and **EMS / Medical** (ambulance dispatch for injured peds and corpses with virtual-anchor cleanup on arrival). Supports in-app cancellation and unified 2D dispatch radio coverage across all three services. |

### Shared Safety & Quality-of-Life Systems (`common/`)

- **Mission & Script Entity Protection (`MissionGuard.h`, `EntityScriptGuard.h`)**: Automatically suspends all modules and restores runtime patches during missions, cutscenes, and protagonist swaps, while isolating mission, permanent, and random-event script NPCs/cops in freeroam (with configurable `filter_pop7_peds`).
- **Cross-Mod Coordination & Performance (`ArrestCoordination.h`, `BlueCircleScanner.h`, `NpcWantedReport.h`, `WantedPersistCoord.h`, `FastMem.h`)**: Coordinates arrest ownership across mods so officers never fight over the same suspect, shares a unified 2D police scanner radio hold across Police/Fire/EMS and blue-circle events, builds consistent `CCrimeReport` entries with ped/vehicle descriptions, persists wanted NPCs at long distances (`2500m` cap), and provides amortized per-entry TTL memory-page caching (`FastMem.h`) to eliminate scan stutters.
- **Automatic Language Detection (`GameLanguage.h`)**: Follows the in-game language automatically—Simplified and Traditional Chinese display Chinese UI/notifications; all other languages display English.

### What's New in v1.56

- **Real-Fire-Only Dispatch (`callVCPD`)**: Removed synthetic fire-anchor spawning when no real fire is nearby (preventing false fire spawns and bystander panic); if no active fire can be marked, the Fire button turns gray with white text showing *"No fire nearby / Try again later"* for `2.5s` before restoring automatically.
- **1-Star Unarmed Non-Lethal Fix (`ArrestNPC`)**: Refreshes non-lethal combat style immediately on `vehicle -> foot` exit (plus a `3s` on-foot refresh) and adds a `500ms`-throttled firearm guard within `45m` that swaps live firearms to Taser (or unarmed), preventing officers from shooting 1-star unarmed suspects with live ammunition.
- **Medical Guard Dispatch & Release Polish (`ArrestNPC`)**: Guards downed non-lethal suspects with a natural `5–8s` ambulance dispatch delay (`AccelerateMedIncidentResponse`) and immediately releases guarding officers as soon as the suspect is loaded into an ambulance, moved away, or recovers.
- **Scan Stutter & Cache Performance Optimization (`FastMem.h`, `NpcCrimeReport`, `PoliceAiFix`, all 5 modules)**: Replaced `VirtualQuery` hot paths with amortized per-entry TTL `fast_mem` caching (`120s` TTL, max 1 eviction/tick), added `120m` zero-native position pre-gating and `PedMetaCache` to eliminate scanning frame spikes.

### Requirements

- **Game**: GTA VI `v1.0.2.1`
- **Loader & Framework**: **VODKA (VodkaContinued)** + **VISE 1.1.0 / ViceHook**
  > The full release package (`PEO1.56_VISE.Ver.zip`) bundles all required framework files (`ViceHook.dll`, `vise_core.dll`, `xinput1_4.dll`, and `profiles`).
- **OS**: Windows 10 / 11 (64-bit). Compiled binaries depend strictly on standard Windows system DLLs (no extra runtime DLLs required).

### Installation (Release Package)

1. Download and extract `PEO1.56_VISE.Ver.zip`.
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
├── common/                       # Shared headers (guards, coordination, scanner, persistence, FastMem, i18n)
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
| **`ArrestNPC`** | 严格执行 **仅允许 1~2 星逮捕**（禁止 0 星与 3 星及以上逮捕；上铐前若目标升至 3 星及以上则立即中止并切换致命武力）。面对徒手/非火器嫌疑人强制启用非致命压制（支持下车瞬间刷新非致命风格与实弹换装电击枪护栏），倒地目标交由看守警员并按 `5~8` 秒自然延迟调度救护车，站立目标执行原生双人上铐（`Task 0x89` / `CTaskArrestPed`）、清除通缉并押送上警车带离现场。 |
| **`callVCPD`** | 在游戏 3D 手机桌面新增独立 **紧急呼叫 / 911** 应用（`Emercall_icon.png`，`Space` 确认、`Ctrl` 退出），提供三项出警服务：**警察**（原生巡逻车调度）、**消防**（仅在存在真实火情时调度，无火情时灰底提示“附近无火情 / 请稍后再试”并于 2.5 秒后恢复）、**医疗**（救护车响应伤员与尸体，到场停稳后清理虚拟锚点）。支持应用内一键取消，三类单位全部纳入 2D 调度电台覆盖。 |

### 跨模块公共护栏与体验优化（`common/`）

- **任务与脚本实体保护（`MissionGuard.h`、`EntityScriptGuard.h`）**：主线任务、过场动画或角色切换期间自动暂停全部模块并无痕还原内存补丁；自由模式下同步过滤任务、常驻及随机事件脚本 NPC/警察（支持通过 `filter_pop7_peds` 按需开关）。
- **跨模块协同与性能优化（`ArrestCoordination.h`、`BlueCircleScanner.h`、`NpcWantedReport.h`、`WantedPersistCoord.h`、`FastMem.h`）**：共享逮捕占用状态防止多模块争抢目标；跨模块统一维护警察/消防/医疗与蓝圈的 2D 调度电台语音；统一构造附带人物/车辆外貌特征的 `CCrimeReport`；统一维护通缉 NPC 的远距离保活（上限 `2500m`）；提供均摊式单条 TTL 内存页缓存（`FastMem.h`）消除高频扫描卡顿。
- **自动跟随游戏语言（`GameLanguage.h`）**：自动读取游戏当前语言设置——简体/繁体中文显示中文界面与提示，其余语言自动切换为英文。

### v1.56 主要更新

- **消防仅限真实火情调度（`callVCPD`）**：移除附近无火情时的虚拟火源锚点（避免虚假火源与惊吓路人）；若周围没有可标记的真实火情，App 内消防按钮变为灰底白字提示 **“附近无火情 / 请稍后再试”**，并在 `2.5` 秒后自动恢复正常按钮。
- **1 星徒手非致命压制修复（`ArrestNPC`）**：警员从载具下车瞬间立即刷新非致命战斗风格（配合徒步 3 秒刷新）并加入 45m 内 500ms 节流武器护栏，自动将实弹火器切换为电击枪或空手，彻底修复 1 星无枪械目标被实弹击倒的问题。
- **医疗看守调度延迟与自动释放优化（`ArrestNPC`）**：为倒地目标的看守医疗事件增加更自然的 `5~8` 秒救护车调度延迟（`AccelerateMedIncidentResponse`），并在目标被救护车拉走、远离现场或恢复起身时立即释放看守警员，防止警员滞留原地。
- **全模块扫描与内存缓存性能优化（`FastMem.h`、`NpcCrimeReport`、`PoliceAiFix` 及全 5 模块）**：以均摊式单条 TTL（120 秒、每 tick 最多淘汰 1 条）的 `fast_mem` 缓存替代 `VirtualQuery` 热点，配合 `120m` 零 Native 坐标预筛与 `PedMetaCache`，消除扫描掉帧卡顿。

### 前置需求

- **游戏版本**：GTA VI `v1.0.2.1`
- **加载器与框架**：**VODKA（VodkaContinued）** + **VISE 1.1.0 / ViceHook**
  > 完整发布包（`PEO1.56_VISE.Ver.zip`）内**已完整附带**所需前置文件（`ViceHook.dll`、`vise_core.dll`、`xinput1_4.dll` 与 `profiles`）。
- **系统环境**：Windows 10 / 11（64 位）。编译产物仅依赖 Windows 系统自带 DLL，无需额外安装运行库。

### 安装方法（发布包）

1. 下载并解压 `PEO1.56_VISE.Ver.zip`。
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
├── common/                       # 公共头文件（任务/脚本护栏、逮捕协同、调度电台、保活、FastMem、多语言等）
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
