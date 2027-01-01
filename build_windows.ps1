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

# Gracefully close any running tray instance before linking
Stop-Process -Name "GunkDongleSuite_9440" -Force -ErrorAction SilentlyContinue
Stop-Process -Name "DongleSuite93BLS" -Force -ErrorAction SilentlyContinue
Stop-Process -Name "GunkDongleStudio" -Force -ErrorAction SilentlyContinue
Stop-Process -Name "Gunk68K" -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 150

# Clean obsolete pre-v3 / legacy-named build & dist artifacts
Get-ChildItem $BuildDir, $DistDir -File -ErrorAction SilentlyContinue | Where-Object {
    $_.Name -match "^(DongleSuite93BLS|GunkDongleStudio|GunkDongleSetup_v2)"
} | Remove-Item -Force -ErrorAction SilentlyContinue

# [0/6] Clean-Room Pre-Publish Scanner (zero OEM .gbf/.utl/ROMs/WADs/$27 tables/Duke3D/Private Shop paths)
Write-Host "[0/6] Running Clean-Room & Commercial IP Pre-Publish Scanner..."
$ForbiddenExts = @(".gbf", ".gpack", ".utl", ".jar", ".wad", ".grp", ".phd", ".gbc", ".gb")
$ForbiddenNames = @("rfile000.000", "tech2.bin", "eprom.bin", "sas.bin", "sec_vault.bin", "sec_tables.bin", "dllsecurity_tables.h", "saabofflinesas.h", "cim_m16c_applets.h", "tech2_psos_repair.h", "wizard_bridge_reman.cpp", "wizard_cim_reman_private.h", "gunk_my03_11_embedded_private.h", "known_isks.json", "buildlic.txt")
$SrcScanDirs = @($StudioDir, $Gunk68kDir, $IncDir, $J2534Dir, $DpduDir)
foreach ($sd in $SrcScanDirs) {
    if (-not (Test-Path $sd)) { continue }
    $badFiles = Get-ChildItem -Path $sd -Recurse -File | Where-Object {
        ($_.Extension.ToLowerInvariant() -in $ForbiddenExts) -or
        ($_.Name.ToLowerInvariant() -in $ForbiddenNames) -or
        ($_.Name -match "(?i)duke3d|buildlic|wizard_cim_reman_private|93lc66a\.bin|\.cow$")
    }
    if ($badFiles) {
        throw ("CLEAN-ROOM VIOLATION: Forbidden file(s) in source tree: " + (($badFiles | Select-Object -ExpandProperty FullName) -join ", "))
    }
}
$privPathHits = Select-String -Path "$StudioDir\*.cpp","$StudioDir\*.h","$StudioDir\*.c","$Gunk68kDir\*.cpp","$Gunk68kDir\*.h","$IncDir\*.h" -Pattern "GunkDiag_Private_Shop|dllsecurity_tables|SaabOfflineSas|cim_m16c_applets|WIZ_HUB_BENCH_REMAN|Bench Toolbox|Virginize|virginize|\beSID\b|\bESIID\b" -ErrorAction SilentlyContinue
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

Write-Host "[1/7] Building clean-room 32-bit ISO 22900-2 v2.2.0 D-PDU driver (Tech2Win-compatible, GunkDongleDPDU.dll)..."
& i686-w64-mingw32-windres.exe "$DpduDir\GunkDongleDPDU.rc" -O coff -o "$BuildDir\dpdu_res.o"
if ($LASTEXITCODE -ne 0) { throw "i686 dpdu windres failed" }

& i686-w64-mingw32-gcc.exe -std=c11 -O2 -Wall -Wextra -shared -static "-Wl,--kill-at" `
    "$DpduDir\GunkDongleDPDU.c" `
    "$DpduDir\GunkDongleDPDU.def" `
    "$BuildDir\dpdu_res.o" `
    -ladvapi32 -lkernel32 `
    -o "$BuildDir\GunkDongleDPDU.dll"
if ($LASTEXITCODE -ne 0) { throw "GunkDongleDPDU.dll build failed" }

Write-Host "[2/7] Building 32-bit SAE J2534-1/2 (04.04) GunkDongleJ2534.dll (v3.0.0)..."
& i686-w64-mingw32-windres.exe "$J2534Dir\GunkDongleJ2534.rc" -O coff -o "$BuildDir\j2534_res.o"
if ($LASTEXITCODE -ne 0) { throw "i686 j2534 windres failed" }

& i686-w64-mingw32-gcc.exe -shared -O2 -Wall -static "-Wl,--kill-at" `
    "$J2534Dir\GunkDongleJ2534.c" `
    "$J2534Dir\GunkDongleJ2534.def" `
    "$BuildDir\j2534_res.o" `
    -ladvapi32 -lsetupapi -lkernel32 `
    -o "$BuildDir\GunkDongleJ2534.dll"
