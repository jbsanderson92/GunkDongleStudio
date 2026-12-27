# Gunk Dongle Studio™ (`GunkDongleStudio.exe`) & 32-Bit SAE J2534 Driver — v2.0.1

[![Release: v2.0.1](https://img.shields.io/badge/Release-v2.0.1-14B866?style=for-the-badge)](https://github.com/jbsanderson92/GunkDongleStudio/releases/tag/v2.0.1)
[![Hardware & Firmware: GunkDong v2.0.1](https://img.shields.io/badge/ESP32--C6%20Firmware%20%26%20Hardware-GunkDong%20v2.0.1-0EA5A0?style=for-the-badge)](https://github.com/jbsanderson92/GunkDong)
[![License: PolyForm Noncommercial 1.0.0](https://img.shields.io/badge/License-PolyForm%20Noncommercial%201.0.0-8B0000?style=for-the-badge)](LICENSE.md)
[![Platform: Windows 10 / 11 x64 + WOW64 J2534](https://img.shields.io/badge/Windows%2010%20%2F%2011-Zero%20External%20Dependencies-0078D4?style=for-the-badge&logo=windows&logoColor=white)](#4-building-from-source-llvm-mingw--mingw-w64)
[![Report an Issue](https://img.shields.io/badge/Report%20Issues-GitHub-D97706?style=for-the-badge&logo=github&logoColor=white)](https://github.com/jbsanderson92/GunkDong/issues/new)

**Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC. All Commercial Rights Reserved.**

**Gunk Dongle Studio™ v2.0.1** (*"Roffe Bandaid"*) is the standalone, zero-dependency Windows 10/11 desktop companion application (`GunkDongleStudio.exe`) and 32-bit SAE J2534-1 / GM J2534-2 (`04.04`) Pass-Thru driver (`GunkDongleJ2534.dll`) for **[Gunk Dongle™ (`GunkDong™`) v2.0.1](https://github.com/jbsanderson92/GunkDong)**.

> [!CAUTION]
> **Do Not Flash ECUs Yet — Diagnostics / Bench Release (`v2.0.1 SAFETY NOTE`)**
> **`v2.0.1 SAFETY NOTE: Do NOT use for ECU flashing until live in-car J2534 stress testing is completed.`**  
> `v2.0.1` adds strict COBS/J2534 sequence verification, `VID_303A`-only SetupAPI port enumeration (zero `COM1..COM64` probing), honest CAN ACK / ISO-TP `0x30` Flow Control error propagation, truthful `0.00 V` bench `READ_VBATT`, and disabled K-Line (`ISO9141`/`ISO14230`) registry entries. Use strictly for **diagnostics, telemetry, and bench/in-car validation** while J2534 error-path testing is being road-tested. See [`RELEASE_NOTES_v2.0.1.md`](RELEASE_NOTES_v2.0.1.md).

> [!IMPORTANT]
> **Repository Ecosystem, Bug Reports & Unreleased Handheld Notice**
> - **Windows Companion App & 32-Bit SAE J2534 Driver (This Repository):** **[`github.com/jbsanderson92/GunkDongleStudio`](https://github.com/jbsanderson92/GunkDongleStudio)**
> - **ESP32-C6 Hardware Pinouts & Firmware Repository:** **[`github.com/jbsanderson92/GunkDong`](https://github.com/jbsanderson92/GunkDong)**
> - **Report Bugs & Testing Issues:** Please report any Studio, J2534, or dongle firmware issues at **[`https://github.com/jbsanderson92/GunkDong/issues/new`](https://github.com/jbsanderson92/GunkDong/issues/new)**
> - **Upcoming `GunkDiag™` Handheld:** `Gunk Dongle v2.0` already supports the native wire protocol of the upcoming **`GunkDiag™` Handheld**, an *upcoming, currently unreleased standalone touchscreen diagnostic handheld* in private development. Only **Gunk Dongle v2.0** and **Gunk Dongle Studio v2.0** are released publicly.

---

## Critical Vehicle Scope, Wireless Flashing & K-Line Warnings

> [!WARNING]
> **1. Current Saab Vehicle Feature Coverage: `2003–2006 Saab 9-3` ONLY (`IN DEBUGGING / EXPERIMENTAL`)**  
> Saab-specific standalone vehicle features on Page 2 (**Comfort Blinkers** and **ACC Start**) currently target **2003–2006 Saab 9-3 (`33.3 kbps` I-Bus) ONLY** and are marked **`IN DEBUGGING (EXPERIMENTAL)`**. They pause automatically in `0 ms` whenever USB-C or any diagnostic scan tool is active, and can be wiped to `OFF` anytime via USB-C in `GunkDongleStudio.exe` or by holding the dongle's internal **`BOOT` button (`GPIO9`) for 3 seconds**.

> [!CAUTION]
> **2. Bluetooth = Generic BLE ELM327 Diagnostics ONLY — DO NOT Flash ECUs Over Bluetooth!**  
> Third-party phone/tablet Bluetooth (`Gunk Dongle-##`) provides **Generic BLE ELM327 v1.5 OBD-II diagnostics ONLY** (live sensors/gauges and DTC read/clear in apps like *Car Scanner ELM OBD2* and *Torque*).  
> **Do NOT attempt ECU or module flashing over Bluetooth.** Always use a verified USB-C cable (tested via the built-in 200-Frame USB-C Cable Tester) for module programming. Anyone attempting wireless flashing or experimental writes over Bluetooth does so strictly at their own risk; **John Benjamin Sanderson / Sanderson Tech LLC is NOT responsible** for bricked modules, interrupted flashes, or vehicle damage.

> [!NOTE]
> **3. K-Line Transceivers (OBD Pins 7 & 8) — Not Yet Functional**  
> Dual K-Line transceivers (**OBD Pins 7 & 8**) are **not worked out 100% yet — do not expect K-Line to work until a future update.** Dual-CAN (`500 kbps` P-Bus + `33.3 kbps / 83.3 kbps` Single-Wire CAN I-Bus) is fully active today.

---

## 1. Key Features in `GunkDongleStudio` v2.0

- **Single-File Zero-Dependency `.exe`:** Compiled statically (`-static`) against standard Windows 10/11 OS APIs (`USER32`, `GDI32`, `GDI+`, `ADVAPI32`, `UCRT`). Requires **no Python, no .NET runtime, no Visual C++ Redistributable installer, and no external font files**.
- **Clean Saab ICM2 Dark Cockpit Typography (`PerMonitorV2` DPI Aware):** Uses Windows 10/11's preinstalled system `Bahnschrift` DIN/cockpit typeface (with automatic `Consolas` / `Segoe UI` fallback—zero proprietary `.ttf` binaries embedded or redistributed) with oversized `28.5 px` titles, `23 px` tabs/headers, and `18.5 px` controls for effortless garage laptop legibility.
- **Smart Dual COM Port Auto-Yield (`< 25 ms` J2534 Preemption + Unfocus Auto-Release):**
  1. **Cooperative J2534 Preemption (`Local\GunkDongleYieldComPort`):** Calling `PassThruOpen()` from any 32-bit J2534 application (`Tech2Win`, `TrionicCANFlasher`, `GlobalTIS SPS`) pulses `Local\GunkDongleYieldComPort`. `GunkDongleStudio.exe` immediately releases `COMxx` in **`< 25 ms`** (measured `< 1 ms`), returning the ESP32-C6 to `PROTO_IDLE_DETECT` with zero cable unplugging or `RST` presses, and updates the link badge to **`YIELDED TO J2534 DRIVER — CLICK CONNECT TO RESUME`**.
  2. **Smart Window Unfocus Auto-Yield (`[✓] Auto-Yield COM`, `ON` by default):** Switching focus away from or minimizing `GunkDongleStudio.exe` automatically releases `COMxx` (`IDLE (COM PORT FREE FOR OTHER TOOLS)`) so `SavvyCAN`, `FORScan`, `T8Suite`, or terminal tools can open the port immediately. Returning focus to Studio silently reconnects if the port is free—or displays **`COMxx IN USE BY ANOTHER APP`** without modal popups if busy.

---

## 2. Three-Page Application Walkthrough

### Page 1 — `[ 1. DONGLE LEDS & TOOLS ]`

<p align="center">
  <img src="docs/images/studio-page1-leds-tools.png" alt="GunkDongleStudio v2.0 Page 1 - Dongle LEDs, BLE ELM327 Warning & 200-Frame USB-C Cable Tester" width="900" />
</p>

1. **Dongle LEDs:**
   - `Main LED` (`ON/OFF`), `BT Status LED` (`ON/OFF` on `GPIO15`), and 3-way `Main LED BLE Status` (`FLASH ON TX/RX` | `ALWAYS BLUE` | stealth `OFF`).
   - Shared `10%–100%` quadratic/gamma `LED Brightness` slider & `±5%` steppers scaling both LEDs simultaneously.
   - Clickable `#RRGGBB` `Main LED Idle Color` picker + inline hex input + live preview, `STATIC` vs `PULSING` idle mode, `Blink w/ Comfort`, expandable 8-slot `Protocol LEDs` RGB customizer, `SAVE LED SETTINGS`, and `RESET TO DEFAULTS`.
2. **Standalone Wireless & Pairing (`Open Single-Client BLE ELM327`):**
   - `Dongle Bluetooth` (`ON/OFF`) toggle for standalone car OBD-II operation, `UNPAIR ALL PHONES` (`clear_bonds = 2`), and prominent BLE ELM327 diagnostics-only / no-flashing safety notice.
3. **Built-In 200-Frame USB-C Cable Tester:**
   - Streams 200 ascending COBS echo payloads (`32 B`, `64 B`, `256 B`, `512 B`, `1024 B`) verifying bidirectional `CRC-16/CCITT`, `IEEE CRC-32`, sequence continuity, `Min / Avg / Max` RTT latency (`ms`), and throughput (`KB/s`) with a color-coded **`PASS / WARN / FAIL`** ECU/SPS flashing safety verdict.

---

### Page 2 — `[ 2. VEHICLE FEATURES ]` (`2003–2006 Saab 9-3 ONLY` • `[IN DEBUGGING]`)

<p align="center">
  <img src="docs/images/studio-page2-vehicle.png" alt="GunkDongleStudio v2.0 Page 2 - 2003-2006 Saab 9-3 Vehicle Features [IN DEBUGGING]" width="900" />
</p>

- **Comfort Blinkers (`[IN DEBUGGING]` — `2003–2006 Saab 9-3` `33.3 kbps` I-Bus):** Tap-to-blink lane-change flash count (`2–7`), stalk tap window (`250 / 350 / 450 ms`), opposite-tap cancel, `> 55 mph` highway `+2` flashes, hazard/latch abort, and exterior accompaniment / 3rd-brake options.
- **ACC Start (`[IN DEBUGGING]` — `2003–2006 Saab 9-3` `33.3 kbps` I-Bus):** Post-engine-start climate presets (`°F / °C` dual-zone setpoints, fan speed, airflow mode, A/C mode, recirculation, cold defrost assist, driver seat heat, and coolant warmup stage).
- Automatically pauses in `0 ms` whenever USB-C or any diagnostic scan tool is active.

---

### Page 3 — `[ 3. DRIVERS & FIRMWARE ]` (32-Bit J2534 Manager, Live Tester & `.bin` Updater)

<p align="center">
  <img src="docs/images/studio-page3-drivers-firmware.png" alt="GunkDongleStudio v2.0 Page 3 - 32-Bit J2534 Driver Live Self-Test & ESP32-C6 Firmware Updater" width="900" />
</p>

1. **32-Bit SAE J2534-1/-2 (`04.04`) Driver Manager & Live Self-Test:**
   - Live Windows Registry inspection (`HKLM\Software\WOW6432Node\PassThruSupport.04.04\Gunk Dongle`), 1-click UAC-elevated **`INSTALL / REGISTER J2534 DRIVER`** & **`UNREGISTER J2534`**, and **`TEST J2534 DRIVER (LIVE SELF-TEST)`**.
   - **How to Verify Your J2534 Installation (Honest Bench vs. Live Vehicle Self-Test):**
     - **In `GunkDongleStudio.exe` (Page 3):** Click **`TEST J2534 DRIVER (LIVE SELF-TEST)`**. Studio auto-yields `COMxx` and spawns 32-bit WOW64 `GunkDongleJ2534Probe32.exe`, loading `GunkDongleJ2534.dll`, verifying `ISO9141` rejection (`ERR_INVALID_PROTOCOL_ID`), reading real `READ_VBATT`, and transmitting a live `0x7DF` (`02 01 00`) 500 kbps CAN probe:
       - **On Desk (`0.00 V`, no CAN peer):** Reports `DRIVER & USB RPC: PASS  |  VEHICLE BUS: NOT CONNECTED (0.00 V, CAN TX correctly reported NO-ACK / ERR_TIMEOUT)`.
       - **On Powered 500 kbps Vehicle Bus (`VBAT >= 11.0 V` & `0x7DF` ACKed):** Reports `FULL PASS — DRIVER, VBAT (XX.XX V) & LIVE 500 KBPS CAN ACK VERIFIED`.
     - **In `TrionicCANFlasher` (Read-Only):** Open `TrionicCANFlasher` → set **Adapter Type** to **`J2534`** → choose **`Gunk Dongle`** → click **`Get ECU Info`** for a safe read-only verification *(do NOT flash ECUs with v2.0.1 yet)*.
   - **Companion Hardware Build Rules (`GunkDong` ESP32-C6):**
     1. **Mandatory Schottky Diode OR-ing (`1N5819` / `SS14`)** on the `5V` buck output (cathode toward SuperMini `5V` pad, in addition to or replacing any buck switch) to prevent Car `12 V` ↔ Laptop USB-C backfeed.
     2. **Mandatory Removal of `R2` (`120 Ω` SMD resistor labeled `121`)** at the bottom of blue `SN65HVD230` (`VP230`) breakouts (`R1` `103` `10 kΩ` slope control stays populated).
     3. **Populate `100k / 22k` `VBAT` Divider (`OBD Pin 16 -> GPIO0`)** if using J2534 tools with `READ_VBATT` voltage interlocks (`0.00 V` is reported honestly if unpopulated).
2. **Zero-Dependency ESP32-C6 `.bin` Firmware Updater:**
   - Flashes `.app.bin` (`0x10000`) or `.merged.bin` (`0x00000`) over USB-C directly from C++ via ESP32-C6 ROM SLIP framing with live progress and automatic post-flash `v2.0.0` verification.
3. **Hardware Recovery & K-Line Development Status:**
   - Documents the **3-second `BOOT` button (`GPIO9`) hardware factory reset** and notes that **Dual K-Line transceivers (OBD Pins 7 & 8) are still in development and not functional until a future firmware update**.

---

## 3. Planned Future Updates & Vehicle Roadmap

- **Expanded Saab Model Support:** Adding **2007–2014 Saab 9-3 (facelift NG9-3)**, **1998–2003 Saab 9-3 (OG9-3)**, and **1998–2010 Saab 9-5**.
- **EXTRA SID UNIT FUNCTIONALITY ON 9-3 2007–2014 *(and Cadillac BLS)*:** Plug-and-play OBD-II integration surfacing hidden internal vehicle telemetry directly on the factory dashboard **SID (Saab Information Display)** with no wiring changes.
- **2007–2014 Convenience Features Coming Soon:** **Comfort Turn Signals**, **High Middle Brake — 3 Blink Hold**, and **ACC Start**.
- **Dual K-Line (`ISO 9141-2` / `KWP2000`) Completion** & launch of the standalone **`GunkDiag™` Handheld**.

---

## 4. Building from Source (`LLVM-MinGW` / `MinGW-w64`)

Requires 64-bit `x86_64-w64-mingw32-g++` + `x86_64-w64-mingw32-windres` (for `GunkDongleStudio.exe`) and 32-bit `i686-w64-mingw32-gcc` + `i686-w64-mingw32-windres` (for 32-bit `__stdcall` `GunkDongleJ2534.dll` and `GunkDongleJ2534Probe32.exe`):

```powershell
powershell -ExecutionPolicy Bypass -File .\build_windows.ps1
```

### CLI Automation Flags
```powershell
# Run full live hardware smoke test (COBS, NVS round-trips, 200-frame cable test, 0ms SLCAN/ELM/GVRET/J2534 handoffs)
.\build\GunkDongleStudio.exe --selftest COM23

# Flash ESP32-C6 firmware (.app.bin @ 0x10000 or .merged.bin @ 0x0) from CLI
.\build\GunkDongleStudio.exe --flash-bin COM23 C:\path\to\GunkDongle_v2.0.1_Update.bin
```

---

## 5. Legal, Licensing, Liability Limitation & Trademark Non-Affiliation Notice

- **License (`PolyForm-Noncommercial-1.0.0`):** Source code and prebuilt binaries in this repository are licensed under the **[`PolyForm Noncommercial License 1.0.0`](LICENSE.md)** for personal, educational, and non-commercial DIY use only. Commercial distribution or resale is reserved exclusively by **Sanderson Tech LLC**.
- **"AS IS" No-Warranty & Automotive Liability Disclaimer:** THIS SOFTWARE AND J2534 DRIVER ARE PROVIDED **"AS IS"**, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED. IN NO EVENT SHALL **JOHN BENJAMIN SANDERSON** OR **SANDERSON TECH LLC** BE LIABLE FOR ANY CLAIM, MODULE BRICKING, INTERRUPTED ECU FLASH, VEHICLE DAMAGE, OR INCIDENTAL/CONSEQUENTIAL DAMAGES ARISING FROM USE OR MISUSE OF THIS SOFTWARE—INCLUDING ANY ATTEMPT TO FLASH MODULES OVER BLUETOOTH OR USE EXPERIMENTAL `[IN DEBUGGING]` VEHICLE FEATURES.
- **Trademarks & Non-Affiliation:** `GunkDong™`, `Gunk Dongle™`, `Gunk Dongle Studio™`, `GunkDiag™`, and `Gunk Diagnostics™` are trademarks of **John Benjamin Sanderson / Sanderson Tech LLC**. Not affiliated with, endorsed by, or sponsored by Saab Automobile AB, Orio AB / Hedin Parts, General Motors (GM), Cadillac, Drew Technologies, or the authors of `Tech2Win`, `GlobalTIS`, `TIS2000`, `TrionicCANFlasher`, `T8Suite`, `T7Suite`, `SavvyCAN`, `FORScan`, `Car Scanner`, `Torque`, `Just4Trionic`, or `OBDLink`.

---

<p align="center">
  <img src="docs/images/bench-and-bun-collage.jpg" alt="Late-night PCB hardware mods, Saab board experiments, and shop supervisor rabbit" width="560" />
  <br />
  <sub><em>Late-night bench prototypes, PCB/thermal mods &amp; the shop supervisor.</em></sub>
</p>
