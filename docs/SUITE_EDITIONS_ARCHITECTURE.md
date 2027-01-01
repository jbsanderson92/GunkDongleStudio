# GunkSuite 3-Edition Platform Architecture (`include/suite_edition.h`)

To keep menus razor-focused, guarantee zero cross-platform flashing hazards, and keep per-platform compressed calibration packs compact (`~450 KB – 1.2 MB`, fitting SD-card-free inside the 16 MB ESP32-P4 handheld's internal flash), GunkSuite splits vehicle-specific calibration and immobilizer workflows into **three dedicated editions** built atop one shared transport & staging core (`GunkDong` COBS / BLE 5.0 / USB-C / 32-bit SAE J2534-1/2 / 4 MB `blkx_stage` `GDJ2` / `Gunk68K` Tech 2 VM / `GunkSPS (Gunk Standalone Programming System)`):

## 1. `DongleSuite93BLS.exe` — `SUITE_EDITION_93NG_BLS` *(Active Production Target)*
- **Window Title:** `Gunk Dongle 9-3NG & BLS Suite`
- **Supported Vehicles:** 2003–2014 Saab 9-3NG (`YS3F` / `9440`) and 2006–2010 Cadillac BLS (`9460`)
- **Physical Buses:**
  - `500 kbps` Dual-Wire HS-CAN P-Bus (OBD Pins 6/14)
  - `33.333 kbps` Single-Wire GMLAN I-Bus (OBD Pin 1 via `TH8056KDC` with `12 V` HVWU)
- **Architecture & Compile Gates (`SUITE_ENABLE_9440_M16C_CIM = 1`):**
  - Shared Renesas M16C `03_CIM` (`12842079AA` + `867 B` `MOD749` RAM driver @ `0x000400`) and dual-bank `512 B` `93LC66A` (`24/24` MCRF4XX CRC) immobilizer EEPROM architecture.
  - Enforces strict hardware/year Cross-Flash Shield (`12803037`/`12803038` -> `12842079AA`; hard-blocks `2003–2005` pre-facelift CIMs and `2010+` `12821667BA` downgrades).

## 2. `DongleSuite95OG93.exe` — `SUITE_EDITION_95_OG93` *(Phase 2 Profile & Guidelines)*
- **Window Title:** `Gunk Dongle 9-5 & OG 9-3 Suite`
- **Supported Vehicles:** 1998–2010 Saab 9-5 (`9600`) and 1998–2003 OG Saab 9-3 (`9400`)
- **Physical Buses:**
  - `500 kbps` P-Bus (Trionic 7 & Trionic 5 CAN)
  - `47.619 kbps` Saab I-Bus
  - `10.4 kbps` ISO 14230 KWP2000 Dual K-Line on **OBD Pin 7** and **Saab Pin 8** (`TWICE`, `DICE`, `MIU`, `SID`, `ACC`, Bosch ABS/ESP, Xenon AHL)
- **Isolation Guardrail (`SUITE_ENABLE_9440_M16C_CIM = 0`, `SUITE_ENABLE_95_OG93_KLINE = 1`):**
  - Compile-gates 9440 GMLAN `$A5`/`$34` M16C CIM/body flashers completely out so 9440 GMLAN boot sequences can never be transmitted on a 9600/9400 bus.

## 3. `DongleSuiteOpel.exe` — `SUITE_EDITION_OPEL` *(Phase 3 Profile & Guidelines)*
- **Window Title:** `Gunk Dongle Opel & Vauxhall Suite`
- **Supported Vehicles:** Opel / Vauxhall Vectra C, Signum, Astra H, Zafira B, and Corsa D
- **Physical Buses:**
  - `500 kbps` HS-CAN (OBD Pins 6/14)
  - `95.238 kbps` MS-CAN (Infotainment / ECC)
  - `33.333 kbps` SW-CAN (OBD Pin 1)
  - KWP2000 K-Line on Pins 7/12
- **Isolation Guardrail (`SUITE_ENABLE_9440_M16C_CIM = 0`, `SUITE_ENABLE_OPEL_CARPASS = 1`):**
  - Strictly isolates Opel `1 KB` `93LC76` and Motorola `HC912`/`9S12` CIM layouts, Corsa D BCM immobilizer state machines, and 4-digit numeric **CarPass PIN** workflows from Saab/Cadillac BLS `512 B` `93LC66A` M16C routines.

---

## Portable USB Mode (`portable_data\`) & `[ Make Portable (.zip) ]`
When a `portable_data\` folder exists alongside `DongleSuite93BLS.exe` (or `Gunk68K.exe`), all runtime storage resolves relative to the executable directory via `GetModuleFileNameW` instead of `%LOCALAPPDATA%\GunkSuite\`:
- `portable_data\sps_cache\` — User-supplied `.gbf` / `.zip` calibration packs for `GunkSPS`
- `portable_data\tech2\` — Working `gunk_tech2_work.bin` (`32 MB`) + `gunk_tech2_work.cow` overlay
- `portable_data\vault\` — Offline `$27` security table vault (`sec_vault.bin`)
- `portable_data\backups\` — Pre-flash `512 B` `93LC66A` EEPROM & module backups
- `portable_data\firmware\` — Latest `GunkDong` (`ESP32-C6`) & `GunkDiag` (`ESP32-P4`) `.bin` images

Use **`[ Make Portable (.zip) ]`** in the header bar or `DongleSuite93BLS.exe --make-portable <out.zip> [--clean-shareable]` to generate either a **Clean Shareable Portable** archive (zero OEM ROMs/vault dumps) or a **Personal Full Portable USB** archive.