if ($LASTEXITCODE -ne 0) { throw "GunkDongleJ2534.dll build failed" }

Write-Host "[3/7] Building 32-bit WOW64 J2534 + ISO 22900-2 MVCI D-PDU Pre-Flight Probe (GunkDongleJ2534Probe32.exe)..."
& i686-w64-mingw32-gcc.exe -std=c11 -O2 -Wall -static "-Wl,--kill-at" `
    "$J2534Dir\GunkDongleJ2534Probe32.c" `
    "$J2534Dir\GunkDongleJ2534Probe32.def" `
    -ladvapi32 -lkernel32 `
    -o "$BuildDir\GunkDongleJ2534Probe32.exe"
if ($LASTEXITCODE -ne 0) { throw "GunkDongleJ2534Probe32.exe build failed" }

Write-Host "[4/7] Compiling Win32 resources (Multi-size .ico + 32-bit J2534 + 32-bit DPDU + Probe + High-DPI Manifest)..."
Push-Location $StudioDir
try {
    & x86_64-w64-mingw32-windres.exe "studio.rc" -O coff -o "$BuildDir\studio_res.o"
    if ($LASTEXITCODE -ne 0) { throw "x86_64 studio windres failed" }
} finally {
    Pop-Location
}

Write-Host "[5/7] Compiling shared MC68332 Musashi core & standalone zero-dependency GunkDongleSuite_9440.exe (v3.0.0)..."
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

& x86_64-w64-mingw32-gcc.exe -std=c11 -O2 -Wall -Wextra -Wno-unused-parameter `
    -finput-charset=UTF-8 -fexec-charset=UTF-8 `
    -I"$StudioDir" -I"$IncDir" `
    -c "$StudioDir\cim_nvm_93lc66.c" `
    -o "$BuildDir\cim_nvm_93lc66.o"
if ($LASTEXITCODE -ne 0) { throw "cim_nvm_93lc66.c build failed" }

$StudioSources = @(
    "$StudioDir\GunkDongleStudio.cpp",
    "$Gunk68kDir\gunk68k_vm_core.cpp",
    "$StudioDir\tcm_aw55_codec.cpp",
    "$StudioDir\cim_93lc66_codec.cpp",
    "$StudioDir\dtc_decoder.cpp",
    "$StudioDir\studio_sec_local.cpp",
    "$StudioDir\studio_globaltis_import.cpp",
    "$StudioDir\studio_og95_kw82.cpp",
    "$StudioDir\studio_extra_factory.cpp",
    "$StudioDir\studio_sid_custom.cpp",
    "$StudioDir\studio_tcm.cpp",
    "$StudioDir\studio_cim.cpp",
    "$StudioDir\studio_gunk_fw.cpp",
    "$StudioDir\studio_diag_sps.cpp",
    "$StudioDir\studio_local_vault_ui.cpp",
    "$StudioDir\studio_manual.cpp",
    "$StudioDir\gunk_virtual_tis.cpp",
    "$StudioDir\gunk_gpack.cpp",
    "$StudioDir\studio_winrt_ble.cpp",
    "$StudioDir\gunk_workspace_prep.cpp"
)
$StudioLibs = @("-lgdiplus", "-lgdi32", "-luser32", "-lkernel32", "-ladvapi32", "-lsetupapi",
                "-lshell32", "-lcomdlg32", "-lcomctl32", "-lole32", "-luuid", "-lshlwapi", "-ldwmapi", "-luxtheme", "-lversion", "-lwinhttp")
& x86_64-w64-mingw32-g++.exe -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter `
    -finput-charset=UTF-8 -fexec-charset=UTF-8 `
    -static -municode -mwindows `
    -I"$Gunk68kDir" -I"$StudioDir" -I"$IncDir" `
    @StudioSources `
    "$BuildDir\cim_nvm_93lc66.o" `
    "$BuildDir\m68kcpu.o" `
    "$BuildDir\m68kops.o" `
    "$BuildDir\studio_res.o" `
    @StudioLibs `
    -o "$BuildDir\GunkDongleSuite_9440.exe"
