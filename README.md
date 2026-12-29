> [!CAUTION]
> **PRE-CAR VERIFICATION BUILD (v2.4.6) — LIVE IN-VEHICLE RE-TESTING STILL REQUIRED**  
> Offline Ghidra disassembly, hard bootloader-whitelist (`verifyNoBootloaderOverlap`), 3-stage Stock-First CRCs, and automated bench `--selftest` (`14/14` suites) have passed, **live in-car re-testing is still pending** before daily-driver reliance. Always connect a **`12.5–14.2 V` regulated battery maintainer**, use a **verified wired USB-C data cable** (Bluetooth flashing is hard-blocked), and save full **`93LC66A` / ECU backups** first. See [`CLEAN_ROOM_AND_SAFETY.md`](CLEAN_ROOM_AND_SAFETY.md).

# Gunk Dongle Studio™ (`GunkDongleStudio.exe`), 32-Bit SAE J2534 & Native Tech2Win D-PDU (`GunkDongleDPDU.dll`) — v2.4.6

[![Pre-Release: v2.4.6-pretest](https://img.shields.io/badge/Pre--Release-v2.4.6--pretest-F59E0B?style=for-the-badge)](https://github.com/jbsanderson92/GunkDongleStudio/releases/tag/v2.4.6-pretest)
[![ESP32-C6 Dongle: GunkDong v2.4.6](https://img.shields.io/badge/ESP32--C6%20Dongle-GunkDong%20v2.4.6-0EA5A0?style=for-the-badge)](https://github.com/jbsanderson92/GunkDong)
[![3.5" Touchscreen Handheld: GunkDiag v2.4.6](https://img.shields.io/badge/3.5%22%20Handheld-GunkDiag%20v2.4.6-14B866?style=for-the-badge)](https://github.com/jbsanderson92/GunkDiag)
[![License: PolyForm Noncommercial 1.0.0](https://img.shields.io/badge/License-PolyForm%20Noncommercial%201.0.0-8B0000?style=for-the-badge)](LICENSE.md)

**Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC. All Commercial Rights Reserved.**

**Gunk Dongle Studio™ v2.4.6** is the standalone, zero-dependency Windows 10/11 desktop suite (`GunkDongleStudio.exe`), Windows installer (`GunkDongleSetup_v2.4.6.exe`), 32-bit SAE J2534-1/2 (`04.04`) Pass-Thru driver (`GunkDongleJ2534.dll`), and clean-room 32-bit ISO 22900-2 (`v2.2.0`) Tech2Win D-PDU driver (`GunkDongleDPDU.dll`) paired with **[`GunkDong™`](https://github.com/jbsanderson92/GunkDong)** and **[`GunkDiag™`](https://github.com/jbsanderson92/GunkDiag)**.

---

## 1. What's New in v2.4.6 (Anti-Brick Guards, Zero-DTC 2003–2006 9-3 Suite & 6-Tab UI)

1. **Hard Bootloader Address Whitelist & 3-Stage Stock-First CRC Gate (`gunk_boot_crc_guard.h`):**
   - `verifyNoBootloaderOverlap()` fail-closes in RAM **before** `$28` / `$34`, permanently blocking writes to Primary Bootloaders across `02_TCM` (`0x000000..0x00FFFF`), `03_CIM` (`0x0FC000..0x0FFFFF`), `05_REC` / `04_UEC` (`0x0000..0x28FF` & `0xF800..0xFFFF`), and `16_ACC` (`0xF000..0xFFFF` / `PPAGE 0x3F` & EEPROM `0x080A..0x0BE6`).
   - **3-Stage Checksum Proof:** Stage A proves CRC math on unmodified stock `.gbf` first -> Stage B independently re-verifies patched RAM (bootloader + runtime `B1000` CRCs + wire `CRC-32` + Studio/Handheld `SHA-256` parity) -> Stage C requires GMLAN `$A2 == 0xE2 0x00` from the ECU bootloader before `$20` reboot + `1,500 ms` transient `U2105..U2145` cleanup (`RPM == 0`).
   - **Wired USB-C Only Flashing Lock:** All `.gbf` flashes and `93LC66A` writes hard-require wired USB-C (`BLE` is strictly for Diagnostics, Gauges & `<1s` `$3B F7` option toggles).
2. **Clean `16pt` 6-Tab Cockpit UI + 5 Trademark-Clean Cockpit Themes:**
   - **5 Synced Cockpit Themes (`[Theme ▾]`):** `Night Panel Green` (`#07110B` / `#2EE86E`), `Blackout AMOLED` (`#000000` / `#00E599`), `Gunk Workshop Slate` (Default `#121519`), `Ice-Block Nordic Blue` (`#131821` / `#4DA3FF`), and `Shop Bay Daylight` (`#F3F5F8` outdoor sun theme).
   - **Tab 1 — `Gunk Modules`:** 1-Pass Zero-DTC Firmware Installer for `03_CIM` (`12842079AA`), `05_REC` (`12772126AE`), `04_UEC` (`12783250BE`), and `16_ACC` (`12758248CA`) with live OEM SW + `STOCK` vs `GUNK` badges.
   - **Tab 2 — `Extra Factory Options` (`<1s` `$3B F7`):** Pickable **Steering-Wheel `MAUTO` Sentronic (`0x2F0`) Shifter Remap** with live `0x290` wheel-button capture, `M-Gate Auto-Intercept`, and `P0826` mutual-exclusion guard; PyGhidra-verified **`CIM -> AW55 TCM` `Sport` & `Winter` Mode (`0x380`)** + `[Test MIU Cluster SPORT/WINTER Indicators]`; toggleable **`No-ICM Clean Delete`** (stock 512-byte `93LC66A` untouched); `3-Mode Smart LED` (`Halogen Stock` • `Smart LED: Cold-Strobe OFF + ~75 mA Warm Bulb-Out Check ON` • `Full LED`); `<28 mph` upstream cornering fogs; `3x` CHMSL brake strobe (`0xFE54` gap blanking); and `VBAT >= 12.0 V` flap-safe `ACC Start`.
   - **Tab 3 — `TCM Editor`:** `AW55-50SN` `64 KB` CAL-only (`0x070000..0x07FFFF`) `OEM+` presets, smooth 360° left-click-and-drag 3D surface rotation locked to a rigid rotation-invariant bounding-sphere orthographic scale, live ATF temp, and `$AE` adaptation reset.
   - **Tab 4 — `CIM & Keys`:** Stock-compatible 512-byte `93LC66A` `BLKX` Backup/XOR Viewer (`Key #1` permanent), `Add Spare Key`, Mystery Key Inspector, `5-ISK` M16C flash secondary ISKs, and `SAS 0.0°` calibration.
   - **Tab 5 — `Diagnostics`:** Async 18-ECU Saab DTC Reader/Clear (`1998–2011` Dual-CAN + Pin 7/8 K-Line), **`Airbag / SRS (SDM 0x250)` Live Squib Resistance (`Ω`) & Non-Crash SRS Light Clear** (`B0051` crash-deployment lockout), and Stock SPS `.zip` Flasher.
   - **Tab 6 — `Setup & Handheld`:** Dongle LEDs, 1-Click Tech2Win D-PDU & J2534 Installer, Waveshare P4 3.5" Handheld Flasher (`@ 0x10000` + `0x650000` preserving `nvs`/`spiffs`/`sec_nvs`), **`COMxx` Framed `CRC-32` `GDSYNC` Serial SD Sync (`[Quick-Sync 2006 9-3 Module Pack (~12s)]` & `[Sync Full 1,712-Package Library]`)** with live Progress Bar (`0..100%`, `Package X/Total`, `KB/s`, `ETA`, `[Cancel]`), and crash-proof `Manual`.

---

## 2. `GunkDiag™` 3.5" Touchscreen Handheld & Garage / Indie Shop Edition

### A. `GunkDiag™` 3.5" Touchscreen Handheld — Open-Source DIY Edition (`github.com/jbsanderson92/GunkDiag`)
Batteryless 5 V USB-C `480×320` IPS capacitive-touch handheld (`Waveshare ESP32-P4-WIFI6-Touch-LCD-3.5`) paired over wired USB-C OTG (or passive BLE for live gauges/diagnostics) with `GunkDong™`:
- **`1998–2011` Dual-CAN + Pin 7/8 K-Line 18-ECU Diagnostics:** `500 kbps` P-Bus, `33.3 kbps` SW-CAN I-Bus (`12 V` HVWU), and OBD Pin 7 / Saab Pin 8 K-Line fault scan, clear, and live gauges.
- **`SDM` (`0x250`) Airbag Squib `Ω` & Non-Crash SRS Clear:** Reads live squib resistances (`~1.8–3.6 Ω` nominal, `> 4.5 Ω` open/clockspring, `< 1.3 Ω` short) across frontal, thorax, curtain, and pretensioner circuits, blocking clear if `B0051` deployment is latched.
- **On-Handheld `Gunk Modules`, `<1s` `$3B F7` `Extra Factory Options` & `AW55` `OEM+` TCM Flasher:** Hard-locked to wired USB-C OTG with automatic `/GUNKYstuff/BACKUPS/CIM_<VIN>_93LC66A.bin` backup, hard bootloader whitelist, and 3-stage CRCs.
- **Standalone `app1` Open-Source Arcade (`0x650000`):** Physically separated from `app0` diagnostics (`0` bytes of game code in `app0`), featuring 2-finger `FT6336` multi-touch and 4 trademark-clean open-source engines: **`Freedoom`** (`freedoom1.wad` / `freedoom2.wad`), **`OpenLara (.PHD Engine)`**, **`CubeBoy (8-Bit Handheld)`**, and **`Gunk City 3D`**.

### B. `GunkDiag™` — Garage & Independent Shop Edition (Turnkey Commercial Handheld)
Built for Saab specialists, independent repair shops, and mobile locksmiths:
1. **OBD-II Port `CIM` Remanufacturing & Virginization — Zero Disassembly Required:** Reset, virginize, and remarry donor `2003–2011` `9-3` `CIM` modules directly through the OBD-II port without pulling the steering wheel, opening the CIM housing, or desoldering/clipping the `93LC66A` EEPROM.
2. **Standalone Offline Security Access for Unlimited Vehicles:** Built-in offline security access directly on the handheld for unlimited cars—no laptop, no internet connection, and no online GlobalTIS / TIS2Web security approval required.

---

## 3. GM Tech2Win & SAE J2534-1/2 Quick-Start

<p align="center">
  <img src="docs/images/tech2win-gunk-dongle.jpg" alt="GM Tech2Win connected natively to Gunk_Dongle via 32-bit GunkDongleDPDU.dll" width="760" />
</p>

1. Run **`GunkDongleSetup_v2.4.6.exe`** (or click **`INSTALL APP & DRIVERS TO WINDOWS`** in `Setup & Handheld`).
2. Installs 32-bit `GunkDongleJ2534.dll`, 32-bit ISO 22900-2 v2.2.0 `GunkDongleDPDU.dll`, and `gunk_pdu_root.xml` (`C:\ProgramData\GunkDongle\`) pre-configured with **Dual K-Line Pin 7 + Saab Pin 8 Auto-Switch (`FastInitPins = 24:8 28:8 70:8`)**.
3. Launch **Tech2Win** and select **`Gunk_Dongle`**, or select **`Gunk Dongle`** in any 32-bit SAE J2534-1/2 tool (`GlobalTIS`, `TIS2000`, `TrionicCANFlasher`, `T8Suite`). Studio yields `COMxx` automatically in `< 25 ms`.

---

## 4. Building from Source & CLI Verification (`LLVM-MinGW`)

```powershell
# Runs Clean-Room Pre-Publish Scanner + builds all 6 x86/x64 targets (0 warnings):
powershell -ExecutionPolicy Bypass -File .\build_windows.ps1

# Run full 14-suite Anti-Brick, Bootloader-Whitelist, 3-Stage CRC & 5-Theme UI Self-Test:
.\build\GunkDongleStudio.exe --selftest COM23

# Direct CRC-32 + SHA-256 Serial Quick-Sync of 2006 9-3 Module Pack to GunkDiag Handheld (CH343):
.\build\GunkDongleStudio.exe --quicksync-2006 COM28
```

---

## 5. Licensing, Liability Disclaimer & Non-Affiliation

- **License:** Source code and binaries in this repository are Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC under the **[`PolyForm Noncommercial License 1.0.0`](LICENSE.md)**.
- **No-Warranty Disclaimer:** PROVIDED **"AS IS"**, WITHOUT WARRANTY OF ANY KIND. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, MODULE BRICKING, INTERRUPTED FLASH, OR VEHICLE DAMAGE.
- **Non-Affiliation:** Independent aftermarket diagnostic project compatible with 1998–2011 Saab vehicles. Not affiliated with, sponsored by, or endorsed by Saab AB, Scania CV AB, Hedin Parts & Logistics, or General Motors.
