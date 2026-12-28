# Gunk Dongle™ & Gunk Dongle Studio™ — Release Notes (`v2.0.1` — *"Bandaid Update"*)

**Release Date:** December 2026  
**Patch Codename:** **"Bandaid Update"**  
**Author:** John Benjamin Sanderson / Sanderson Tech LLC  
**License:** [`PolyForm Noncommercial License 1.0.0`](https://polyformproject.org/licenses/noncommercial/1.0.0/) (Firmware & Software) / `CC BY-NC-SA 4.0` (Hardware Pinout & Schematics)

> [!CAUTION]
> **Do Not Flash ECUs Yet — Diagnostics / Bench Release (`v2.0.1 SAFETY NOTE`)**  
> **`v2.0.1 SAFETY NOTE: Do NOT use for ECU flashing until live in-car J2534 stress testing is completed.`**  
> Treat `v2.0.1` strictly as a **diagnostics, telemetry, and bench/in-car validation release** while full J2534 error-path and multi-frame stress testing are being road-tested.

- **Windows Companion App & 32-Bit J2534 Driver Repo:** [`https://github.com/jbsanderson92/GunkDongleStudio`](https://github.com/jbsanderson92/GunkDongleStudio)
- **Hardware & ESP32-C6 Firmware Repo:** [`https://github.com/jbsanderson92/GunkDong`](https://github.com/jbsanderson92/GunkDong)
  - Direct `.bin` Firmware Downloads: `firmware/bin/GunkDongle_v2.0.1_Update.bin` (`0x10000` app update, preserves saved NVS settings) & `firmware/bin/GunkDongle_v2.0.1_FullFlash_0x0.bin` (`0x00000` 4 MB blank-board factory flash)

---

## What's Fixed in `v2.0.1` (*"Bandaid Update"*)

### 1. `GunkDongleJ2534.dll` & `GunkDongleStudio.exe` (`v2.0.1`) Safety & J2534-1 Compliance
- **Strict COBS & J2534 RPC Sequence Verification:** Flushes stale RX bytes before every request, attaches monotonically incrementing `seq`, and verifies `rx_seq == expected_seq` (and expected reply opcode), silently discarding late/stale packets until the matching sequence arrives or deadline expires.
- **Real `PassThruWriteMsgs` Error & `pNumMsgs` Reporting:** Sets `*pNumMsgs` strictly to the count of messages confirmed ACKed/completed by the ESP32-C6 and returns `ERR_TIMEOUT` (`0x09`), `ERR_BUFFER_FULL`, or `ERR_FAILED` (`0x07`) with descriptive `PassThruGetLastError()` text whenever CAN ACK or ISO-TP `0x30` Flow Control times out.
- **Removed `COM1..COM64` Blind Serial Probing:** Both `GunkDongleJ2534.dll` and `GunkDongleStudio.exe` now enumerate present serial ports strictly via Windows SetupAPI (`SetupDiGetClassDevs` + `SPDRP_HARDWAREID`) and USB Registry matching **`VID_303A` only**, returning `ERR_DEVICE_NOT_CONNECTED` (`0x08`) immediately without touching non-Espressif COM ports.
- **Disabled Unfinished K-Line (`ISO9141` / `ISO14230`) in J2534:** Sets `ISO9141 = 0` and `ISO14230 = 0` in `HKLM\Software\WOW6432Node\PassThruSupport.04.04\Gunk Dongle` (`CAN = 1`, `ISO15765 = 1`, `PS_J1850VPW = 0`, and SW-CAN extensions only) and returns `ERR_INVALID_PROTOCOL_ID` (`0x03`) in `PassThruConnect` (`"K-Line (ISO9141/ISO14230) is disabled in v2.0.1 firmware"`).
- **Honest Bench vs. Live Vehicle Page 3 J2534 Self-Test:** `GunkDongleJ2534Probe32.exe` now transmits a live `0x7DF` (`02 01 00`) 500 kbps CAN probe and reads real `READ_VBATT`:
  - **On Desk (`0.00 V`, no CAN peer):** Reports `DRIVER & USB RPC: PASS  |  VEHICLE BUS: NOT CONNECTED (0.00 V, CAN TX correctly reported NO-ACK / ERR_TIMEOUT)`.
  - **On Powered 500 kbps Vehicle Bus (`VBAT >= 11.0 V` & `0x7DF` ACKed):** Reports `FULL PASS — DRIVER, VBAT (XX.XX V) & LIVE 500 KBPS CAN ACK VERIFIED`.

### 2. Paired ESP32-C6 Firmware (`v2.0.1`) Safety & BLE Security Fixes
- **Real CAN & ISO 15765 (`ISO-TP`) TX Error Propagation:** Verifies hardware CAN ACK and TWAI controller state (`Bus-Off` / `Error-Passive`), auto-recovers stalled TX buffers, and enforces `N_Bs = 1000 ms` `0x30` Flow Control + Consecutive Frame ACK checks so unacknowledged frames never report `STATUS_NOERROR`.
- **Truthful `READ_VBATT` & `ATRV` (`0 mV` on Desk):** Removed hardcoded `12.6 V` (`12600 mV`) fallback; reports `0 mV` (`0.0 V`) whenever `GPIO0` is below `VBAT_ADC_MIN_VALID_MV` and no fresh CAN battery frame arrived within the last `1500 ms`.
- **BLE Security Lockdown:** Enforces `s_bound_host_id` + 60s pairing window on wireless COBS (`6E400001-...`), sandboxes wireless BLE ELM327 (`0xFFF0`/`0xFFE0`) to standard OBD-II diagnostic IDs while blocking SW-CAN/HVWU and UDS write/security/routine SIDs (`ACCESS DENIED (USB ONLY)\r>`), and auto-sleeps BLE advertising after 5 minutes of silent parked CAN bus.