if ($LASTEXITCODE -ne 0) { throw "GunkDongleSuite_9440.exe build failed" }
Copy-Item "$BuildDir\GunkDongleSuite_9440.exe" "$DistDir\GunkDongleSuite_9440.exe" -Force
Copy-Item "$BuildDir\GunkDongleJ2534.dll" "$DistDir\GunkDongleJ2534.dll" -Force
Copy-Item "$BuildDir\GunkDongleDPDU.dll" "$DistDir\GunkDongleDPDU.dll" -Force

Write-Host "[6/7] Compiling commercial Windows installer dist\GunkDongleSuite_9440_Setup_v3.0.0.exe..."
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
    -I"$Gunk68kDir" -I"$StudioDir" -I"$IncDir" `
    @StudioSources `
    "$BuildDir\cim_nvm_93lc66.o" `
    "$BuildDir\m68kcpu.o" `
    "$BuildDir\m68kops.o" `
    "$BuildDir\setup_res.o" `
    @StudioLibs `
    -o "$DistDir\GunkDongleSuite_9440_Setup_v3.0.0.exe"
if ($LASTEXITCODE -ne 0) { throw "GunkDongleSuite_9440_Setup_v3.0.0.exe build failed" }

Write-Host "[7/7] Compiling standalone zero-dependency Gunk68K.exe (Blue Square Icon + Vault Originals + WinRT BLE)..."
Push-Location $Gunk68kDir
try {
    & x86_64-w64-mingw32-windres.exe "gunk68k.rc" -O coff -o "$BuildDir\gunk68k_res.o"
    if ($LASTEXITCODE -ne 0) { throw "x86_64 gunk68k windres failed" }
} finally {
    Pop-Location
}

& x86_64-w64-mingw32-g++.exe -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter `
    -finput-charset=UTF-8 -fexec-charset=UTF-8 `
    -static -municode -mwindows `
    -I"$Gunk68kDir" -I"$StudioDir" -I"$IncDir" `
    "$Gunk68kDir\Gunk68K.cpp" `
    "$Gunk68kDir\gunk68k_vm_core.cpp" `
    "$StudioDir\gunk_virtual_tis.cpp" `
    "$StudioDir\gunk_gpack.cpp" `
    "$StudioDir\studio_winrt_ble.cpp" `
    "$StudioDir\gunk_workspace_prep.cpp" `
    "$StudioDir\cim_93lc66_codec.cpp" `
    "$StudioDir\studio_sec_local.cpp" `
    "$StudioDir\studio_globaltis_import.cpp" `
    "$StudioDir\studio_local_vault_ui.cpp" `
    "$BuildDir\cim_nvm_93lc66.o" `
    "$BuildDir\m68kcpu.o" `
    "$BuildDir\m68kops.o" `
    "$BuildDir\gunk68k_res.o" `
    @StudioLibs `
    -o "$BuildDir\Gunk68K.exe"
if ($LASTEXITCODE -ne 0) { throw "Gunk68K.exe build failed" }
Copy-Item "$BuildDir\Gunk68K.exe" "$DistDir\Gunk68K.exe" -Force
if (Test-Path "$RepoRoot\THIRD_PARTY_NOTICES.md") {
    Copy-Item "$RepoRoot\THIRD_PARTY_NOTICES.md" "$DistDir\THIRD_PARTY_NOTICES.md" -Force
}
if (Test-Path "$RepoRoot\LICENSE.md") {
    Copy-Item "$RepoRoot\LICENSE.md" "$DistDir\LICENSE.md" -Force
}

Get-ChildItem $BuildDir, $DistDir -File | Where-Object { $_.Extension -in @(".exe", ".dll") } | Select-Object Name, Length | Format-Table -AutoSize
Write-Host "[SUCCESS] Built GunkDongleSuite_9440.exe, Gunk68K.exe, GunkDongleSuite_9440_Setup_v3.0.0.exe, GunkDongleJ2534.dll, GunkDongleDPDU.dll, and GunkDongleJ2534Probe32.exe cleanly."
