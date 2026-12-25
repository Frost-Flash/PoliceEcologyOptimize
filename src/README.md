# PoliceEcologyOptimize (PEO) — v1.54 Source

Source tree for the **PoliceEcologyOptimize (PEO) v1.54** ASI mod suite targeting **GTA VI v1.0.2.1** (PE `TimeDateStamp = 1794606036`) on **VODKA + VISE / ViceHook**.

## Directory Structure

```text
PoliceEcologyOptimize_v1.54_Source/
├── build_all.ps1                 # Build all 5 ASI modules in one step
├── common/                       # Shared headers across all modules
│   ├── ArrestCoordination.h      # Cross-mod shared-memory arrest ownership
│   ├── BlueCircleScanner.h       # Coordinated 2D police scanner radio override
│   ├── EntityScriptGuard.h       # Mission / random-event / script-entity filter
│   ├── FastMem.h                 # Cached safe memory reader (script fiber only)
│   ├── GameLanguage.h            # Auto language tracker (zh-CN/zh-TW -> zh, others -> en)
│   ├── MissionGuard.h            # Mission / cutscene / protagonist-swap suspension gate
│   └── NpcWantedReport.h         # Shared CCrimeReport builder with ped/vehicle desc
├── third_party/vise/headers/     # VISE GameUI C ABI headers
├── licenses/                     # Third-party framework licenses (VISE, ViceHook)
├── ArrestNPC/                    # Non-lethal force, Task 0x89 cuffing & cruiser escort
├── callVCPD/                     # Standalone 3D phone VCPD app & virtual-anchor dispatch
├── NpcCrimeReport/               # Civilian crime witnessing, wanted blips & threat clamp
├── PoliceAiFix/                  # Blue-circle anti-shooter combat & direct LOS witnessing
└── PursuitDispatch/              # Pursuit star escalation, quota boost & freeroam cop recruit
```

## Build Requirements

- Windows 10 / 11 (x64)
- MinGW-w64 `g++` (GCC 14+, UCRT64 / Scoop `mingw`)
- PowerShell 5.1+ / PowerShell 7+

## Building

Run from the root of this folder:

```powershell
.\build_all.ps1
```

Each module can also be compiled independently via its own `build.ps1`. Compiled `.asi` files depend only on standard Windows system DLLs (no `libwinpthread-1.dll`).
