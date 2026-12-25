$ErrorActionPreference = "Stop"

$mods = @("ArrestNPC", "callVCPD", "NpcCrimeReport", "PoliceAiFix", "PursuitDispatch")
foreach ($m in $mods) {
    Write-Host "=== Building $m ==="
    & (Join-Path $PSScriptRoot "$m\build.ps1")
    if ($LASTEXITCODE -ne 0) {
        throw "Failed building $m"
    }
}
Write-Host "All 5 PoliceEcologyOptimize ASI mods built successfully."
