> [!CAUTION]
> **PRE-CAR VERIFICATION BUILD (`v2.4.6-pretest`) — LIVE IN-VEHICLE RE-TESTING STILL REQUIRED**  
> `v2.4.6-pretest` has passed offline disassembly, permanent-bootloader address whitelisting (`verifyNoBootloaderOverlap`), 3-stage stock-first + runtime `B1000` CRC proofs, and **22/22 `--selftest --offline` checks (`EXIT_CODE=0`)**, and **still requires live in-vehicle re-testing** before daily-driver reliance.  
> Software, firmware patches, schematics, and documentation are provided strictly **"AS IS" without warranty of any kind**. Modifying ECU/CIM/TCM/ACC/UEC/REC/BCM firmware or coding, actuating windows/relays, altering exterior lighting/brake strobes, or servicing SRS/Airbag systems carries inherent risk of vehicle immobilization, component damage, or personal injury; users assume all responsibility for off-road/local-law compliance, pinch/visibility safety, regulated **`12.5–14.2 V` battery maintainer** support, **wired USB-C flashing** (BLE is hard-blocked for flashing), and saving full EEPROM/flash backups first.  
> **Dual K-Line Hardware Warning:** Never plug a single-transceiver bridged `Pin 7 + Pin 8` K-Line adapter into Dodge / Plymouth / Chrysler / Mopar vehicles (which carry switched power/SCI on OBD Pin 8); always use `GunkDong`'s two isolated K-Line transceivers (`U4` Pin 7 + `U5` Pin 8) for safe universal operation.

# Clean-Room Engineering, 5-Layer Recovery & Safety Architecture (`GunkDongleStudio` v2.4.6)

## 1. 5-Layer Mid-Flash Cable-Pull & Power-Loss Recovery
1. **OBD-Powered `GunkDong` Autonomous `$3E` (`TesterPresent`) Session-Hold:** On USB-C cable pull or Windows PC crash mid-flash, OBD-powered `GunkDong` discards any partial COBS/CRC32 frame and autonomously maintains GMLAN `$3E` (`TesterPresent`) keep-alive frames so the target ECU remains in its unlocked bootloader session awaiting reconnect.
2. **`.wal` Write-Ahead Resume Journal (PC & Handheld SD):** `GunkDongleStudio` and `GunkDiag` log target VIN, ECU ID, `SHA-256` image digest, and committed `$36` block progress to a persistent `.wal` Write-Ahead Resume Journal before and during every transfer.
3. **Permanent Primary Bootloader Address Whitelist (`verifyNoBootloaderOverlap`):** Fail-closes in RAM **before** `$28` / `$34`:

| Target Module | MCU Architecture | Permitted Application / Calibration / RAM Ranges | Permanently Hard-Blocked Ranges |
| :--- | :--- | :--- | :--- |
| **`02_TCM`** (`AW55-50SN`) | Renesas `SH7055` | `TCM Editor`: **`0x070000..0x07FFFF`** (`64 KB` CAL only)<br>Stock SPS `.zip`: `0x010000..0x07FFFF` | **`0x000000..0x00FFFF`** (`64 KB` Primary Bootloader; `0x000000..0x06FFFF` blocked in `TCM Editor`) |
| **`03_CIM`** (`12842079AA`) | Renesas `M16C/6N4` | `02_MOD749` RAM driver: volatile SRAM `0x000400..0x002BFF`<br>App Flash: **`0x0D0000..0x0FBDFF`** | **`0x0FC000..0x0FFFFF`** (Permanent Primary Boot ROM, reset vectors & CAN recovery) |
| **`05_REC`** & **`04_UEC`** | NEC `78K0` | App Flash: **`0x2900..0xEC5F`**<br>Stock SPS CAL `.gbf`: `0xF000..0xF7FF` | **`0x0000..0x28FF`** & **`0xF800..0xFFFF`** (Permanent Primary Bootloader) |
| **`16_ACC`** (`12758248CA`) | Freescale `MC9S12DG128` | `.gbf` banked `PPAGE` windows (`0x38..0x3E` @ `0x8000..0xBFFF`)<br>`$3B F7` options: `0x0FE0..0x0FEF` | Fixed boot/reset block (**`0xF000..0xFFFF` / `PPAGE 0x3F`**) & protected EEPROM **`0x080A..0x0BE6`** |

4. **Wired USB-C Flash Lock:** All `.gbf` / `.bin` flashes and `93LC66A` writes hard-require a verified wired USB-C link (`BLE` is strictly blocked for flashing).
5. **3-Stage Stock-First + Runtime `B1000` CRCs + `$A2` Gate + `1,500 ms` Post-Flash Sweep:** Stage A proves checksum math on unmodified stock `.gbf` first -> Stage B independently re-verifies patched RAM bootloader + runtime `B1000` CRCs + Studio/Handheld `SHA-256` parity + wire COBS `CRC-32` -> Stage C requires ECU bootloader `$A2 == 0xE2 0x00` before `$20` reboot and executes a `1,500 ms` post-flash `U2105..U2145` neighbor communication DTC sweep (`RPM == 0`).

## 2. Stock `93LC66A` Immutability & Clean-Room Guarantees
- **100% Unmodified Factory `93LC66A` Layout:** Saab's 512-byte mirrored `93LC66A` EEPROM (`Key #1` intact) is never resized or altered; `5-ISK` `(32-bit IDE + 48-bit ISK)` multi-car key slots (`ISK_VAULT`) and `<1s` `$3B F7` options reside in M16C flash / Gunk option storage.
- **Zero OEM Bytes or Private Shop IP in Git:** Zero `.gbf`, `.utl`, OEM `.bin`/`.dll`/`.jar`, `rfile*`, `tech2*`, `eprom*`, `SAS*`, commercial ROMs/WADs, or `$27` secret tables exist in this repository (`build_windows.ps1` pre-build scanner enforced).

## 3. Legal Disclaimers & Trademark Non-Affiliation
- **"AS IS" No-Warranty Disclaimer:** PROVIDED STRICTLY **"AS IS"**, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED. IN NO EVENT SHALL JOHN BENJAMIN SANDERSON OR SANDERSON TECH LLC BE LIABLE FOR ANY CLAIM, VEHICLE IMMOBILIZATION, MODULE DAMAGE, PERSONAL INJURY, OR INCIDENTAL/CONSEQUENTIAL DAMAGES.
- **Trademark Non-Affiliation Notice:** Independent aftermarket diagnostic and research project compatible with 1998–2011 Saab vehicles. Not affiliated with, sponsored by, or endorsed by Saab AB, Scania CV AB, Hedin Parts & Logistics, or General Motors.
