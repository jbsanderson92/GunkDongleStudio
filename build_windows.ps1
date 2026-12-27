$ErrorActionPreference = "Stop"

$RepoRoot  = Split-Path -Parent $MyInvocation.MyCommand.Path
$J2534Dir  = Join-Path $RepoRoot "j2534"
$StudioDir = Join-Path $RepoRoot "studio"
$IncDir    = Join-Path $RepoRoot "include"
$BuildDir  = Join-Path $RepoRoot "build"

New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null

# Locate LLVM-MinGW / MinGW-w64 if not already in PATH
if (-not (Get-Command "x86_64-w64-mingw32-g++.exe" -ErrorAction SilentlyContinue)) {
    $pkg = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\MartinStorsjo.LLVM-MinGW.UCRT*" -Directory -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($pkg) {
        $bin = Get-ChildItem $pkg.FullName -Recurse -Filter "x86_64-w64-mingw32-g++.exe" | Select-Object -First 1 -ExpandProperty DirectoryName
        if ($bin) { $env:PATH = "$bin;$env:PATH" }
    }
}

Write-Host "[1/4] Building 32-bit SAE J2534-1/2 (04.04) GunkDongleJ2534.dll..."
& i686-w64-mingw32-windres.exe "$J2534Dir\GunkDongleJ2534.rc" -O coff -o "$BuildDir\j2534_res.o"
if ($LASTEXITCODE -ne 0) { throw "i686 windres failed" }

& i686-w64-mingw32-gcc.exe -shared -O2 -Wall -static "-Wl,--kill-at" `
    "$J2534Dir\GunkDongleJ2534.c" `
    "$J2534Dir\GunkDongleJ2534.def" `
    "$BuildDir\j2534_res.o" `
    -ladvapi32 -lsetupapi -lkernel32 `
    -o "$BuildDir\GunkDongleJ2534.dll"
if ($LASTEXITCODE -ne 0) { throw "GunkDongleJ2534.dll build failed" }

Write-Host "[2/4] Building 32-bit WOW64 J2534 Live Self-Test Probe (GunkDongleJ2534Probe32.exe)..."
& i686-w64-mingw32-gcc.exe -O2 -Wall -static `
    "$J2534Dir\GunkDongleJ2534Probe32.c" `
    -ladvapi32 -lkernel32 `
    -o "$BuildDir\GunkDongleJ2534Probe32.exe"
if ($LASTEXITCODE -ne 0) { throw "GunkDongleJ2534Probe32.exe build failed" }

Write-Host "[3/4] Compiling Win32 resources (32-bit J2534 DLL + 32-bit Probe + PerMonitorV2 manifest)..."
Push-Location $StudioDir
try {
    & x86_64-w64-mingw32-windres.exe "studio.rc" -O coff -o "$BuildDir\studio_res.o"
    if ($LASTEXITCODE -ne 0) { throw "x86_64 windres failed" }
} finally {
    Pop-Location
}

Write-Host "[4/4] Compiling standalone zero-dependency GunkDongleStudio.exe..."
& x86_64-w64-mingw32-g++.exe -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter `
    -static -municode -mwindows `
    -I"$StudioDir" -I"$IncDir" `
    "$StudioDir\GunkDongleStudio.cpp" `
    "$BuildDir\studio_res.o" `
    -lgdiplus -lgdi32 -luser32 -lkernel32 -ladvapi32 -lsetupapi -lshell32 -lcomdlg32 -lcomctl32 -lole32 -lshlwapi -ldwmapi -luxtheme -lversion `
    -o "$BuildDir\GunkDongleStudio.exe"
if ($LASTEXITCODE -ne 0) { throw "GunkDongleStudio.exe build failed" }

Get-ChildItem $BuildDir -File | Where-Object { $_.Extension -in @(".exe", ".dll") } | Select-Object Name, Length | Format-Table -AutoSize
Write-Host "[SUCCESS] Built GunkDongleStudio.exe, GunkDongleJ2534.dll, and GunkDongleJ2534Probe32.exe cleanly."
