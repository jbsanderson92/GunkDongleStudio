> [!CAUTION]
> **PRE-CAR VERIFICATION BUILD (v2.4.6) — LIVE IN-VEHICLE RE-TESTING STILL REQUIRED**  
> While offline Ghidra disassembly, hard bootloader-address whitelisting (`verifyNoBootloaderOverlap`), 3-stage Stock-First CRC verification, and automated bench `--selftest` (`14/14` suites) have passed, **live in-vehicle re-testing is still pending** before daily-driver reliance. Always connect a **`12.5–14.2 V` regulated battery maintainer**, use a **verified wired USB-C data cable** (Bluetooth flashing is hard-blocked), and save full **`93LC66A` / ECU backups** before flashing any vehicle module.

# Clean-Room Engineering, Anti-Brick Bootloader Whitelist & 3-Stage CRC Architecture (`v2.4.6`)

## 1. Hard Bootloader Address Whitelist (Fail-Closed Before `$28` / `$34`)

Both `GunkDongleStudio` and `GunkDiag` enforce `verifyNoBootloaderOverlap(ecuId, segAddr, segLen, mode)` in RAM **before** transmitting any GMLAN `$28` (`DisableNormalCommunications`) or `$34` (`RequestDownload`) frame. Any segment touching an ECU's permanent Primary Bootloader or protected EEPROM aborts before touching CAN:

| Target Module | MCU Architecture | Permitted Application / Calibration / RAM Ranges | Permanently Hard-Blocked Ranges |
| :--- | :--- | :--- | :--- |
| **`02_TCM`** (`AW55-50SN`) | Renesas `SH7055` | `TCM Editor`: **`0x070000..0x07FFFF`** (`64 KB` CAL only)<br>Stock SPS `.zip`: `0x010000..0x07FFFF` | **`0x000000..0x00FFFF`** (`64 KB` Primary Bootloader; `0x000000..0x06FFFF` blocked in `TCM Editor`) |
| **`03_CIM`** (`12842079AA`) | Renesas `M16C/6N4` | `02_MOD749` RAM driver: volatile SRAM `0x000400..0x002BFF`<br>App Flash: **`0x0D0000..0x0FBDFF`** | **`0x0FC000..0x0FFFFF`** (Permanent Primary Boot ROM, reset vectors & CAN recovery) |
| **`05_REC`** & **`04_UEC`** | NEC `78K0` | App Flash: **`0x2900..0xEC5F`**<br>Stock SPS CAL `.gbf`: `0xF000..0xF7FF` | **`0x0000..0x28FF`** & **`0xF800..0xFFFF`** (Permanent Primary Bootloader) |
| **`16_ACC`** (`12758248CA`) | Freescale `MC9S12DG128` | `.gbf` banked `PPAGE` windows (`0x38..0x3E` @ `0x8000..0xBFFF`)<br>`$3B F7` 16B options: `0x0FE0..0x0FEF` | Unbanked fixed boot/reset block (**`0xF000..0xFFFF` / `PPAGE 0x3F`**) & protected EEPROM **`0x080A..0x0BE6`** |

---

## 2. 3-Stage Stock-First Checksum Gate

1. **Stage A — Prove CRC Math on Unmodified Stock First:** Before applying a single patch byte in RAM, an independent read-only verifier runs against the **unmodified factory `.gbf`** and requires an exact match against factory checksum words (`CIM` 3 Big-Endian `MCRF4XX` words @ `0x0D0000..0x0D0005`; `REC` `rom[0]=0x36` & `UEC` `rom[0]=0x8A` 8-bit runtime `B1000` sum over `0x2901..0xEC5F` + 16-bit Big-Endian GBF word; `ACC` 16-bit Big-Endian GBF word; `TCM` `64 KB` `0x070000..0x07FFFF` checksum).
2. **Stage B — Independent Post-Patch RAM Verification & Wire `CRC-32`:** After patching in RAM, an independent read-only pass re-verifies all bootloader and runtime `B1000` checksums, computes `SHA-256` parity digests across Studio and Handheld, and protects every USB-C chunk with COBS + IEEE `CRC-32`.
3. **Stage C — ECU Hardware `$A2` Programming State Gate:** After `$36` transfer completes, the flasher requires GMLAN `$A2` (`ReportProgrammingState == 0xE2 0x00`) directly from the ECU's permanent bootloader before issuing `$20` (`ReturnToNormalMode`) + `1,500 ms` post-flash transient `U2105..U2145` cleanup (`RPM == 0`).

---

## 3. Wired USB-C Flashing Lock & Stock `93LC66A` Immutability

- **Wired USB-C Required for All Flashing:** Connecting `GunkDong` over USB-C OTG immediately preempts and disconnects BLE. All `.gbf` module flashes and `93LC66A` writes require wired USB-C (`isUsbConnected() == true`); BLE is strictly restricted to Diagnostics, Live Gauges, and `<1s` `$3B F7` option toggles.
- **100% Unmodified Factory `93LC66A` Layout:** Saab's 512-byte mirrored `93LC66A` EEPROM layout (`B1000-36` @ `0x0DD69B`) is **never** resized or altered. All `5-ISK` secondary ISKs and `<1s` `$3B F7` options (`No-ICM Clean Delete`, `MAUTO` Wheel Shifters, `Sport`/`Winter` `0x380` Drive Mode) live inside `12842079AA` M16C flash / Gunk option storage so `93LC66A` stays 100% factory Tech-2 compatible. Before `03_CIM` flash operations, `GunkDiag` enforces Wired USB-C + `VBAT >= 12.0 V` + Maintainer confirmation + Valid Hitag2 Key check, and auto-saves a read-only `512 B` backup to `/GUNKYstuff/BACKUPS/CIM_<VIN>_93LC66A.bin`.

---

## 4. Clean-Room & Partition Separation Guarantees

- **Zero OEM Binaries or Secret Tables in Git:** Zero `.gbf`, `.utl`, OEM `.bin`/`.dll`/`.jar`, `rfile000.000`, `tech2.bin`, `eprom.bin`, `SAS.bin`, proprietary `.WAD`/`.GRP`/`.PHD`/`.GBC` ROMs, or raw `$27` secret lookup tables are committed to any repository, enforced automatically by the pre-build scanner in `build_windows.ps1`.
- **Dual-Partition `app0` / `app1` Executable Separation (`GunkDiag`):** `app0` (`0x10000`, Saab Diagnostics) links **zero** game code; `app1` (`0x650000`, `GunkArcade_GPL`) is a standalone open-source executable (`Freedoom`, `OpenLara (.PHD Engine)`, `CubeBoy (8-Bit Handheld)`, `Gunk City 3D`) linking **zero** Saab diagnostic or `GunkDong` code.

---

*Independent aftermarket diagnostic project compatible with 1998–2011 Saab vehicles. Not affiliated with, sponsored by, or endorsed by Saab AB, Scania CV AB, Hedin Parts & Logistics, or General Motors.*
