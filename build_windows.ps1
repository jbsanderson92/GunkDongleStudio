$ErrorActionPreference = "Stop"

$RepoRoot  = Split-Path -Parent $MyInvocation.MyCommand.Path
$J2534Dir  = Join-Path $RepoRoot "j2534"
$DpduDir   = Join-Path $RepoRoot "driver_dpdu"
$StudioDir = Join-Path $RepoRoot "studio"
$Gunk68kDir= Join-Path $RepoRoot "gunk68k"
$IncDir    = Join-Path $RepoRoot "include"
$BuildDir  = Join-Path $RepoRoot "build"
$DistDir   = Join-Path $RepoRoot "dist"

New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null
New-Item -ItemType Directory -Force -Path $DistDir  | Out-Null

# Gracefully close any running tray instance of DongleSuite93BLS.exe / GunkDongleStudio.exe / Gunk68K.exe before linking
Stop-Process -Name "DongleSuite93BLS" -Force -ErrorAction SilentlyContinue
Stop-Process -Name "GunkDongleStudio" -Force -ErrorAction SilentlyContinue
Stop-Process -Name "Gunk68K" -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 150

# [0/6] Clean-Room Pre-Publish Scanner (zero OEM .gbf/.utl/ROMs/WADs/$27 tables/Duke3D/Private Shop paths)
Write-Host "[0/6] Running Clean-Room & Commercial IP Pre-Publish Scanner..."
$ForbiddenExts = @(".gbf", ".utl", ".jar", ".wad", ".grp", ".phd", ".gbc", ".gb")
$ForbiddenNames = @("rfile000.000", "tech2.bin", "eprom.bin", "sas.bin", "sec_vault.bin", "sec_tables.bin", "dllsecurity_tables.h", "saabofflinesas.h", "buildlic.txt")
$SrcScanDirs = @($StudioDir, $Gunk68kDir, $IncDir, $J2534Dir, $DpduDir)
foreach ($sd in $SrcScanDirs) {
    if (-not (Test-Path $sd)) { continue }
    $badFiles = Get-ChildItem -Path $sd -Recurse -File | Where-Object {
        ($_.Extension.ToLowerInvariant() -in $ForbiddenExts) -or
        ($_.Name.ToLowerInvariant() -in $ForbiddenNames) -or
        ($_.Name -match "(?i)duke3d|buildlic|wizard_cim_reman_private")
    }
    if ($badFiles) {
        throw ("CLEAN-ROOM VIOLATION: Forbidden file(s) in source tree: " + (($badFiles | Select-Object -ExpandProperty FullName) -join ", "))
    }
}
$privPathHits = Select-String -Path "$StudioDir\*.cpp","$StudioDir\*.h","$StudioDir\*.c","$Gunk68kDir\*.cpp","$Gunk68kDir\*.h","$IncDir\*.h" -Pattern "GunkDiag_Private_Shop|dllsecurity_tables" -ErrorAction SilentlyContinue
if ($privPathHits) {
    throw ("CLEAN-ROOM VIOLATION: Private shop reference found in Studio source: " + (($privPathHits | ForEach-Object { "$($_.Path):$($_.LineNumber)" }) -join ", "))
}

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

Write-Host "[5/6] Compiling standalone zero-dependency GunkDongleStudio.exe (v2.4.6)..."
& x86_64-w64-mingw32-gcc.exe -std=c11 -O2 -Wall -Wextra -Wno-unused-parameter `
    -finput-charset=UTF-8 -fexec-charset=UTF-8 `
    -I"$StudioDir" -I"$IncDir" `
    -c "$StudioDir\cim_nvm_93lc66.c" `
    -o "$BuildDir\cim_nvm_93lc66.o"
if ($LASTEXITCODE -ne 0) { throw "cim_nvm_93lc66.c build failed" }

$StudioSources = @(
    "$StudioDir\GunkDongleStudio.cpp",
    "$StudioDir\tcm_aw55_codec.cpp",
    "$StudioDir\cim_93lc66_codec.cpp",
    "$StudioDir\dtc_decoder.cpp",
    "$StudioDir\studio_sec_local.cpp",
    "$StudioDir\studio_globaltis_import.cpp",
    "$StudioDir\studio_garage.cpp",
    "$StudioDir\studio_og95_kw82.cpp",
    "$StudioDir\studio_extra_factory.cpp",
    "$StudioDir\studio_sid_custom.cpp",
    "$StudioDir\studio_tcm.cpp",
    "$StudioDir\studio_cim.cpp",
    "$StudioDir\studio_gunk_fw.cpp",
    "$StudioDir\studio_diag_sps.cpp",
    "$StudioDir\studio_local_vault_ui.cpp",
    "$StudioDir\studio_manual.cpp",
    "$StudioDir\gunk_virtual_tis.cpp"
)
$StudioLibs = @("-lgdiplus", "-lgdi32", "-luser32", "-lkernel32", "-ladvapi32", "-lsetupapi",
                "-lshell32", "-lcomdlg32", "-lcomctl32", "-lole32", "-luuid", "-lshlwapi", "-ldwmapi", "-luxtheme", "-lversion", "-lwinhttp")
