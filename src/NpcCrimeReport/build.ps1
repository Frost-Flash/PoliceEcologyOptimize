$ErrorActionPreference = "Stop"

$srcDir  = $PSScriptRoot
$viseInc = Join-Path $srcDir "..\third_party\vise\headers"
$gppCmd  = Get-Command g++ -ErrorAction SilentlyContinue
$gpp = if ($gppCmd) { $gppCmd.Source }
       elseif (Test-Path "$env:USERPROFILE\scoop\apps\mingw\current\bin\g++.exe") { "$env:USERPROFILE\scoop\apps\mingw\current\bin\g++.exe" }
       elseif (Test-Path "C:\msys64\ucrt64\bin\g++.exe") { "C:\msys64\ucrt64\bin\g++.exe" }
       else { throw "g++ not found. Install MinGW-w64 (GCC 14+) and ensure g++ is in PATH." }

$src = Join-Path $srcDir "NpcCrimeReport.cpp"
$out = Join-Path $srcDir "NpcCrimeReport.asi"

Write-Host "Building $out ..."
& $gpp -std=c++17 -O0 -Wall -Wextra -shared -m64 `
    -I $viseInc `
    -static-libgcc -static-libstdc++ `
    "-Wl,--enable-stdcall-fixup" `
    -o $out $src

if ($LASTEXITCODE -ne 0) { throw "Compilation failed with exit code $LASTEXITCODE" }
$fi = Get-Item $out
$hash = (Get-FileHash $out -Algorithm SHA256).Hash
Write-Host ("Build succeeded: {0} ({1} bytes) SHA256={2}" -f $fi.FullName, $fi.Length, $hash)
