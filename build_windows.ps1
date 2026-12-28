$ErrorActionPreference = "Stop"

$RepoRoot  = Split-Path -Parent $MyInvocation.MyCommand.Path
$J2534Dir  = Join-Path $RepoRoot "j2534"
$DpduDir   = Join-Path $RepoRoot "driver_dpdu"
$StudioDir = Join-Path $RepoRoot "studio"
$IncDir    = Join-Path $RepoRoot "include"
$BuildDir  = Join-Path $RepoRoot "build"
$DistDir   = Join-Path $RepoRoot "dist"

New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null
New-Item -ItemType Directory -Force -Path $DistDir  | Out-Null

# Locate LLVM-MinGW / MinGW-w64 if not already in PATH
if (-not (Get-Command "x86_64-w64-mingw32-g++.exe" -ErrorAction SilentlyContinue)) {
    $pkg = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\MartinStorsjo.LLVM-MinGW.UCRT*" -Directory -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($pkg) {
        $bin = Get-ChildItem $pkg.FullName -Recurse -Filter "x86_64-w64-mingw32-g++.exe" | Select-Object -First 1 -ExpandProperty DirectoryName
        if ($bin) { $env:PATH = "$bin;$env:PATH" }
    }
}

Write-Host "[1/6] Building clean-room 32-bit ISO 22900-2 v2.2.0 Tech2Win D-PDU driver (GunkDongleDPDU.dll)..."
& i686-w64-mingw32-windres.exe "$DpduDir\GunkDongleDPDU.rc" -O coff -o "$BuildDir\dpdu_res.o"
if ($LASTEXITCODE -ne 0) { throw "i686 dpdu windres failed" }

& i686-w64-mingw32-gcc.exe -std=c11 -O2 -Wall -Wextra -shared -static "-Wl,--kill-at" `
    "$DpduDir\GunkDongleDPDU.c" `
    "$DpduDir\GunkDongleDPDU.def" `
    "$BuildDir\dpdu_res.o" `
    -ladvapi32 -lkernel32 `
    -o "$BuildDir\GunkDongleDPDU.dll"
if ($LASTEXITCODE -ne 0) { throw "GunkDongleDPDU.dll build failed" }

Write-Host "[2/6] Building 32-bit SAE J2534-1/2 (04.04) GunkDongleJ2534.dll (v2.1.0)..."
& i686-w64-mingw32-windres.exe "$J2534Dir\GunkDongleJ2534.rc" -O coff -o "$BuildDir\j2534_res.o"
if ($LASTEXITCODE -ne 0) { throw "i686 j2534 windres failed" }

& i686-w64-mingw32-gcc.exe -shared -O2 -Wall -static "-Wl,--kill-at" `
    "$J2534Dir\GunkDongleJ2534.c" `
    "$J2534Dir\GunkDongleJ2534.def" `
    "$BuildDir\j2534_res.o" `
    -ladvapi32 -lsetupapi -lkernel32 `
    -o "$BuildDir\GunkDongleJ2534.dll"
if ($LASTEXITCODE -ne 0) { throw "GunkDongleJ2534.dll build failed" }

Write-Host "[3/6] Building 32-bit WOW64 J2534 + Native Tech2Win D-PDU Pre-Flight Probe (GunkDongleJ2534Probe32.exe)..."
& i686-w64-mingw32-gcc.exe -std=c11 -O2 -Wall -static "-Wl,--kill-at" `
    "$J2534Dir\GunkDongleJ2534Probe32.c" `
    "$J2534Dir\GunkDongleJ2534Probe32.def" `
    -ladvapi32 -lkernel32 `
    -o "$BuildDir\GunkDongleJ2534Probe32.exe"
if ($LASTEXITCODE -ne 0) { throw "GunkDongleJ2534Probe32.exe build failed" }

Write-Host "[4/6] Compiling Win32 resources (Multi-size .ico + 32-bit J2534 + 32-bit DPDU + Probe + High-DPI Manifest)..."
Push-Location $StudioDir
try {
    & x86_64-w64-mingw32-windres.exe "studio.rc" -O coff -o "$BuildDir\studio_res.o"
    if ($LASTEXITCODE -ne 0) { throw "x86_64 studio windres failed" }
} finally {
    Pop-Location
}

Write-Host "[5/6] Compiling standalone zero-dependency GunkDongleStudio.exe (v2.1.0)..."
$StudioLibs = @("-lgdiplus", "-lgdi32", "-luser32", "-lkernel32", "-ladvapi32", "-lsetupapi",
                "-lshell32", "-lcomdlg32", "-lcomctl32", "-lole32", "-luuid", "-lshlwapi", "-ldwmapi", "-luxtheme", "-lversion")
& x86_64-w64-mingw32-g++.exe -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter `
    -static -municode -mwindows `
    -I"$StudioDir" -I"$IncDir" `
    "$StudioDir\GunkDongleStudio.cpp" `
    "$BuildDir\studio_res.o" `
    @StudioLibs `
    -o "$BuildDir\GunkDongleStudio.exe"
if ($LASTEXITCODE -ne 0) { throw "GunkDongleStudio.exe build failed" }

Write-Host "[6/6] Compiling commercial Windows installer dist\GunkDongleSetup_v2.1.0.exe..."
Push-Location $StudioDir
try {
    & x86_64-w64-mingw32-windres.exe -DGUNKDONGLE_SETUP_BUILD=1 "studio.rc" -O coff -o "$BuildDir\setup_res.o"
    if ($LASTEXITCODE -ne 0) { throw "x86_64 setup windres failed" }
} finally {
    Pop-Location
}

& x86_64-w64-mingw32-g++.exe -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter `
    -DGUNKDONGLE_SETUP_BUILD=1 -static -municode -mwindows `
    -I"$StudioDir" -I"$IncDir" `
    "$StudioDir\GunkDongleStudio.cpp" `
    "$BuildDir\setup_res.o" `
    @StudioLibs `
    -o "$DistDir\GunkDongleSetup_v2.1.0.exe"
if ($LASTEXITCODE -ne 0) { throw "GunkDongleSetup_v2.1.0.exe build failed" }

Get-ChildItem $BuildDir, $DistDir -File | Where-Object { $_.Extension -in @(".exe", ".dll") } | Select-Object Name, Length | Format-Table -AutoSize
Write-Host "[SUCCESS] Built GunkDongleStudio.exe, GunkDongleSetup_v2.1.0.exe, GunkDongleJ2534.dll, GunkDongleDPDU.dll, and GunkDongleJ2534Probe32.exe cleanly."