& x86_64-w64-mingw32-g++.exe -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter `
    -finput-charset=UTF-8 -fexec-charset=UTF-8 `
    -static -municode -mwindows `
    -I"$StudioDir" -I"$IncDir" `
    @StudioSources `
    "$BuildDir\cim_nvm_93lc66.o" `
    "$BuildDir\studio_res.o" `
    @StudioLibs `
    -o "$BuildDir\DongleSuite93BLS.exe"
if ($LASTEXITCODE -ne 0) { throw "DongleSuite93BLS.exe build failed" }
Copy-Item "$BuildDir\DongleSuite93BLS.exe" "$DistDir\DongleSuite93BLS.exe" -Force
Copy-Item "$BuildDir\DongleSuite93BLS.exe" "$BuildDir\GunkDongleStudio.exe" -Force
Copy-Item "$BuildDir\DongleSuite93BLS.exe" "$DistDir\GunkDongleStudio.exe" -Force

Write-Host "[6/7] Compiling commercial Windows installer dist\DongleSuite93BLS_Setup_v2.4.11.exe..."
Push-Location $StudioDir
try {
    & x86_64-w64-mingw32-windres.exe -DGUNKDONGLE_SETUP_BUILD=1 "studio.rc" -O coff -o "$BuildDir\setup_res.o"
    if ($LASTEXITCODE -ne 0) { throw "x86_64 setup windres failed" }
} finally {
    Pop-Location
}

& x86_64-w64-mingw32-g++.exe -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter `
    -finput-charset=UTF-8 -fexec-charset=UTF-8 `
    -DGUNKDONGLE_SETUP_BUILD=1 -static -municode -mwindows `
    -I"$StudioDir" -I"$IncDir" `
    @StudioSources `
    "$BuildDir\cim_nvm_93lc66.o" `
    "$BuildDir\setup_res.o" `
    @StudioLibs `
    -o "$DistDir\DongleSuite93BLS_Setup_v2.4.11.exe"
if ($LASTEXITCODE -ne 0) { throw "DongleSuite93BLS_Setup_v2.4.11.exe build failed" }
Copy-Item "$DistDir\DongleSuite93BLS_Setup_v2.4.11.exe" "$DistDir\GunkDongleSetup_v2.4.6.exe" -Force

Write-Host "[7/7] Compiling standalone zero-dependency Gunk68K.exe (Tech 2 68332 + CANdi + Virtual TIS)..."
& x86_64-w64-mingw32-gcc.exe -std=c11 -O2 -Wno-unused-parameter -Wno-sign-compare `
    -I"$Gunk68kDir\musashi" `
    -c "$Gunk68kDir\musashi\m68kcpu.c" `
    -o "$BuildDir\m68kcpu.o"
if ($LASTEXITCODE -ne 0) { throw "m68kcpu.c build failed" }

& x86_64-w64-mingw32-gcc.exe -std=c11 -O2 -Wno-unused-parameter -Wno-sign-compare `
    -I"$Gunk68kDir\musashi" `
    -c "$Gunk68kDir\musashi\m68kops.c" `
    -o "$BuildDir\m68kops.o"
if ($LASTEXITCODE -ne 0) { throw "m68kops.c build failed" }

& x86_64-w64-mingw32-g++.exe -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter `
    -finput-charset=UTF-8 -fexec-charset=UTF-8 `
    -static -municode -mwindows `
    -I"$Gunk68kDir" -I"$StudioDir" -I"$IncDir" `
    "$Gunk68kDir\Gunk68K.cpp" `
    "$StudioDir\gunk_virtual_tis.cpp" `
    "$StudioDir\cim_93lc66_codec.cpp" `
    "$StudioDir\studio_sec_local.cpp" `
    "$StudioDir\studio_globaltis_import.cpp" `
    "$StudioDir\studio_local_vault_ui.cpp" `
    "$BuildDir\cim_nvm_93lc66.o" `
    "$BuildDir\m68kcpu.o" `
    "$BuildDir\m68kops.o" `
    @StudioLibs `
    -o "$BuildDir\Gunk68K.exe"
if ($LASTEXITCODE -ne 0) { throw "Gunk68K.exe build failed" }
Copy-Item "$BuildDir\Gunk68K.exe" "$DistDir\Gunk68K.exe" -Force

Get-ChildItem $BuildDir, $DistDir -File | Where-Object { $_.Extension -in @(".exe", ".dll") } | Select-Object Name, Length | Format-Table -AutoSize
Write-Host "[SUCCESS] Built DongleSuite93BLS.exe, Gunk68K.exe, DongleSuite93BLS_Setup_v2.4.11.exe, GunkDongleJ2534.dll, GunkDongleDPDU.dll, and GunkDongleJ2534Probe32.exe cleanly."
