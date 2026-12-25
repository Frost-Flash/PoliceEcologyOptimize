# PoliceEcologyOptimize (PEO)

<img width="1040" height="1040" alt="PEO_LOGO" src="https://github.com/user-attachments/assets/8c95d246-4f1e-4f84-90b1-1abeedff7940" />


![Version](https://img.shields.io/badge/Version-v1.54-blue)
![Game](https://img.shields.io/badge/GTA%20VI-v1.0.2.1-orange)
![Platform](https://img.shields.io/badge/Platform-Windows%20x64-lightgrey)
![Framework](https://img.shields.io/badge/Framework-VODKA%20%2B%20VISE%20%2F%20ViceHook-green)

**An external, memory-only police ecosystem overhaul suite for GTA VI (`v1.0.2.1`) — zero game file modifications.**

<p align="center">
  <a href="#english">English</a> •
  <a href="#简体中文">简体中文</a>
</p>

---

<a id="english"></a>

## English

### Overview

**PoliceEcologyOptimize (PEO)** is a 5-module external ASI suite built for **GTA VI `v1.0.2.1`** (PE `TimeDateStamp = 1794606036`) running on **VODKA + VISE / ViceHook**. It enhances ambient law enforcement in freeroam—bringing civilian crime reporting, dynamic pursuit escalation, blue-circle combat fixes, non-lethal arrests with cruiser transport, and a standalone 3D in-game VCPD phone app—while automatically suspending or isolating itself during missions, cutscenes, protagonist swaps, and random events.

### Modules & Features

| Module | Description |
| --- | --- |
| **`NpcCrimeReport`** | Civilians witnessing NPC gunfire, melee brawls, or carjackings report crimes to police. Renders dynamic dual-ring wanted zones & star badges on the map (solid blue while searching, flashing red/blue when spotted) and clamps 1-star unarmed suspects to non-lethal response. |
| **`PursuitDispatch`** | Escalates fleeing NPC suspects from 1 to 5 stars over time, dynamically boosts patrol car dispatch quotas, and unlocks nearby idle cops & stale patrol orders in freeroam so surrounding officers respond to nearby incidents. |
| **`PoliceAiFix`** | Fixes officers ignoring active shooters while inside a blue search circle (smooth native multi-target combat) and adds direct line-of-sight cop witnessing for NPC assaults and gunfire. |
| **`ArrestNPC`** | Applies non-lethal force to unarmed/non-firearm suspects, wakes downed targets, executes native paired cuffing (`Task 0x89` / `CTaskArrestPed`), clears wanted state, and escorts cuffed suspects to their own cruiser, a nearby police car, or a dispatched backup unit. |
| **`callVCPD`** | Adds a standalone 3D in-game **VCPD** phone app (plus optional Contacts shortcut & 2D overlay) for 1–5 star dispatch via underground stealth virtual anchors (keeps the player at 0 stars), alert cancellation, and dispatch radio monitoring mode switching (`Auto` / `ON` / `OFF`). |

### Shared Safety & Quality-of-Life Systems (`common/`)

- **Mission & Script Entity Protection (`MissionGuard.h`, `EntityScriptGuard.h`)**: Automatically suspends all modules and restores runtime patches during missions, cutscenes, and protagonist swaps, while isolating mission, permanent, and random-event script NPCs/cops in freeroam.
- **Cross-Mod Coordination (`ArrestCoordination.h`, `BlueCircleScanner.h`, `NpcWantedReport.h`)**: Coordinates arrest ownership across mods so officers never fight over the same suspect, shares a unified 2D police scanner radio hold across blue-circle events, and builds consistent `CCrimeReport` entries with ped/vehicle descriptions.
- **Automatic Language Detection (`GameLanguage.h`)**: Follows the in-game language automatically—Simplified and Traditional Chinese display Chinese UI/notifications; all other languages display English.

### Requirements

- **Game**: GTA VI `v1.0.2.1`
- **Loader & Framework**: **VODKA** + **VISE / ViceHook**
  > Release packages (`PEO1.54_VISE.Ver.zip`) bundle all required framework files (`ViceHook.dll`, `vise_core.dll`, `xinput1_4.dll`, and `profiles`).
- **OS**: Windows 10 / 11 (64-bit). Compiled binaries depend strictly on standard Windows system DLLs (no extra runtime DLLs required).

### Installation (Release Package)

1. Download and extract `PEO1.54_VISE.Ver.zip`.
2. *(Optional)* Back up your existing `VODKA\plugins\` directory if upgrading from an older version.
3. Open the **`放入VODKA根目录`** folder inside the archive and copy all files and subfolders into your **VODKA root directory**, overwriting when prompted.
4. Verify that `VODKA\plugins\` contains:
   - `ArrestNPC.asi` / `ArrestNPC.ini`
   - `callVCPD.asi` / `callVCPD.ini` / `callVCPD_icon.png`
   - `NpcCrimeReport.asi` / `NpcCrimeReport.ini`
   - `PoliceAiFix.asi` / `PoliceAiFix.ini`
   - `PursuitDispatch.asi` / `PursuitDispatch.ini`
5. Launch the game via VODKA. Every module can be tuned or toggled in its `.ini` file (file checksums are provided in `SHA256SUMS.txt`).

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
├── common/                       # Shared headers (guards, coordination, scanner, i18n)
├── third_party/vise/headers/     # VISE GameUI C ABI headers
├── licenses/                     # Third-party licenses (VISE, ViceHook)
├── ArrestNPC/                    # ArrestNPC.cpp, ArrestNPC.ini, build.ps1
├── callVCPD/                     # callVCPD.cpp, callVCPD.ini, callVCPD_icon.png, build.ps1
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

**PoliceEcologyOptimize（PEO）** 是一套面向 **GTA VI `v1.0.2.1`**（PE `TimeDateStamp = 1794606036`、`VODKA + VISE / ViceHook`）的全内存外挂式警察生态增强套件，**零游戏本体文件修改**。项目由 5 个协同工作的 `.asi` 模块组成，全面增强自由模式下的路人报警、追捕升星与警力增援、蓝圈交火修复、非致命逮捕押送以及独立 3D 手机 VCPD 应用，并在主线任务、过场动画、角色切换与随机事件期间自动暂停或隔离，避免任务异常。

### 模块与核心特色

| 模块 | 功能说明 |
| --- | --- |
| **`NpcCrimeReport`** | 路人目击 NPC 枪击、斗殴或劫车后可自动向警方报案；地图动态显示双环搜捕/追捕区域与星级标识（未目击为蓝色搜索圈，目击后红蓝闪烁追踪），并将 1 星徒手嫌疑人限制为非致命响应。 |
| **`PursuitDispatch`** | NPC 逃逸期间按时长梯度自动升星（1~5 星）并动态提升巡逻车增援配额；自由模式下激活周边闲置警力与陈旧巡逻订单的转派响应，让附近警察及时介入周边案件。 |
| **`PoliceAiFix`** | 修复警察在蓝圈搜捕期间无视周边枪手的问题（原生多目标平滑交火），并增加警察直视目击 NPC 斗殴与开火的即时上报机制。 |
| **`ArrestNPC`** | 面对徒手/非火器嫌疑人优先启用非致命压制，支持拉起倒地目标、执行原生双人上铐动作（`Task 0x89` / `CTaskArrestPed`）、清除通缉状态，并将嫌犯押送至自身警车、附近警车或呼叫增援巡逻车带离现场。 |
| **`callVCPD`** | 在游戏 3D 手机桌面新增独立 **VCPD** 应用（另可选通讯录快捷方式或 2D 覆盖菜单），支持 1~5 级一键报警（通过地下隐身虚拟锚点在原地生成无目标调查蓝圈，玩家保持 0 星）、撤销上报，以及调度电台监听模式切换（自动 / 常开 / 关闭）。 |

### 跨模块公共护栏与体验优化（`common/`）

- **任务与脚本实体保护（`MissionGuard.h`、`EntityScriptGuard.h`）**：主线任务、过场动画或角色切换期间自动暂停全部模块并无痕还原内存补丁；自由模式下同步过滤任务、常驻及随机事件脚本 NPC/警察。
- **跨模块协同（`ArrestCoordination.h`、`BlueCircleScanner.h`、`NpcWantedReport.h`）**：共享逮捕占用状态防止多模块争抢目标；跨模块统一维护蓝圈 2D 调度电台语音；统一构造附带人物/车辆外貌特征的 `CCrimeReport`。
- **自动跟随游戏语言（`GameLanguage.h`）**：自动读取游戏当前语言设置——简体/繁体中文显示中文界面与提示，其余语言自动切换为英文。

### 前置需求

- **游戏版本**：GTA VI `v1.0.2.1`
- **加载器与框架**：**VODKA** + **VISE / ViceHook**
  > 发布压缩包（`PEO1.54_VISE.Ver.zip`）内**已完整附带**所需前置文件（`ViceHook.dll`、`vise_core.dll`、`xinput1_4.dll` 与 `profiles`），无需单独下载。
- **系统环境**：Windows 10 / 11（64 位）。编译产物仅依赖 Windows 系统自带 DLL，无需额外安装运行库。

### 安装方法（发布包）

1. 下载并解压 `PEO1.54_VISE.Ver.zip`。
2. *（可选）* 如曾安装旧版 PEO 或其他插件，建议先备份原有的 `VODKA\plugins\` 文件夹。
3. 打开压缩包内的 **`放入VODKA根目录`** 文件夹，将其中的全部文件与子文件夹复制到你的 **VODKA 根目录**并选择覆盖。
4. 确认 `VODKA\plugins\` 目录下包含以下文件：
   - `ArrestNPC.asi` / `ArrestNPC.ini`
   - `callVCPD.asi` / `callVCPD.ini` / `callVCPD_icon.png`
   - `NpcCrimeReport.asi` / `NpcCrimeReport.ini`
   - `PoliceAiFix.asi` / `PoliceAiFix.ini`
   - `PursuitDispatch.asi` / `PursuitDispatch.ini`
5. 通过 VODKA 正常启动游戏即可生效。各模块开关与参数可在对应的 `.ini` 文件中按需调整（完整 SHA-256 校验值见 `SHA256SUMS.txt`）。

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
├── common/                       # 公共头文件（任务/脚本护栏、逮捕协同、调度电台、多语言等）
├── third_party/vise/headers/     # VISE GameUI C ABI 头文件
├── licenses/                     # 第三方框架许可协议（VISE、ViceHook）
├── ArrestNPC/                    # ArrestNPC.cpp、ArrestNPC.ini、build.ps1
├── callVCPD/                     # callVCPD.cpp、callVCPD.ini、callVCPD_icon.png、build.ps1
├── NpcCrimeReport/               # NpcCrimeReport.cpp、NpcCrimeReport.ini、build.ps1
├── PoliceAiFix/                  # PoliceAiFix.cpp、PoliceAiFix.ini、build.ps1
└── PursuitDispatch/              # PursuitDispatch.cpp、PursuitDispatch.ini、build.ps1
```

### 许可与致谢

- 第三方框架许可文件位于 [`licenses/`](licenses/)（`VISE.txt`、`vicehook.txt`）。
- 基于 **VODKA** 与 **VISE / ViceHook** 生态构建。
