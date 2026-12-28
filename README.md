# Gunk Dongle Studio™ (`GunkDongleStudio.exe`), 32-Bit SAE J2534 Driver & Native Tech2Win D-PDU (`GunkDongleDPDU.dll`) — v2.1.0

[![Release: v2.1.0](https://img.shields.io/badge/Release-v2.1.0-14B866?style=for-the-badge)](https://github.com/jbsanderson92/GunkDongleStudio/releases/tag/v2.1.0)
[![Hardware & Firmware: GunkDong v2.1.0](https://img.shields.io/badge/ESP32--C6%20Firmware%20%26%20Hardware-GunkDong%20v2.1.0-0EA5A0?style=for-the-badge)](https://github.com/jbsanderson92/GunkDong)
[![License: PolyForm Noncommercial 1.0.0](https://img.shields.io/badge/License-PolyForm%20Noncommercial%201.0.0-8B0000?style=for-the-badge)](LICENSE.md)
[![Platform: Windows 10 / 11 x64 + WOW64 J2534 & ISO 22900-2 D-PDU](https://img.shields.io/badge/Windows%2010%20%2F%2011-Zero%20External%20Dependencies-0078D4?style=for-the-badge&logo=windows&logoColor=white)](#5-building-from-source-llvm-mingw--mingw-w64)
[![Report an Issue](https://img.shields.io/badge/Report%20Issues-GitHub-D97706?style=for-the-badge&logo=github&logoColor=white)](https://github.com/jbsanderson92/GunkDong/issues/new)

**Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC. All Commercial Rights Reserved.**

**Gunk Dongle Studio™ v2.1.0** is the standalone, zero-dependency Windows 10/11 desktop companion application (`GunkDongleStudio.exe`), commercial Windows setup installer (`dist/GunkDongleSetup_v2.1.0.exe`), 32-bit SAE J2534-1 / GM J2534-2 (`04.04`) Pass-Thru driver (`GunkDongleJ2534.dll`), and **100% original Sanderson Tech LLC 32-bit ISO 22900-2 (`v2.2.0`) MVCI D-PDU API driver (`GunkDongleDPDU.dll`)** for **[Gunk Dongle™ (`GunkDong™`) v2.1.0](https://github.com/jbsanderson92/GunkDong)**.

> [!CAUTION]
> **Do Not Flash ECUs Yet — Diagnostics & Tech2Win Validation Release (`v2.1.0 SAFETY NOTE`)**
> **`v2.1.0 SAFETY NOTE: Do NOT use for ECU flashing until live in-car Tech2Win / J2534 stress testing is completed.`**  
> `v2.1.0` adds native 32-bit GM Tech2Win ISO 22900-2 v2.2.0 D-PDU support (`GunkDongleDPDU.dll`), a commercial Windows installer (`GunkDongleSetup_v2.1.0.exe` / `/install`), the official capless `GPIO0` `220 kΩ / 15 kΩ` VBAT standard (`0 mV` honest USB bench voltage + NVS divider presets), an asynchronous zero-loss J2534 RX demuxer (`OP_EVT_RX_MSG = 0xE5`), concurrent dual raw CAN (`HS-CAN` `500k` + `SW-CAN` `33.3k`/`83.3k` `0x8008` + `0x100` `DLC=0` `12 V` HV wakeup + automatic virtual `0x030B` MS-CAN), and hardware-aware Dual K-Line (`K1` OBD Pin 7 + `K2` Saab Pin 8, `KW2000` Fast Init + Saab SRS `KW82` `8192` baud 5-Baud Init). See [`RELEASE_NOTES_v2.1.0.md`](RELEASE_NOTES_v2.1.0.md).

> [!IMPORTANT]
> **Repository Ecosystem, Bug Reports & Unreleased Handheld Notice**
> - **Windows Companion App, Commercial Setup, 32-Bit J2534 & Native Tech2Win D-PDU (This Repository):** **[`github.com/jbsanderson92/GunkDongleStudio`](https://github.com/jbsanderson92/GunkDongleStudio)**
> - **ESP32-C6 Hardware Pinouts & Firmware Repository:** **[`github.com/jbsanderson92/GunkDong`](https://github.com/jbsanderson92/GunkDong)**
> - **Report Bugs & Testing Issues:** Please report any Studio, Tech2Win, J2534, or dongle firmware issues at **[`https://github.com/jbsanderson92/GunkDong/issues/new`](https://github.com/jbsanderson92/GunkDong/issues/new)**
> - **Upcoming `GunkDiag™` Handheld:** `Gunk Dongle v2.1.0` already supports the native wire protocol of the upcoming **`GunkDiag™` Handheld**, an *upcoming, currently unreleased standalone touchscreen diagnostic handheld* in private development.

---

## Critical Vehicle Scope, Wireless Flashing & Hardware Warnings

> [!WARNING]
> **1. Standalone Page 2 Convenience Features: `2003–2006 Saab 9-3` ONLY (`IN DEBUGGING / EXPERIMENTAL`)**  
> Saab-specific standalone convenience features on Page 2 (**Comfort Blinkers** and **ACC Start**) target **2003–2006 Saab 9-3 (`33.3 kbps` I-Bus) ONLY** and are marked **`IN DEBUGGING (EXPERIMENTAL)`**. They pause automatically in `0 ms` whenever USB-C or any diagnostic scan tool (`Tech2Win`, `Tech3Win`, `J2534`, `ELM327`, `SLCAN`, `GVRET`) is active, and can be wiped to `OFF` anytime via USB-C in `GunkDongleStudio.exe` or by holding the dongle's internal **`BOOT` button (`GPIO9`) for 3 seconds**.

> [!CAUTION]
> **2. Bluetooth = Generic BLE ELM327 Diagnostics ONLY — DO NOT Flash ECUs Over Bluetooth!**  
> Third-party phone/tablet Bluetooth (`Gunk Dongle-##`) provides **Generic BLE ELM327 v1.5 OBD-II diagnostics ONLY** (live sensors/gauges and DTC read/clear in apps like *Car Scanner ELM OBD2* and *Torque*). **Do NOT attempt ECU or module flashing over Bluetooth.** Always use a verified USB-C data cable tested via the built-in 200-Frame USB-C Cable Tester.

> [!CAUTION]
> **3. Official `GPIO0` `220 kΩ / 15 kΩ` Capless `VBAT` Standard — NEVER Wire `+12 V` to Underside `B+/B-` Pads!**  
> Connect **`R1 = 220 kΩ`** from `+12V_PROT` (OBD Pin 16) to left-edge pad **`0` (`GPIO0`)** and **`R2 = 15 kΩ`** from `GPIO0` to `GND` (`15.67x`, `ADC_2_5db`; honest `0 mV` on USB bench). Alternate resistor pairs (`220k/18k`, `220k/10k`, `200k/10k`, `150k/10k`, `100k/10k`, legacy `100k/22k`, `Custom R1/R2` + `0..600 mV` diode offset) are selectable in C6 NVS on Page 3. **NEVER wire `+12 V` to the round underside `B+/B-` LiPo charger pads!**

---

## 1. GM Tech2Win & Tech3Win Quick-Start Guide (Saab NG9-3, 9-5 NG, OG9-3 & OG9-5)

<p align="center">
  <img src="docs/images/tech2win-gunk-dongle.jpg" alt="GM Tech2Win connected natively to Gunk_Dongle via 32-bit GunkDongleDPDU.dll" width="780" />
  <br />
  <em>GM Tech2Win running natively with <strong>Gunk_Dongle</strong> via Sanderson Tech LLC's clean-room 32-bit ISO 22900-2 v2.2.0 <code>GunkDongleDPDU.dll</code>.</em>
</p>

### Step-by-Step GM Tech2Win Setup (1 Click)
1. **Run `GunkDongleSetup_v2.1.0.exe` (or Click `INSTALL APP & DRIVERS TO WINDOWS` on Page 3):**
   - Installs `GunkDongleStudio.exe` into **`C:\Program Files (x86)\Sanderson Tech\Gunk Dongle Studio\`**, creates Start Menu & Desktop shortcuts, links J2534 `ConfigApplication`, and registers in Windows *Installed Apps*.
   - Extracts 32-bit `GunkDongleJ2534.dll`, 32-bit `GunkDongleDPDU.dll`, and `gunk_pdu_root.xml` (`MVCI_PART2_STANDARD_VERSION="2.2.0"`, **`43` chars** — safely under Tech2Win's strict `129`-char `HKLM\SOFTWARE\WOW6432Node\D-PDU API\Root File` buffer limit) into **`C:\ProgramData\GunkDongle\`**.
   - Automatically backs up any existing GM MDI `D-PDU API\Root File` registry entry and restores it cleanly upon **`UNINSTALL`** (`/uninstall`).
   - Writes **`C:\ProgramData\GunkDongle\gunkdongle.ini`** pre-configured out-of-the-box with **Profile #2 (`Dual K-Line Build: Pin 7 + Saab Pin 8 Auto-Switch`, `FastInitPins = 24:8 28:8 70:8`)** so both Dual-CAN (`2003–2014 NG9-3` / `9-5 NG`) and Dual K-Line (`1998–2003 OG9-3` / `1998–2010 OG9-5`) work immediately.
2. **Update Dongle Firmware to `v2.1.0`:** Open `GunkDongleStudio.exe` → click **`[ 3. DRIVERS, TECH2WIN & FIRMWARE ]`** → click **`UPDATE DONGLE FIRMWARE (.BIN)...`** and flash `GunkDongle_v2.1.0_Update.bin`.
3. **Verify on Bench or in Car:** Click **`TEST DRIVERS (J2534 + TECH2WIN D-PDU)`** on Page 3 to verify concurrent `CAN` + `SW_CAN_PS` (`0x8008`), clean `0x030B` MS-CAN rejection, `0x100` `DLC=0` `12 V` HV wakeup, and `GunkDongleDPDU.dll` `PDUGetModuleIds` (`Gunk_Dongle == 0x8063 AVAIL`).
4. **Launch Tech2Win:** Start **Tech2Win** and choose **`Gunk_Dongle`** in the *"Select Vehicle Communication Interface"* dialog.
   - *Note:* Tech2Win displays a one-time *"unvalidated vehicle communication device"* warning for any non-MDI interface — simply click **OK** to dismiss it.
   - `GunkDongleStudio.exe` can stay open (or minimized to tray): the moment Tech2Win calls `PassThruOpen()`, Studio automatically yields `COMxx` in **`< 25 ms`** (`Local\GunkDongleYieldComPort`).

### Using with SAE J2534-1 / J2534-2 Pass-Thru Tools
- Any **32-bit SAE J2534-1 / J2534-2 (`04.04`)** diagnostic application (`GlobalTIS`, `TIS2000`, `TrionicCANFlasher`, `T8Suite`, etc.) talks directly to `GunkDongleJ2534.dll`. Once installed, select **`Gunk Dongle`** from the J2534 device list for native `500 kbps` HS-CAN, `33.3 kbps` SW-CAN (`12 V` HVWU), and Dual K-Line operation.

---

## 2. Saab K-Line Pin 7 / Pin 8 Routing & `FastInitPins` (`C:\ProgramData\GunkDongle\gunkdongle.ini`)

On `1998–2003 OG 9-3` and `1998–2010 OG 9-5`, Saab splits K-Line diagnostics across **two OBD-II pins**:
- **OBD Pin 7 (`K1`):** Engine (`Trionic 7` / `Motronic` / `PSG16`), `DICE`, `TWICE`, `SID`, `ACC`, `MIU`, `SRS` (`KW82` 5-baud init @ `8192` baud).
- **OBD Pin 8 (`K2`):** `ABS / TC / ESP` (`0x28`), `AHL` Xenon Headlamp Leveling (`0x70`), and legacy brake controllers (`0x24`).

Because GM Tech2Win creates one K-Line logical link at session start (usually on Pin 7 for `DICE`), `GunkDongleDPDU.dll` reads **`FastInitPins`** from `C:\ProgramData\GunkDongle\gunkdongle.ini` and switches the J2534 channel to **Pin 8 (`0x0800`)** automatically whenever a KWP2000 Fast Init targets `0x24`, `0x28`, or `0x70`, and back to **Pin 7 (`0x0700`)** for all other modules!

| Profile | `Pin7` / `Pin8` / `Pin7and8` | `FastInitPins` | J2534 `ISO9141/14230` Reg Flags | When to Use |
| :--- | :---: | :---: | :---: | :--- |
| **1. `CAN-Only Build`** | `7` / `8` / `7` | `24:8 28:8 70:8` | `0` | `2003–2014 NG9-3` CAN-only dongles if you want J2534 K-Line registry capability flags set to `0`. |
| **2. `Dual K-Line Build: Pin 7 + Saab Pin 8 Auto-Switch` *(DEFAULT)*** | `7` / `8` / `7` | `24:8 28:8 70:8` | `1` | **Out-of-the-box default!** Auto-switches `TLIN1027` `K1` (Pin 7) and `K2` (Pin 8) seamlessly; also 100% safe on CAN-only dongles. |
| **3. `Bridged Pins 7+8 OBD Cable`** | `7` / `7` / `7` | *(empty)* | `1` | When using an OBD adapter cable that physically bridges OBD Pins 7 and 8 onto Pin 7. |
| **4. `Custom Pin Map & FastInitPins`** | Custom (`7`, `8`, `78`) | Custom `hex:pin` | `1` | Custom `hex:pin` routing + `C:\ProgramData\GunkDongle\dpdu_debug.log` & `[ OPEN D-PDU LOG ]`. |

---

## 3. Three-Page Application Walkthrough

### Page 1 — `[ 1. DONGLE LEDS & TOOLS ]`
<p align="center">
  <img src="docs/images/studio-page1-leds-tools.png" alt="GunkDongleStudio Page 1 - Dongle LEDs, BLE ELM327 Warning & 200-Frame USB-C Cable Tester" width="900" />
</p>

- **Dongle LEDs:** `Main LED` (`GPIO8` WS2812), `BT Status LED` (`GPIO15`), 3-way `Main LED BLE Status` (`FLASH ON TX/RX` | `ALWAYS BLUE` | stealth `OFF`), shared `10%–100%` gamma brightness slider, `#RRGGBB` color picker + live preview, `STATIC` vs `PULSING` idle mode, `Blink w/ Comfort`, and 8-slot `Protocol LEDs`.
- **Standalone Wireless & Pairing (`Open Single-Client BLE ELM327`):** `Dongle Bluetooth` (`ON/OFF`), `UNPAIR ALL PHONES`, and BLE ELM327 diagnostics-only safety guard.
- **Built-In 200-Frame USB-C Cable Tester:** Ascending `32 B .. 1024 B` COBS echo burst verifying bidirectional `CRC-16/CCITT` + `IEEE CRC-32`, RTT latency (`ms`), and throughput (`KB/s`).

### Page 2 — `[ 2. VEHICLE FEATURES ]` (`2003–2006 Saab 9-3 ONLY` • `[IN DEBUGGING]`)
<p align="center">
  <img src="docs/images/studio-page2-vehicle.png" alt="GunkDongleStudio Page 2 - 2003-2006 Saab 9-3 Vehicle Features [IN DEBUGGING]" width="900" />
</p>

- **Comfort Blinkers & ACC Start (`[IN DEBUGGING]` — `2003–2006 Saab 9-3` `33.3 kbps` I-Bus ONLY):** Automatically pauses in `0 ms` whenever USB-C or any diagnostic scan tool is active.

### Page 3 — `[ 3. DRIVERS, TECH2WIN & FIRMWARE ]`
<p align="center">
  <img src="docs/images/studio-page3-drivers-firmware.png" alt="GunkDongleStudio Page 3 - Commercial Installer, Native Tech2Win D-PDU, Saab K-Line, GPIO0 VBAT & Firmware Updater" width="900" />
</p>

- **Commercial Windows App, 32-Bit J2534 & Native Tech2Win D-PDU (`GunkDongleDPDU.dll`) Installer:** 1-click **`INSTALL APP & DRIVERS TO WINDOWS`**, **`UNINSTALL`** (with GM MDI `Root File` restore), and **`TEST DRIVERS (J2534 + TECH2WIN D-PDU)`**.
- **Saab K-Line Pin 7 / Pin 8 Routing & D-PDU Log Card:** Live `C:\ProgramData\GunkDongle\gunkdongle.ini` profile selector, `FastInitPins` inline editor, debug log toggle, and **`OPEN D-PDU LOG`**.
- **Official `GPIO0` `220k / 15k` VBAT Divider Preset Card:** 8 one-click resistor presets (`220k/15k` default, `220k/18k`, `220k/10k`, `200k/10k`, `150k/10k`, `100k/10k`, `100k/22k Legacy`, `Custom R1/R2`) + `0..600 mV` diode offset stored in C6 NVS.
- **Zero-Dependency ESP32-C6 `.bin` Firmware Updater:** Flashes `.app.bin` (`0x10000`) or `.merged.bin` (`0x00000`) over USB-C directly from C++.

---

## 4. Planned Future Updates & Vehicle Roadmap

- **Expanded Saab Model Support:** `2007–2014 Saab 9-3` (facelift NG9-3), `1998–2003 Saab 9-3 (OG9-3)`, and `1998–2010 Saab 9-5`.
- **EXTRA SID UNIT FUNCTIONALITY ON 9-3 2007–2014 *(and Cadillac BLS)*:** Plug-and-play OBD-II integration surfacing live internal vehicle telemetry directly on the factory dashboard **SID**.
- **Upcoming `GunkDiag™` Handheld:** Standalone touchscreen diagnostic handheld in private development.

---

## 5. Building from Source (`LLVM-MinGW` / `MinGW-w64`)

Requires 64-bit `x86_64-w64-mingw32-g++` + `x86_64-w64-mingw32-windres` (for `GunkDongleStudio.exe` & `dist/GunkDongleSetup_v2.1.0.exe`) and 32-bit `i686-w64-mingw32-gcc` + `i686-w64-mingw32-windres` (for 32-bit `GunkDongleDPDU.dll`, `GunkDongleJ2534.dll`, and `GunkDongleJ2534Probe32.exe`):

```powershell
powershell -ExecutionPolicy Bypass -File .\build_windows.ps1
```

### CLI Automation Flags
```powershell
# 1-Click unattended commercial install / uninstall (Program Files x86 + Shortcuts + J2534 + GunkDongleDPDU.dll)
.\build\GunkDongleStudio.exe /install
.\build\GunkDongleStudio.exe /uninstall

# Run full live hardware smoke test (COBS, NVS round-trips, 200-frame cable test, SLCAN/ELM/GVRET, J2534 + D-PDU)
.\build\GunkDongleStudio.exe --selftest COM23

# Run 32-bit Tech2Win NG9-3 D-PDU pre-flight (6 CLLs, 80 mailbox rebuilds, 0x100 HVWU, ISO-TP 0x7E0/0x7E8, Pin 7/8 FastInitPins)
.\build\GunkDongleJ2534Probe32.exe --ng93-preflight

# Flash ESP32-C6 firmware (.app.bin @ 0x10000 or .merged.bin @ 0x0) from CLI
.\build\GunkDongleStudio.exe --flash-bin COM23 C:\path\to\GunkDongle_v2.1.0_Update.bin
```

---

## 6. Legal, Licensing, Liability Limitation & Trademark Non-Affiliation Notice

- **License (`PolyForm-Noncommercial-1.0.0`):** `GunkDongleStudio.exe`, `GunkDongleJ2534.dll`, and `GunkDongleDPDU.dll` source code and binaries are Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC and licensed under the **[`PolyForm Noncommercial License 1.0.0`](LICENSE.md)** for personal, educational, and non-commercial DIY use only. Commercial distribution or resale is reserved exclusively by **Sanderson Tech LLC**.
- **"AS IS" No-Warranty & Automotive Liability Disclaimer:** THIS SOFTWARE AND DRIVER SUITE ARE PROVIDED **"AS IS"**, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED. IN NO EVENT SHALL **JOHN BENJAMIN SANDERSON** OR **SANDERSON TECH LLC** BE LIABLE FOR ANY CLAIM, MODULE BRICKING, INTERRUPTED ECU FLASH, VEHICLE DAMAGE, OR INCIDENTAL/CONSEQUENTIAL DAMAGES ARISING FROM USE OR MISUSE OF THIS SOFTWARE.
- **Trademarks & Non-Affiliation:** `GunkDong™`, `Gunk Dongle™`, `Gunk Dongle Studio™`, `GunkDiag™`, and `Gunk Diagnostics™` are trademarks of **John Benjamin Sanderson / Sanderson Tech LLC**. Not affiliated with, endorsed by, or sponsored by Saab Automobile AB, Orio AB / Hedin Parts, General Motors (GM), Cadillac, or Drew Technologies.

---

<p align="center">
  <img src="docs/images/bench-and-bun-collage.jpg" alt="Late-night PCB hardware mods, Saab board experiments, and shop supervisor rabbit" width="560" />
  <br />
  <sub><em>Late-night bench prototypes, PCB/thermal mods &amp; the shop supervisor.</em></sub>
</p>
