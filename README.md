# Gunk Dongle Suite™ (`GunkDongleSuite_9440.exe` — 9440 & 9460 Platform Edition) & `Gunk68K™` (`68EC020 Diagnostic Card Emulator`) — `v3.0.0`

[![Official Release: v3.0.0](https://img.shields.io/badge/Release-v3.0.0-00E599?style=for-the-badge)](https://github.com/jbsanderson92/GunkDongleStudio/releases/tag/v3.0.0)
[![ESP32-C6 Dongle: GunkDong v3.0.0](https://img.shields.io/badge/ESP32--C6%20Dongle-GunkDong%20v3.0.0-0A58CA?style=for-the-badge)](https://github.com/jbsanderson92/GunkDong/releases/tag/v3.0.0)
[![3.5" Handheld: GunkDiag v3.0.0](https://img.shields.io/badge/3.5%22%20Handheld-GunkDiag%20v3.0.0-14B866?style=for-the-badge)](https://github.com/jbsanderson92/GunkDiag/releases/tag/v3.0.0)
[![License: PolyForm Noncommercial 1.0.0](https://img.shields.io/badge/License-PolyForm%20Noncommercial%201.0.0-8B0000?style=for-the-badge)](LICENSE.md)
[![Report an Issue](https://img.shields.io/badge/Report%20Issues-GitHub-D97706?style=for-the-badge&logo=github&logoColor=white)](https://github.com/jbsanderson92/GunkDong/issues/new)
[![Donate via PayPal](https://img.shields.io/badge/Donate-PayPal-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://www.paypal.com/donate/?business=KK8LANY5RT7ZC&no_recurring=0&item_name=to+support+more+3AM+projects&currency_code=USD)

**Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC. All Commercial Rights Reserved.**

> [!IMPORTANT]
> **"AS IS" Automotive Safety Notice & Non-Affiliation:** Software, firmware patches, and documentation are provided **"AS IS" without warranty of any kind**. Always connect a regulated `12.5–14.2 V` battery maintainer during ECU programming and obey all road/safety regulations.  
> **Independent Aftermarket Compatibility & Non-Affiliation Notice:** *GunkDong™, GunkDiag™, Gunk Dongle Suite™, and Gunk68K™ are independent clean-room diagnostic and hardware research products by John Benjamin Sanderson / Sanderson Tech LLC. Not affiliated with, sponsored by, or endorsed by General Motors, Saab Automobile AB, Saab AB, NEVS, Scania CV AB, Hedin Mobility Group, Opel Automobile GmbH, Vauxhall, Vetronix, or Bosch. Vehicle chassis/platform codes (9440, 9460, 9600, 9400, Epsilon, Gamma) and historical brand or protocol names are referenced strictly for factual nominative compatibility identification.*

---

## What's New in Official `v3.0.0`

1. **Native Windows 10/11 WinRT Bluetooth LE (No USB Cable or OS Pairing Popup Needed):**
   - Both **`GunkDongleSuite_9440.exe`** and **`Gunk68K.exe`** now discover and connect directly to **[`GunkDong`](https://github.com/jbsanderson92/GunkDong)** (`v3.0.0`) over built-in Windows 10/11 Bluetooth LE (`MaxPduSize = 517`, `480 B` COBS chunks, live 4-bar RSSI meter) as well as wired USB-C (`DTR=1, RTS=0` zero-reset)—including wireless BLE `1.25 MB` `blkx_stage` ECU staging and wireless BLE Dual-OTA dongle firmware updates, while coexisting cleanly (`pcid` + `bhid`) with your `GunkDiag` ESP32-P4 Handheld!
2. **Auto-VIN `[ READ CAR ]` (`< 250 ms`), On-CIM `DID 0xF8` Gunk Registry & Hard Live-Car Safety Lock:**
   - Automatically scans `2003–2011` (`9440`) and `2006–2010` (`9460`) vehicles on connect (`VBAT >= 11.0 V`), reads the M16C Data-Flash **`DID 0xF8` Gunk Car Registry**, verifies all modules in `~200 ms`, displays uniform **`GUNKED (v3)`** / **`STOCK — UPDATE AVAILABLE`** / **`FACTORY STOCK (UPGRADE READY)`** pills, and hard-locks all write/key/SRS/crank tools when unplugged on a desk.
3. **True Black AMOLED Out-of-the-Box UI & Plain Shop-Mechanic Language:**
   - Immersive dark Windows 10/11 DWM chrome, pure `#000000` / `#0A0A0E` / `#14141C` AMOLED surfaces, crisp owner-drawn controls/menus/modals across 5 themes (stored under **Settings & Handheld**), plain mechanic module names, and an optional **`Technical Hex View: OFF / ON`** toggle.
4. **`Gunk68K.exe` — Blue Square `GUNK / 68K` Icon, Smart `32 MB` Auto-Finder & 1-Click Workspace Prep Gate:**
   - Blocks unconfigured VM launches until your `.cow`-backed `32 MB` working card image, `gunk_my03_11.gpack`, and local security vault pass SHA-256 verification—automatically presenting a 1-Click Setup Wizard that locates `33,554,432-byte` 68EC020 PCMCIA images by reset-vector signature with **0-bit master file mutation**, pauses/hands off USB or BLE from the Suite, and runs the **Background Calibrator** silently.
5. **Three-Edition Platform Split (`GunkDongleSuite_9440.exe` Active Now) & 32-Bit `J2534` / `ISO 22900-2 D-PDU` Drivers:**
   - Cleanly separates **`9440 & 9460`** (`GunkDongleSuite_9440.exe`) from upcoming **`9400 & 9600 Dual-K-Line`** (`GunkDongleSuite_9400_9600.exe`) and **`EU-Epsilon & Gamma`** (`GunkDongleSuite_EUEpsilon.exe` — *European testers wanted!*), while bundling 1-click 32-bit `GunkDongleJ2534.dll` (SAE J2534-1/2 `04.04`) and `GunkDongleDPDU.dll` (ISO 22900-2 `v2.2.0`).
6. **[`[EXPERIMENTAL] The Overly Uncomplicated-Complicated Saab 9-3NG Remote Starter Guide (SINGLE WIRE RELAY-TO-RELAY UEC MOD)`](docs/UEC_R5_REMOTE_START_WIRING_GUIDE.md), Direct 4-Button Handheld Home Launcher & In-Car `1,500 FPS` BLE CAN-Storm Freeze Fix:**
   - Default-`OFF` (`2003–2006` `9440` Automatic only, zero cabin wiring, `100%` untouched stock `ISM`) cooperative `03_CIM` + `04_UEC` parked remote start using only underhood `UEC` `Fuse 24` + `Relay R5` + `15 A, >= 45 V Schottky, e.g. 15SQ045 / MBR1545` (`-> R11 Pin 86`), stock-fob `5x LOCK` / `Long 4th-Button Hold`, `750 ms` UEC watchdog, `32-Minute` independent UEC hard ceiling, `2-Cycle` pocket guard & zero-stall physical key takeover—paired with silence-by-default `4 Hz` `P/I/K` BLE heartbeats (`0` drops under `1,500 FPS` in-car CAN storms) and the companion handheld's **Direct 4-Button Home Launcher** (`APPS`, `GAMES`, `THEME`, `SETTINGS`).

---

## Official `v3.0.0` Downloads (`0` OEM Bytes)

| Release Asset (`0` OEM Bytes) | Description | Direct Download |
| :--- | :--- | :--- |
| **`GunkDongleSuite_9440_Setup_v3.0.0.exe`** | Windows 10/11 x64 Installer (`GunkDongleSuite_9440.exe` + `Gunk68K.exe` + 32-bit `J2534` & `ISO 22900-2 D-PDU`) | **[Download `GunkDongleSuite_9440_Setup_v3.0.0.exe`](https://github.com/jbsanderson92/GunkDongleStudio/releases/download/v3.0.0/GunkDongleSuite_9440_Setup_v3.0.0.exe)** |
| **`GunkDongleSuite_9440_Windows_x64_v3.0.0.zip`** | Zero-Install x64 Bundle (`GunkDongleSuite_9440.exe`, `Gunk68K.exe`, `GunkDongleJ2534.dll`, `GunkDongleDPDU.dll`, `SHA256SUMS.txt`) | **[Download `GunkDongleSuite_9440_Windows_x64_v3.0.0.zip`](https://github.com/jbsanderson92/GunkDongleStudio/releases/download/v3.0.0/GunkDongleSuite_9440_Windows_x64_v3.0.0.zip)** |
| **`GunkDong_ESP32C6_v3.0.0.zip`** | Companion 4 MB `ESP32-C6` Dongle Firmware (`Dual-OTA` + `1.25 MB` `blkx_stage`) | **[Download `GunkDong_ESP32C6_v3.0.0.zip`](https://github.com/jbsanderson92/GunkDong/releases/download/v3.0.0/GunkDong_ESP32C6_v3.0.0.zip)** |
| **`GunkDiag_ESP32P4_v3.0.0.zip`** | Companion 16 MB `ESP32-P4` 3.5" Touchscreen Handheld Firmware (`app0` + `app1`) | **[Download `GunkDiag_ESP32P4_v3.0.0.zip`](https://github.com/jbsanderson92/GunkDiag/releases/download/v3.0.0/GunkDiag_ESP32P4_v3.0.0.zip)** |


> [!IMPORTANT]
> **One Active Controller at a Time (`USB-C` Priority + Direct Windows Bluetooth LE):**  
> - `GunkDong` serves **one active controller at once**: either **`GunkDongleSuite_9440.exe` / `Gunk68K.exe`** on Windows (USB-C or Bluetooth LE) **or** the **`GunkDiag` Handheld** (USB-C OTG or BLE 5.0). Both host bindings (`pcid` + `bhid`) stay saved in NVS, **one active at a time**—disconnect the Handheld or close the PC USB port (`DTR=0`) before switching hosts. An open USB-C port (`DTR=1` with live USB `SOF`) immediately preempts Bluetooth LE and resumes BLE advertising within `250 ms` of port close or cable unplug.  
> - **Windows 10/11 Bluetooth LE:** Simply turn **Bluetooth ON** in Windows Quick Settings and click **Connect** inside `GunkDongleSuite_9440.exe` or `Gunk68K.exe`. **Do NOT pair `GunkDong` in *Windows Settings › Bluetooth & devices***—the Suite connects directly over WinRT GATT, and an OS-level pairing can hold the link in the background and hide the dongle from the Suite.  
> - **Why NXP `TJA` (`TJA1040` / `TJA1050` / `TJA1051T/3`) Is Mentioned Alongside `SN65HVD230` (`VP230`):** NXP `TJA`-series transceivers are the factory `500 kbps` P-Bus HS-CAN transceivers soldered onboard most vehicle modules (`CIM`, `ECM`, `TCM`, `MIU`, `ESP`). The DIY `GunkDong` BOM specifies `3.3 V` single-supply **`SN65HVD230` (`VP230`)** for simple `3.3 V`-only `ESP32-C6` wiring; if building a custom PCB with **`TJA1051T/3`** to match the vehicle modules' transceiver family, note it is **not** pin-equivalent to a `3.3 V` `VP230` breakout (`TJA1051T/3` requires **`5 V` on `Pin 3 VCC`**, **`3.3 V` on `Pin 5 VIO`**, and `Pin 8 S = GND`).

---

## `v3.0.0` True Black AMOLED Suite, Live `Gunk68K` & Hardware Gallery

<p align="center">
  <img src="docs/images/suite-v3-gunk68k-live-emulator.png" alt="Gunk68K 32 MB 68EC020 Card Emulator running live inside GunkDongleSuite_9440.exe with Nordic Blue VFD, active GunkDong USB link, and zero READ CAR lock" width="880" />
  <br />
  <em><strong><code>Gunk68K Live [✓]</code> Inside <code>GunkDongleSuite_9440.exe</code>:</strong> Instant offline/couch-ready <code>32 MB</code> PCMCIA card auto-boot (Nordic Blue VFD, <code>.COW</code> overlay, zero <code>READ CAR</code> lock, sharing active <code>GunkDong</code> USB-C or WinRT BLE link with zero handoff delay).</em>
</p>

| `Module Upgrades` — WinRT BLE, `[ READ CAR ]` Safety Gate & Unplug Recovery | `Module Settings` — `< 1 s` Steering-Wheel Shifters, Sport/Winter & Comfort Coding |
| :---: | :---: |
| <img src="docs/images/suite-v3-amoled-module-upgrades.png" alt="GunkDongleSuite_9440 Module Upgrades tab in True Black AMOLED theme showing WinRT BLE discovery, mandatory READ CAR lock, 12V shop checklist, and mid-flash unplug recovery" width="430" /> | <img src="docs/images/suite-v3-amoled-module-settings.png" alt="GunkDongleSuite_9440 Module Settings tab in True Black AMOLED theme showing steering-wheel gear shifter button mapping, Sport/Winter triggers, comfort turn signals, and Unplugged-SCL delete" width="430" /> |

<p align="center">
  <img src="docs/images/gunk-v3-ecosystem-and-diy-collage.jpg" alt="Companion GunkDiag 3.5-inch Handheld Menus and GunkDong DIY Dual-CAN Perfboard Hardware" width="820" />
  <br />
  <em>Companion <code>GunkDiag</code> 3.5" Touchscreen Handheld <code>APPS</code> menus &amp; <code>GunkDong</code> DIY <code>ESP32-C6</code> Dual-CAN perfboard hardware.</em>
</p>

---

## Complete `/docs` Technical & Builder Reference Library

| Reference Document | What It Covers |
| :--- | :--- |
| **[`docs/HARDWARE_PINOUT_AND_BUILD_GUIDE.md`](docs/HARDWARE_PINOUT_AND_BUILD_GUIDE.md)** | Forensic `ESP32-C6` SuperMini silkscreen & GPIO pinout (`TX`=`GPIO 16`, `RX`=`GPIO 17`), `SN65HVD230`, `TH8056KDC`, `220 kΩ / 15 kΩ` `GPIO 0` `VBAT`, and **`TI TLIN1027DRQ1` (`Pin 5 = GND`) vs. `L9637D` footprint incompatibility warning** |
| **[`docs/FLASH_SAFETY_AND_CIM_REGISTRY.md`](docs/FLASH_SAFETY_AND_CIM_REGISTRY.md)** | 4 MB C6 Dual-OTA (`ota_0`/`ota_1`) + `1.25 MB` `blkx_stage` autonomous `+12 V` staged flashing, M16C Data-Flash **`DID 0xF8` Gunk Car Registry**, `< 250 ms` `READ CAR` swap-healing, and hard `0x250` SRS pyrotechnic interlock |
| **[`docs/USER_AND_WIZARD_GUIDE.md`](docs/USER_AND_WIZARD_GUIDE.md)** | True Black AMOLED UI, Auto-VIN `[ READ CAR ]` lock & status pills, SD-card-free `.gpack` Stock Updates & Custom Upgrades, `Gunk68K` 1-Click Workspace Prep, Zero-Hex Key Wizards, CIM Engine Start, `Cluster Info HUD` & BLE/Wi-Fi OTA |
| **[`docs/THREE_SUITE_ROADMAP.md`](docs/THREE_SUITE_ROADMAP.md)** | **`GunkDongleSuite_9440.exe`** (`9440` & `9460`), **`GunkDongleSuite_9400_9600.exe`** (`9400` & `9600` Dual-K-Line), **`GunkDongleSuite_EUEpsilon.exe`** (European `Epsilon`/`Gamma` + **Open Call for Testers**), and Android/iOS BLE 5.0 roadmap |
| **[`[EXPERIMENTAL] The Overly Uncomplicated-Complicated Saab 9-3NG Remote Starter Guide (SINGLE WIRE RELAY-TO-RELAY UEC MOD)`](docs/UEC_R5_REMOTE_START_WIRING_GUIDE.md)** | `[EXPERIMENTAL]` · Default `OFF` · `2003–2006` `9440` Automatic only · Zero cabin / untouched stock `ISM`: underhood `UEC` `Fuse 24` + `Relay R5` + `15 A, >= 45 V Schottky, e.g. 15SQ045 / MBR1545` (`-> R11 Pin 86`), stock-fob `5x LOCK` / `4th-Btn Hold`, `750 ms` watchdog, `32-min` hard ceiling & zero-stall key takeover |

---

## Key Capabilities in `GunkDongleSuite_9440.exe` (`v3.0.0`)

- **Multi-Year `2003–2011` (`9440`) & `2006–2010` (`9460`) Module Upgrades & Stock Updates (`.gpack`):**
  - **`Steering Lock & Keys (03_CIM)`:** Default-ON Unplugged-SCL 1st-insert unlock (`0%` idle coil duty, 33 SCL fault codes masked), CIM-Native Engine Start (`[ Start Engine ]` + 4th-button fob hold while key is `ON` & `RPM == 0`), Zero-Hex `Add New Blank Key` & `Share Key Across 2–5 Cars` wizards (with automatic `512 B` `93LC66A` backup & ISM rotation-unlock / crank-inhibit), pickable `MAUTO` wheel shifters, `Sport`/`Winter` triggers, comfort blinkers, and M16C Data-Flash `DID 0xF8` Gunk Registry.
  - **`Climate & Heated Seats (16_ACC)`:** 2-stage coolant-driven climate startup (`°F / °C`), occupant-aware heated seats, optional anti-pinch warmup window roll-down, and faceplate touch-to-cancel.
  - **`Front & Rear Fuseboxes (04_UEC / 05_REC)`:** `< 28 mph` cornering fogs, 3-mode Smart LED (`Halogen` • `Smart LED` • `Full LED`), `3x` brake pulse, and battery/bulb savers.
  - **`Gauge Cluster (08_MIU / IPC)` & `Cluster Info HUD`:** Odometer-protected cluster support plus steering-wheel-controlled `2007–2011` `9440` & `9460` **`Cluster Info HUD`** (live Boost, Coolant, Volts, Torque/Power, Ethanol/DPF).
  - **`Transmission (02_TCM)`:** `64 KB` CAL-only (`0x070000..0x07FFFF`) `AW55` shift/lockup editor, `OEM+` presets, `$AE` adaptation reset, and 360° 3D surface viewer.
  - **`Airbag & Seatbelt SRS (0x250)`:** Dual `0x550` UUDT + `0x650` ISO-TP fault sweep, live 10-loop Ohm table with connector/clockspring callouts, GMW3110 `$04 -> 0x44` reset, and hard pyrotechnic safety interlock.
- **1-Click ESP32-P4 Handheld & ESP32-C6 Dongle Provisioning:** Compile local archives into SD-free `gunk_my03_11.gpack` (`--build-gpack`), push `.gpack` or firmware to `GunkDiag` over USB (`--push-gpack-usb`) or Wi-Fi 6 (`--push-gpack-wifi`), and update `GunkDong` wirelessly over WinRT BLE!

---

## Clickable `GunkDong` DIY Bill of Materials (Amazon, DigiKey & Mouser)

> [!WARNING]
> **Three Non-Negotiable DIY Hardware Rules:**
> 1. **Desolder `R2` (`120 Ω` / `121`)** on pre-made `SN65HVD230` (`VP230`) breakouts, and **never** apply `+12 V` to the ESP32-C6 SuperMini's underside `B+ / B-` LiPo pads (wire the `220 kΩ / 15 kΩ` `VBAT` divider strictly to pad **`0` / `GPIO 0`**).
> 2. **Use `TI TLIN1027DRQ1` (`SOIC-8`) for `U4` & `U5`:** **`L9637D` is NOT pin-compatible** with the `TLIN1027DRQ1` footprint (`Pin 2` is `EN` input on `TLIN1027DRQ1` vs `LO` output on `L9637D`; `Pin 3` is `NC` vs `VCC`; `Pin 5` is `GND`). Never bridge OBD Pin 7 and Pin 8 onto a single transceiver.
> 3. **Diode-OR & Switch `5 V` Buck Output:** Install `1N5822` Schottky diodes on OBD Pin 16 (`D1`) and `5 V` buck output (`D2`, cathode toward `5V` pad) with `SW1` (`HANDHELD` vs `PC`) so vehicle `+12 V` and laptop USB never clash.

| Ref | Qty | Component & Specification | Circuit Role | Clickable Supplier Links |
| :--- | :---: | :--- | :--- | :--- |
| **`U1`** | 1 | **`ESP32-C6 SuperMini`** *(4 MB Flash)* | Dual `TWAI0` + `TWAI1` + `UART1` + USB-C + BLE 5.0 MCU | [Amazon](https://www.amazon.com/s?k=ESP32-C6+SuperMini) • [DigiKey (`ESP32-C6-DEVKITM-1`)](https://www.digikey.com/en/products/result?keywords=ESP32-C6-DEVKITM-1) • [Mouser](https://www.mouser.com/c/?q=ESP32-C6-DEVKITM-1) |
| **`U2`** | 1 | **`SN65HVD230` (`VP230`)** `3.3 V` HS-CAN | `TWAI0` `500 kbps` HS-CAN (`GPIO 20/19`, **remove `R2` `120 Ω`!**) → OBD Pins 6 & 14 | [Amazon (`B00KM6XMXO`)](https://www.amazon.com/dp/B00KM6XMXO) • [DigiKey (`SN65HVD230DR`)](https://www.digikey.com/en/products/result?keywords=SN65HVD230DR) • [Mouser](https://www.mouser.com/c/?q=SN65HVD230DR) |
| **`U3`** | 1 | **`TH8056KDC`** *(or `NCV7356`)* `SOIC-8` | `TWAI1` `33.3k/83.3k` SW-CAN + `12 V` HVWU (`GPIO 18/14/2/3`) → OBD Pin 1 | [DigiKey (`2403135`)](https://www.digikey.com/en/products/result?keywords=2403135) • [Mouser (`NCV7356`)](https://www.mouser.com/c/?q=NCV7356) |
| **`U4, U5`** | 2 | **`TI TLIN1027DRQ1`** `SOIC-8` + DIP Adapter | **2x Isolated K-Line ICs:** `U4` (`GPIO 16/17/1`) → Pin 7; `U5` (`GPIO 16/7/6`) → Pin 8 | [DigiKey (`13563009`)](https://www.digikey.com/en/products/result?keywords=13563009) • [Mouser (`TLIN1027DRQ1`)](https://www.mouser.com/c/?q=TLIN1027DRQ1) • [Amazon `SOIC-8` Adapter (`B0716TB6X3`)](https://www.amazon.com/dp/B0716TB6X3) |
| **`D1, D2`** | 2 | **`1N5822`** (`3 A, 40 V` Schottky Diode) | `D1`: OBD Pin 16 `+12 V` protection; `D2`: `5 V` buck → `VBUS` OR-ing | [Amazon](https://www.amazon.com/s?k=1N5822+Schottky+Diode) • [DigiKey (`1N5822`)](https://www.digikey.com/en/products/result?keywords=1N5822) • [Mouser](https://www.mouser.com/c/?q=1N5822) |
| **`D3, D4`** | 2 | **`1N4007`** (`1 A` Reverse-Blocking Diode) | Series diodes feeding `2x 510 Ω 1/2 W` K-Line Pin 7 & Pin 8 master pull-ups | [Amazon](https://www.amazon.com/s?k=1N4007+diode) • [DigiKey (`1N4007`)](https://www.digikey.com/en/products/result?keywords=1N4007) • [Mouser](https://www.mouser.com/c/?q=1N4007) |
| **`PSU1, SW1`** | 1+1 | **`MP1584EN` `5 V 3 A` Buck** + **`SPDT` Switch** | Optional OBD `+12 V → 5 V` handheld OTG supply + `HANDHELD / PC` isolation | [Amazon (`B01MQGMOKI`)](https://www.amazon.com/dp/B01MQGMOKI) • [DigiKey (`OKI-78SR-5/1.5-W36-C`)](https://www.digikey.com/en/products/detail/murata-power-solutions-inc/OKI-78SR-5-1-5-W36-C/2259781) • [Amazon `SPDT`](https://www.amazon.com/s?k=mini+SPDT+slide+switch) |
| **`R_KIT, J1`** | Set | **`1/2 W` Metal-Film Resistors** + **`J1962M` Plug** | `220k/15k` `GPIO 0` `VBAT`, `6.49k` `LOAD`, `10k`+`2x 4.7k` `RXD`, `2x 510 Ω` K-Line | [DigiKey (`YAGEO 1/2W`)](https://www.digikey.com/en/products/result?keywords=YAGEO+MFR-50FTF52) • [Amazon `J1962M` Male Shell](https://www.amazon.com/s?k=OBD2+16+pin+male+connector+shell) |

---

## Building & Self-Testing from Source (`LLVM-MinGW`)

```powershell
# Runs Clean-Room Pre-Publish Scanner + builds GunkDongleSuite_9440.exe, Gunk68K.exe, Setup, J2534 & D-PDU DLLs:
powershell -NoProfile -ExecutionPolicy Bypass -File .uild_windows.ps1

# Execute 28/28 offline anti-brick, bootloader-whitelist, 3-stage CRC, .gpack & Dual-OTA self-tests:
.uild\GunkDongleSuite_9440.exe --selftest --offline
.uild\Gunk68K.exe --selftest --offline
```

---

## A Quick Note From My Workbench / Support 3AM Projects

Every circuit trace, clean-room protocol driver, Dual-OTA anti-brick flash guard, and late-night module upgrade in the **Gunk v3.0.0** ecosystem was built after hours at the workbench—usually well past 3 AM with the shop rabbit supervising. If `GunkDong`, `Gunk Dongle Suite`, or `GunkDiag` helped keep your car on the road, saved a trip to a dealer tool, or inspired your own DIY hardware build, consider fueling the next round of transceivers, connectors, and late-night coffee:

<p align="center">
  <a href="https://www.paypal.com/donate/?business=KK8LANY5RT7ZC&no_recurring=0&item_name=to+support+more+3AM+projects&currency_code=USD">
    <img src="https://img.shields.io/badge/Donate-PayPal-00457C?style=for-the-badge&logo=paypal&logoColor=white" alt="Donate via PayPal to support more 3AM projects" />
  </a>
</p>

<p align="center">
  <img src="assets/bench-and-bun-collage.jpg" alt="Late-night PCB hardware mods, board experiments, and shop supervisor rabbit" width="580" />
  <br />
  <sub><em>Late-night bench prototypes, PCB/thermal mods &amp; the shop supervisor.</em></sub>
</p>
