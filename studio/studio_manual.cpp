/*
 * GunkDongleStudio(TM) v2.2 - Built-In Gunk Dongle User Manual & Printable HTML Exporter
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "studio_manual.h"

#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <vector>

#include "studio_theme_v246.h"

namespace gd_studio {
namespace manual_ui {

namespace {

STUDIO_USE_ACTIVE_THEME_COLORS();

struct ManualSectionItem {
  const wchar_t *heading;
  const wchar_t *plainEnglish;
  const wchar_t *techDetail;
};

struct ManualChapterDef {
  const wchar_t           *title;
  const wchar_t           *pillTag;
  Gdiplus::ARGB            accent;
  const ManualSectionItem *items;
  size_t                   itemCount;
};

static const ManualSectionItem kCh1Items[] = {
  {
    L"HS-CAN P-Bus (OBD-II Pins 6 & 14 \u2014 500 kbps)",
    L"Plain English: High-Speed Powertrain CAN connects directly to your Engine (Trionic 8), Transmission (AW55-50SN / AF40), ABS/ESP, and CIM.",
    L"Technical: Driven by ESP32-C6 TWAI0 at 500.0 kbps (Pin 6 CAN-H, Pin 14 CAN-L) with hardware ISO 15765-2 multi-frame segmentation (up to 4,128 B PDUs, automatic STmin floor >= 1,500 us)."
  },
  {
    L"Single-Wire CAN I-Bus (OBD-II Pin 1 \u2014 33.333 kbps + 12V HVWU)",
    L"Plain English: Single-Wire Body CAN talks to Saab climate control (ACC), exterior lighting (UEC/REC), steering wheel buttons, SID, and door modules \u2014 even waking sleeping modules cleanly.",
    L"Technical: Driven by TWAI1 + high-voltage SW-CAN transceiver on OBD Pin 1. Supports 33.333 kbps Normal Mode, 83.333 kbps High-Speed Mode, Sleep, and timed +12V High-Voltage Wake-Up (HVWU, 5 ms pulse + 150 ms settle on CAN ID 0x100)."
  },
  {
    L"Dual Isolated K-Line Routing Profiles (OBD-II Pin 7 & Pin 8)",
    L"Plain English: Older Saabs (OG 9-3, OG 9-5, 9000) use single-wire K-Line on Pin 7 for engine/OBD and Saab-specific Pin 8 for body, SRS, TWICE, and MIU diagnostics.",
    L"Technical: Dual TLIN1027 transceivers support ISO 9141-2 and ISO 14230 (KWP2000) at 10,400 / 9,600 baud with hardware TX echo-stripping, 25 ms/25 ms KWP Fast-Init, 5-Baud Slow-Init (0x33), and Tech2Win J1962 pin-switching profiles (Auto, Force Pin 7, Force Saab Pin 8)."
  },
  {
    L"GPIO0 VBAT Divider Calibration (220k / 15k)",
    L"Plain English: Measures live vehicle battery voltage on OBD Pin 16 so ECU/TCM flashing automatically blocks if your battery sags below 11.40 V.",
    L"Technical: GPIO0 samples OBD Pin 16 through a precision 220 kOhm / 15 kOhm divider (nominal ratio = 15.667x, ratio_milli = 15667) using 32x oversampled middle-24 ADC trimmed averaging plus a configurable 0..600 mV post-Schottky diode offset persisted in C6 NVS."
  },
  {
    L"Physical BOOT Button (Short BLE Wake vs 3-Second Factory Reset)",
    L"Plain English: A quick tap wakes Bluetooth if it went to sleep; holding the button for 3 seconds resets all saved dongle settings back to safe factory defaults.",
    L"Technical: Tap < 0.4 s triggers immediate BLE 5.0 advertising re-arm when USB-C is idle. Holding BOOT >= 3.0 s flashes rapid Amber warning pulses and restores factory NVS defaults (LED theme, BLE bonding, VBAT cal, and Comfort/ACC configs) without erasing firmware."
  }
};

static const ManualSectionItem kCh2Items[] = {
  {
    L"Main GPIO8 Addressable RGB LED & GPIO15 Bluetooth LED",
    L"Plain English: Your dongle shows its live communication mode by color on the main RGB LED, while the secondary blue LED indicates wireless phone/handheld activity.",
    L"Technical: GPIO8 drives the primary WS2812 RGB status LED (5..100% PWM brightness scaling). GPIO15 drives the dedicated BLE status indicator (configurable between Flash-on-TX/RX, Solid Blue when connected, or Stealth Off via GD_LED_BLE_PIN15_OFF_BIT)."
  },
  {
    L"Static vs Pulsing Idle Breathing",
    L"Plain English: When plugged in and waiting for commands, the main LED can either glow steadily or gently breathe so you know the dongle is alive and healthy.",
    L"Technical: Controlled by GD_LED_STYLE_STATIC_BIT (bit 0 of idle_style in GdLedConfig). Default idle color is Gunk Emerald (#0E7A3A), fully customizable via Studio's live HSV/Hex picker with 1.5 s live hardware preview."
  },
  {
    L"All 8 Active Protocol Colors",
    L"Plain English: The instant any app talks through Gunk Dongle, the LED switches to that protocol's signature color so you can tell at a glance what mode is active.",
    L"Technical: 8 individually customizable protocol slots in proto_rgb[8]: [0] COBS USB (Studio native), [1] COBS BLE (GunkDiag wireless), [2] SAE J2534 / ISO 22900-2 D-PDU, [3] SLCAN / Lawicel, [4] Mobile ELM327 BLE, [5] SavvyCAN GVRET, [6] ISO 9141 / KWP K-Line, [7] Dual-CAN Raw Passthrough."
  },
  {
    L"Universal MAIN LED SEND / RECEIVE STATUS & Pickable TX/RX Strobe Color",
    L"Plain English: Pick any custom strobe color (default Cyan #00C8FF) so the main RGB LED crisply flickers on active data bursts across Tech2Win, J2534, Studio, ELM327, or K-Line.",
    L"Technical: Configured via GdLedConfig::idle_style (0x00 = FLASH TX + RX, 0x10 = FLASH TX ONLY, 0x08 = OFF) and 44-byte GdLedConfig::txrx_rgb ('GLE4' NVS). Uses a 28 ms ON / 28 ms cooldown strobe gate across all active transports while suppressing unrequested background car CAN broadcasts in passive GD_MODE_IDLE."
  },
  {
    L"Comfort Blinker Amber Sync & Mid-Flash $3E Session-Hold Status",
    L"Plain English: The dongle can blink crisp Amber in 1:1 rhythm with your Saab's turn signals, and pulses high-priority Amber if USB-C unplugs mid-flash while holding the ECU alive.",
    L"Technical: When blink_with_comfort == 1, comfort-blinker pulses mirror 0xFF9600 Amber onto GPIO8. During an armed flash recovery pause (GD_HB_FLG_SESSION_HELD_ALIVE), GPIO8 indicates active autonomous 2,000 ms $3E 00 TesterPresent keepalive until Studio reconnects."
  }
};

static const ManualSectionItem kCh3Items[] = {
  {
    L"Why ECU & TCM Flashing Is Strictly USB-C Only",
    L"Plain English: Flashing a powertrain module demands rock-solid timing with zero dropped packets \u2014 so Studio only allows reading and flashing over a wired USB-C cable.",
    L"Technical: USB-C CDC/JTAG gives deterministic sub-millisecond framing and zero RF interference. Connecting USB-C immediately halts BLE advertising and disconnects any wireless client (100% exclusive CPU + TWAI priority). Use Page 1's 3-second PRNG CRC-32 Cable Tester to verify your USB-C cable before flashing."
  },
  {
    L"Standalone BLE 5.0 Mobile ELM327 (Car Scanner / Torque)",
    L"Plain English: Unplug the USB-C cable and Gunk Dongle automatically turns into a fast Bluetooth OBD-II scanner for your iPhone or Android phone.",
    L"Technical: 150 ms after USB-C VBUS/session closes, the ESP32-C6 re-arms BLE 5.0 advertising ('Gunk Dongle-##') exposing GATT service 0xFFF0 (Notify 0xFFF1 / Write 0xFFF2) for Car Scanner ELM OBD2, Torque Pro, and OBD Fusion, alongside Nordic/COBS UUID 6E400001 for 1-to-1 bonded GunkDiag\u2122 handhelds."
  },
  {
    L"Automatic < 25 ms COM Port Yielding for ISO 22900-2 D-PDU & SAE J2534",
    L"Plain English: You never have to close Studio before launching Tech2Win, TrionicCANFlasher, or SPS \u2014 Studio lets go of the USB port automatically and reconnects when you're done.",
    L"Technical: GunkDongleJ2534.dll and GunkDongleDPDU.dll pulse the named Win32 event Local\\GunkDongleYieldComPort inside PassThruOpen / PDUConstruct. Studio's high-priority watcher thread releases the COM handle in < 25 ms (and suppresses yielding whenever a TCM flash or unplug-recovery job is active!)."
  }
};

static const ManualSectionItem kCh4Items[] = {
  {
    L"1-Pass Gunk Modules & <1 Second Live Option Tuning ($1A F7 / $3B F7)",
    L"Plain English: Flash any supported 2003\u20132006 Saab 9-3 module (CIM, REC, UEC, ACC) ONCE in the [Gunk Modules] tab \u2014 installing all clean-room upgrades together \u2014 and then customize every option instantly in < 1 second inside [Extra Factory Gunk] with the dongle unplugged afterward!",
    L"Technical: Zero autonomous CAN bus-spoofing is ever injected by GunkDong or GunkDiag. Instead, each Gunked ECU runs verified in-ECU code caves controlled by a 16-byte $1A F7 / $27-gated $3B F7 GunkModOptionBlock with post-flash $20 + 1,500 ms neighbor U2105..U2145 transient U-code sweep."
  },
  {
    L"Pickable Steering-Wheel MAUTO Sentronic Shifters (Zero-P0826 Guarded)",
    L"Plain English: Turn any pair of standard steering-wheel buttons (such as SEEK>> / <<SEEK or VOL+ / VOL- or SID UP / SID DOWN) into crisp Sentronic (+) / (-) paddle shifters automatically whenever you slide your floor shifter into M (Manual)!",
    L"Technical: In P/R/N/D, mapped wheel buttons work normally on I-Bus 0x290 for radio/SID. In M-gate (0x320 M-gate flag), CIM caves 0x0F0DC0 & 0x0F0EA0 mute mapped button bits from outgoing I-Bus 0x290 and assert factory Sentronic Up (0x40) / Down (0x20) in CIM P-Bus 0x381 byte 6 (0x067E), leaving Pin-4 resistor presence (0x1328 bit 0x40) untouched (zero B2810) and enforcing strict mutual exclusion (Up && Down -> 0x00 neutral, zero TCM P0826)."
  },
  {
    L"3-Mode Smart LED Bulb Diagnostics (UEC & REC) & ACC VBAT >= 12.0 V Stepper Guard",
    L"Plain English: Stop LED bulbs from strobing while parked WITHOUT losing real burned-out bulb warnings on your SID, and protect climate flap motors during cold battery starts!",
    L"Technical: Per-circuit 3-mode bulb selector offers Halogen Stock, Smart LED (disables off-state cold-strobe !0xFD6A..0xFD73=0x02 while keeping ~75 mA warm open-load check ON), or Full LED (all open-load checks & 0x370/0x380 bits OFF). UEC <28 mph cornering fogs hook upstream at 0xAF33 (zero B3867-01), REC blanks 0xFE54 strictly during 3x CHMSL OFF-gaps (zero B3883/P0571), and ACC waits for VBAT >= 12.0 V (0x239A >= 0x78) with zero active flap calibration (0x286E/0x28F4 == 0, zero B0228/B0413)."
  }
};

static const ManualSectionItem kCh5Items[] = {
  {
    L"Why Strict 64 KB CAL-Only Mode (0x070000..0x07FFFF) Is Safe",
    L"Plain English: TCM Suite only ever reads and flashes the 64 KB shift-calibration data zone \u2014 leaving the transmission's 384 KB operating system and 64 KB bootloader completely untouched.",
    L"Technical: Operates exclusively on Renesas SH7055 Module-03 partition 0x070000..0x07FFFF (65,536 B raw .bin with 0x12345678 magic, or 65,556 B .gbf with 20 B header @ 0x06FFEC). Saves & verifies an immutable TCM_<CalPN>_GOLDEN_STOCK.bin before unlocking flashing and updates the disassembled 0x020B60 ~word32_be tail checksum at 0x07FFF4."
  },
  {
    L"Drive Mode Targets: Normal Only vs Always-On Sport vs Normal + Sport",
    L"Plain English: Most 2003\u20132006 Saab 9-3s don't have a physical Sport button on the shifter. 'Always-On Sport' copies Aisin's factory Sport shift map directly into regular Drive ('D') so you get crisp Sport shifting full-time!",
    L"Technical: Three drift-free rebuild targets from base_cal: (1) Normal Only (edits 0x94C4 + 0x9DC4 only; 0xA004 Sport untouched), (2) Always-On Sport (samples OEM Sport 0xA004 onto 0x94C4 + 0x9DC4 breakpoints before applying deltas), and (3) Normal + Sport Both (dual-family scaling across Normal and Sport; Winter 0x9944 remains dedicated to actual Winter mode)."
  },
  {
    L"TCC Lockup (0x6534), Torque Limiters (0x1ACA) & Sentronic Floors (0xC606)",
    L"Plain English: Fine-tune highway torque-converter lockup speed, raise internal gearbox torque caps for Stage-1 tuned engines, and allow earlier manual Sentronic (+/-) upshifts.",
    L"Technical: TCC adjusts 3rd\u20135th Lock & Unlock curves @ 0x6534 (-15..+15 km/h). Per-gear Torque Limiters @ 0x1ACA (8 x BE u16 in 0.1 Nm) adjust slots [1..3] (1st\u20132nd, 280..420 Nm) and [4..6] (3rd\u20135th, 300..420 Nm) while leaving [0] & [7] untouched. Sentronic floors @ 0xC606 & 0xC60E scale 0..-25%."
  },
  {
    L"The 4 Automatic Hardware Safety Clamps",
    L"Plain English: Even if you drag a 3D point aggressively, four built-in engineering guardrails prevent impossible shift overlap, gear hunting, or over-revving past redline.",
    L"Technical: Verified on every edit & dry-run: (1) Left-to-right pedal monotonicity (Y[pt] >= Y[pt-1]), (2) Upshift gear separation >= +62 N_out (+3.0 km/h) between adjacent gears, (3) Mechanical engine RPM ceiling (<= maxRpmCap, hard cap 6,500 RPM; disabled sentinels >= 5200 are strictly immutable), and (4) Anti-hunting hysteresis (Downshift <= Upshift - 62 N_out; TCC Unlock <= Lock - 42 N_out)."
  },
  {
    L"What Happens If USB-C Unplugs Mid-Flash (Case A vs Case B Recovery)",
    L"Plain English: If your laptop cable gets bumped out mid-flash while the dongle is still plugged into the car's OBD port, the dongle keeps the TCM session alive by itself until you plug USB-C back in!",
    L"Technical: Studio writes tcm_flash.wal and arms GD_CMD_JOB_ARM before erase. Case A (USB-C unplugged, +12V OBD intact): ESP32-C6 autonomously transmits $3E 00 every 2,000 ms (ecu_session_held_alive == 1) and tracks last_ecu_acked_offset on 0x76 responses \u2014 replugging resumes $36 00 directly from the exact block with ZERO re-erase! Case B (+12V OBD power also lost): S3 session resets cleanly to bootloader/ROM readiness and Studio offers 1-click Full Re-Flash of Tuned 64 KB CAL or Golden Stock."
  }
};

static const ManualSectionItem kCh6Items[] = {
  {
    L"100% Passive Offline Local Calibration & Security Archive Import",
    L"Plain English: Gunk Dongle Studio ships with zero GM/Saab files inside it and never connects to the internet \u2014 instead, it quietly reads your own existing TIS or Tech2Win installation on your PC.",
    L"Technical: Uses passive CreateFileW / ReadFile + clean-room in-memory ZIP/DEFLATE .jar extraction to locate contiguous 3x256x13 (9,984 B) 11-opcode security step tables and 33,554,432 B Tech 2 PCMCIA channel/SAS records. NEVER calls LoadLibrary on OEM DLLs, NEVER accepts manual keys or external calculators, and NEVER logs or displays raw $27 seed/key hex."
  },
  {
    L"Machine-Salted Vault Cache & Deduplicated Calibration .zip Packages",
    L"Plain English: Once scanned, your security vault is encrypted to your Windows PC so you only have to set it up once, and any messy SPS calibration folders are neatly packed into clean .zip archives.",
    L"Technical: Caches a machine-salted obfuscated SCV1 blob + IEEE CRC-32 at %LOCALAPPDATA%\\GunkDongleStudio\\Vault\\sec_vault.bin. SPS folder indexing packs deduplicated .gbf / .utl modules into %LOCALAPPDATA%\\GunkDongleStudio\\Packages\\*.zip while automatically skipping *ghidra* directories and *.rep project files."
  },
  {
    L"SD-Free GunkDiag\u2122 Handheld Provisioning & /GUNKYstuff Auto-Organizer",
    L"Plain English: Plug a GunkDiag\u2122 Handheld into your PC via USB-C to load your offline security vault straight into internal flash, or stage files directly into the organized /GUNKYstuff SD layout.",
    L"Technical: Streams COBS-framed SCV1 raw-pipe payloads over CH343 (VID_1A86&PID_55D3) into internal sec_nvs and wipes RAM via SecureZeroMemory. Removable SD staging creates /GUNKYstuff with ALL-CAPS subfolders (TECH2, SECURITY, FLASHER, TCM_TUNES, ECU_TUNES, WIS, DOOM, DUKE3D, ROMS, SAVES, TOMB, MICROTHEFT)."
  }
};

static const ManualSectionItem kCh7Items[] = {
  {
    L"Live Authenticated Key-in-Ignition Gate (SCL-Jam Safe)",
    L"Plain English: Protects immobilizer and body modules by verifying a genuine married car key is seated in the ignition switch \u2014 even if your steering column lock (SCL) is jammed!",
    L"Technical: Checks wired USB-C, RPM == 0, Speed == 0, VBAT >= 11.40 V, ISM 0x060/0x090 key seating with zero 0x40 reject bit, active CIM ISO-TP (0x245 / 0x241) transponder slot match (Key #1..#5), and offline $27 (0x0365) SecurityAccess."
  },
  {
    L"512B 93LC66A Backup/Restore, Permanent Key #1 Lock & Mystery Key CSV Inspector",
    L"Plain English: Backs up your CIM's 512-byte immobilizer EEPROM safely on the dongle itself, permanently protects Master Key #1 from accidental deletion, and identifies any unknown Saab key fob without writing a single byte.",
    L"Technical: Uses stage-then-execute C6 BLKX (GD_BLKX_JOB_CIM_93LC66_RD / _WR) with 80-frame 0x646 burst CRC verification and locks CIM_<VIN>_GOLDEN_93LC66A.bin. Mystery Key Inspector probes Page 0 IDE (0x0909), Car ISK, and virgin 'MIKRON' (4D494B52 4F4E) to log ACTIVE, ORPHANED SAME-CAR, VIRGIN, FOREIGN LOCKED, or NO COIL to CSV."
  },
  {
    L"Gunk CIM Firmware (12842079AA: SCL Repair + Native Comfort Blink + 5-ISK) & Anti-Pinch Toggle",
    L"Plain English: Fix 'Steering Lock Malfunction', get dongle-free lane-change blinkers, share spare keys across your own Saabs with full Hitag2 encryption intact, or toggle door window anti-pinch without reflashing door modules.",
    L"Technical: Combines PyGhidra-verified M16C/6N4 caves with 3-bank CIM_3BANK_MCRF4XX CRCs and .wal unplug recovery. Slot #1 always uses native 93LC66A ISK while Slots #2..#5 load full 48-bit Hitag2 donor ISKs from 512B backups. Wizard 4 backs up and toggles $1A/$3B anti-pinch DIDs on DDM/PDM/RLDM/RRDM over 33.3k I-Bus 12V HVWU."
  }
};

static const ManualSectionItem kCh8Items[] = {
  {
    L"< 1-Second Live Gunk Firmware Option Tuner ($1A F7 / $3B F7)",
    L"Plain English: Once a module runs Gunk Firmware, you can tweak flash counts, strobe speed, cornering speed, or warmup window crack in under 1 second without ever reflashing again!",
    L"Technical: Reads the 16-byte CRC8-verified GunkModOptionBlock via GMLAN $1A F7 and commits live updates via $27-gated $3B F7 into spare NVM (93LC66A 0x01FF on CIM, MC9S12 hardware EEPROM 0x0FE0 on ACC, and SRAM/NVM mirrors on NEC 78K0 REC/UEC). GunkDong auto-detects $1A F7 and mutes duplicate dongle overrides automatically."
  },
  {
    L"05_REC (12772126AE), 04_UEC (12783250BE) & 16_ACC (12758248CA) Dongle-Free Upgrades",
    L"Plain English: Run 3x center-brake-light strobe (outer brake lamps steady, zero bulb-out warnings), low-speed cornering fog lights (< 28 mph), and automatic startup seat heat + parked warmup window venting with nothing plugged into OBD!",
    L"Technical: Updates NEC 78K0 0x2900 internal 8-bit ROM checksums + GM v0x21 GBF differential checksums, masks 0xFE54 CHMSL open-load ticks during strobe OFF-gaps (zero P0571/P0504), hooks UEC 0xAF33 output pipeline, and hooks ACC MC9S12DG128 PPAGE 0x01/0x04/0x05 with Speed == 0 lock, touch-cancel, Golden Stock backup, and post-flash $AE F0 reset."
  }
};

static const ManualSectionItem kCh9Items[] = {
  {
    L"18-ECU Dual-Bus + K-Line Scanner & GMW3110 Symptom DTC Decoder",
    L"Plain English: Sweeps every powertrain, chassis, and cabin computer across High-Speed P-Bus, Single-Wire I-Bus, and legacy K-Line \u2014 translating Saab symptom bytes into plain English.",
    L"Technical: Wakes I-Bus via 12V HVWU, reads $1A CB/C1/C2/DB/90/F7 across all 18 Saab 9440 modules, captures 0x5xx UUDT $A9 81 10 streams + OBD Mode $03, enforces an RPM == 0 engine-off interlock on Clear All ($04), and exports full CSV reports."
  },
  {
    L"All-Module Calibration .zip Flasher with Hardware Match ($1A CB) & Mandatory 12V Tender Gate",
    L"Plain English: Drag-and-drop any indexed SPS .zip package onto Studio \u2014 it checks your battery charger, verifies the package matches your ECU's hardware number, and protects against mid-flash USB unplugs.",
    L"Technical: Enforces confirmFlashDurationAndBatteryTenderGate (>= 12.0 V recommended, 11.40 V hard floor), Valid-Key Gate, and $1A CB / $1A C1 hardware family verification before $34 erase, backed by sps_zip_flash.wal and GD_CMD_JOB_ARM autonomous 2,000 ms $3E session hold."
  }
};

static const ManualSectionItem kCh10Items[] = {
  {
    L"1998\u20132011 Local Calibration Database Importer & 'Latest Factory Stock First' Gate",
    L"Plain English: One click in Local Vault extracts all 1998\u20132011 Saab 9-3 and 9-5 factory updates from your own installed GlobalTIS PC folder \u2014 and warns you automatically if an ECU is on outdated factory software before applying a Gunk mod.",
    L"Technical: Passively queries GlobalTIS Transbase SPS (t2w_spssbdb) & SAS (sas_saabdb) strictly read-only into %LOCALAPPDATA%\\GunkDongleStudio\\Packages\\saab_1998_2011_catalog.json + deduplicated .zip archives across 9400, 9440, 9600, and early 9650. Compares live $1A C1 SW PN against $1A CB HW PN supersessions, offering [Update to Latest Stock SPS Only] or [1-Pass Upgrade to Latest Local SPS + Apply Gunk Mod in RAM]."
  },
  {
    L"Auto-VIN READ CAR (<250ms), On-CIM Upgrade Registry & Coding Undo Vault",
    L"Plain English: Connect GunkDong over USB-C or Bluetooth LE with the key ON and the Suite automatically reads your VIN, model year, and module upgrade status in a quarter-second — unlocking vehicle tools only when your live car is ready.",
    L"Technical: Executes Two-Stage Fast Car Scan (Stage 1 <25ms P-Bus VIN + CIM On-Board Registry; Stage 2 ~200ms pipelined SW-CAN module verification), evaluates onboard .gpack calibrations, and backs up original factory coding bytes before any write."
  }
};

static const ManualSectionItem kCh11Items[] = {
  {
    L"Unplugged-SCL Zero-Disassembly CIM Procedure (Cold-Boot 1st-Insert Key Release)",
    L"Plain English: Permanently retire a failing Steering Column Lock (SCL) without taking the steering column apart! Simply turn the wheel so it is unlocked, unplug the 6-pin SCL connector, and flash the Unplugged-SCL Ready CIM patch \u2014 your key turns and releases smoothly on the very first insertion even after a battery disconnect.",
    L"Technical: Pre-seeds SRAM 0x13EA..0x13EC, [0x0D12]=1, and [0x0EFF..0x0F06] at cold-boot hook 0x0E0088 -> 0x0F0BC0, asserts UART2 Pin-2 ISM 'Force ignition key release' solenoid bit ([0x0E35] |= 0x80 @ 0x0E3676 -> 0x0F0C20) ONLY after valid 48-bit PCF7946 Hitag2 auth with Speed == 0 & Auto P/N Park-interlock intact, and masks C0547/C0490/B1445/U1500/B1020/B3948 while preserving real key/ISM faults B3055/B3056/B1440/U1501."
  },
  {
    L"Extra Factory Options (1-Click Undo) & OG 9-5 Pin-8 KW82 / KWP2000 Suite",
    L"Plain English: Unlock hidden factory comfort options \u2014 EU key-fob window close, per-door anti-pinch, Euro fog DRLs, follow-me-home timers, and OG 9-5 TWICE/DICE alarm chirp & speed-lock \u2014 with original coding backed up for 1-click Undo.",
    L"Technical: Backs up original factory coding bytes into the local Backup Vault before any settings write across 9440 33.3k I-Bus (12V HVWU BCM/UEC/REC/DDM/PDM/RLDM/RRDM) and OG 9-5 / OG 9-3 OBD Pin-8 5-baud KW82 (9600/8192 baud) & KWP2000 (10400 baud) TWICE (0x43), DICE (0x41), ACC (0x29), and SID (0x42)."
  },
  {
    L"No-ICM Clean Delete, 5 Hz Telemetry Bridge & Multi-Era Custom SID / Trionic 7 OpenSID",
    L"Plain English: Remove a dead 2003\u20132006 ICM screen cleanly without fault codes, stream live Boost/Coolant/ATF/Volts/Sport onto your SID display, or enable and customize Trionic 7 OpenSID rows on 1998\u20132010 9-5 and 9-3 models in 1 click!",
    L"Technical: CIM cave 0x0F0D30 spoofs 0x045 marriage ([0x0860]=0x40) and emits awake-only 5 Hz 0x710 I-Bus telemetry (preserving 8s sleep). Custom SID configures 07\u201311 08_MIU I-Bus text, 03\u201306 SID-HPD 115.2k UART / 0x710 layouts, and 512 KB Trionic 7 OpenSID symbol rows (Mreq, Mair, Pinl, Amul, Knk1, Teng) with 3-layer FW + FB + F2 reverse-TLV checksum recalculation."
  }
};

static const ManualSectionItem kCh12Items[] = {
  {
    L"Live Airbag / SRS (SDM 0x250 on 33.3k I-Bus) Squib Loop Resistances (\u03A9)",
    L"Plain English: Pinpoint an airbag light in seconds without guessing! Read the exact Ohm (\u03A9) resistance of all 10 airbag squib loops \u2014 clockspring stage 1/2, under-seat thorax plugs, roof curtains, and seatbelt pretensioners \u2014 color-coded Emerald (1.8\u20133.6 \u03A9 healthy), Red (> 4.5 \u03A9 unplugged connector or broken clockspring), or Amber (< 1.3 \u03A9 shorted).",
    L"Technical: Wakes 33.3 kbps I-Bus via 12V HVWU (OBD Pin 1), connects to SDM 0x250 -> 0x650 (UUDT 0x550, auto-fallback 0x257 -> 0x657), reads $1A HW/SW/VIN ID, 3-byte GMW3110 symptom DTCs ($A9 81 10), live squib loop resistances (0.1 \u03A9/LSB), and driver/passenger seatbelt buckle + PPS status."
  },
  {
    L"Non-Crash SRS Light Clear & Hard B0051 Crash-Deployment Safety Lockout",
    L"Plain English: Once you plug an under-seat connector back in or replace a worn clockspring, clear the latched airbag light cleanly \u2014 while real crash events remain strictly protected.",
    L"Technical: Requires Engine OFF (RPM == 0) + Ignition ON. If B0051 / B0052 / B0053 (0x8051..0x8053 Deployment Commanded) is latched, clearing is hard-blocked with an explicit module replacement notice (zero crash-EEPROM wiping). For non-crash faults, sends GMLAN $14 ClearDiagnosticInformation and re-verifies zero active $A9 81 DTCs."
  }
};

static const ManualChapterDef kChapters[MAN_CH_COUNT] = {
  { L"1. HARDWARE, OBD-II PINOUT & BOOT BUTTON",                  L"PINS 6/14 \u2022 PIN 1 \u2022 K-LINE 7/8", COL_EMERALD, kCh1Items,  sizeof(kCh1Items)  / sizeof(kCh1Items[0])  },
  { L"2. LED COLORS, MODES & UNIVERSAL TX/RX STROBE",             L"GPIO8 RGB \u2022 28ms TX/RX STROBE",  COL_CYAN,    kCh2Items,  sizeof(kCh2Items)  / sizeof(kCh2Items[0])  },
  { L"3. USB-C PRIORITY, STANDALONE BLE ELM327 & AUTO-YIELDING",  L"USB-C FIRST \u2022 <25ms YIELD",      COL_TEAL,    kCh3Items,  sizeof(kCh3Items)  / sizeof(kCh3Items[0])  },
  { L"4. 1-PASS GUNK MODULES & STEERING-WHEEL MAUTO SHIFTERS",    L"1-PASS GUNK \u2022 0x381 MAUTO",      COL_AMBER,   kCh4Items,  sizeof(kCh4Items)  / sizeof(kCh4Items[0])  },
  { L"5. AW55-50SN OEM+ TCM SUITE & UNPLUG-SAFE FLASHING",        L"64KB CAL \u2022 OEM+ \u2022 SPORT TEST",   COL_EMERALD, kCh5Items,  sizeof(kCh5Items)  / sizeof(kCh5Items[0])  },
  { L"6. OFFLINE LOCAL VAULT & WAVESHARE P4 HANDHELD FLASHER",    L"CH343 P4 \u2022 /GUNKYstuff SYNC",    COL_CYAN,    kCh6Items,  sizeof(kCh6Items)  / sizeof(kCh6Items[0])  },
  { L"7. CIM & KEYS SUITE (93LC66A, KEY #1 LOCK, 5-ISK & SAS)",   L"C6 BLKX \u2022 KEY #1 LOCK \u2022 SAS 0\u00B0", COL_EMERALD, kCh7Items,  sizeof(kCh7Items)  / sizeof(kCh7Items[0])  },
  { L"8. ZERO-DTC GUNK FIRMWARE & SMART LED BULB DIAGNOSTICS",    L"$1A/$3B F7 \u2022 SMART LED 75mA",    COL_CYAN,    kCh8Items,  sizeof(kCh8Items)  / sizeof(kCh8Items[0])  },
  { L"9. ASYNC 18-ECU DUAL-BUS SCANNER & CALIBRATION .ZIP FLASHER",     L"18 ECUs \u2022 ECM RO \u2022 .WAL SAFE",   COL_AMBER,   kCh9Items,  sizeof(kCh9Items)  / sizeof(kCh9Items[0])  },
  { L"10. MULTI-YEAR .GPACK CATALOG & CODING BACKUP VAULT",       L"SD-FREE .GPACK \u2022 <250ms READ",    COL_EMERALD, kCh10Items, sizeof(kCh10Items) / sizeof(kCh10Items[0]) },
  { L"11. UNPLUGGED-SCL ZERO-DTC CIM & ISM SOLENOID SAFETY",      L"LOCK-ONLY COIL \u2022 U2100 INTACT",  COL_CYAN,    kCh11Items, sizeof(kCh11Items) / sizeof(kCh11Items[0]) },
  { L"12. AIRBAG / SRS (SDM 0x250) SQUIB OHMS & SRS CLEAR",       L"1.8-3.6 \u03A9 \u2022 B0051 LOCKOUT",      COL_EMERALD, kCh12Items, sizeof(kCh12Items) / sizeof(kCh12Items[0]) },
};

void addRoundRect(Gdiplus::GraphicsPath &path, const Gdiplus::RectF &rc, float rad) {
  const float d = std::min({rad * 2.0f, rc.Width, rc.Height});
  if (d <= 0.5f) {
    path.AddRectangle(rc);
    return;
  }
  path.AddArc(rc.X, rc.Y, d, d, 180.0f, 90.0f);
  path.AddArc(rc.GetRight() - d, rc.Y, d, d, 270.0f, 90.0f);
  path.AddArc(rc.GetRight() - d, rc.GetBottom() - d, d, d, 0.0f, 90.0f);
  path.AddArc(rc.X, rc.GetBottom() - d, d, d, 90.0f, 90.0f);
  path.CloseFigure();
}

void fillCardRect(Gdiplus::Graphics &g, const Gdiplus::RectF &rc, float rad,
                  Gdiplus::ARGB fillCol, Gdiplus::ARGB borderCol = 0, float borderW = 1.0f) {
  Gdiplus::GraphicsPath path;
  addRoundRect(path, rc, rad);
  Gdiplus::SolidBrush br((Gdiplus::Color(fillCol)));
  g.FillPath(&br, &path);
  if ((borderCol >> 24) != 0) {
    Gdiplus::Pen pen((Gdiplus::Color(borderCol)), borderW);
    g.DrawPath(&pen, &path);
  }
}

void drawTxt(Gdiplus::Graphics &g, const std::wstring &txt, Gdiplus::Font *font,
             const Gdiplus::RectF &rc, Gdiplus::ARGB col,
             Gdiplus::StringAlignment hAlign = Gdiplus::StringAlignmentNear,
             Gdiplus::StringAlignment vAlign = Gdiplus::StringAlignmentCenter,
             bool noWrap = true) {
  if (!font || txt.empty()) return;
  Gdiplus::SolidBrush br((Gdiplus::Color(col)));
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(hAlign);
  fmt.SetLineAlignment(vAlign);
  INT flags = Gdiplus::StringFormatFlagsNoClip;
  if (noWrap) flags |= Gdiplus::StringFormatFlagsNoWrap;
  fmt.SetFormatFlags(flags);
  if (noWrap) fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  g.DrawString(txt.c_str(), -1, font, rc, &fmt, &br);
}

float measureWrappedH(Gdiplus::Graphics &g, const std::wstring &txt, Gdiplus::Font *font, float width) {
  if (!font || txt.empty() || width <= 10.0f) return 20.0f;
  Gdiplus::RectF layout(0.0f, 0.0f, width, 4000.0f);
  Gdiplus::RectF bound;
  Gdiplus::StringFormat fmt;
  g.MeasureString(txt.c_str(), -1, font, layout, &fmt, &bound);
  return std::max(18.0f, bound.Height + 3.0f);
}

void drawBtn(Gdiplus::Graphics &g, Gdiplus::Font *font, const Gdiplus::RectF &rc,
             const std::wstring &label, Gdiplus::ARGB bgCol, Gdiplus::ARGB borderCol,
             Gdiplus::ARGB txtCol, float scale, bool enabled,
             ManualRegisterHitFn &regHit, std::function<void()> onClick) {
  const bool hov = enabled && theme_v246::isCanvasRectHovered(rc, false);
  const Gdiplus::ARGB fill = enabled
      ? (hov ? theme_v246::computeHoveredFill(bgCol, theme_v246::isStudioThemeLight()) : bgCol)
      : COL_BG_DISABLED;
  fillCardRect(g, rc, 7.0f * scale, fill,
               enabled ? borderCol : COL_BORDER_DISABLED, 1.25f * scale);
  drawTxt(g, label, font, rc, enabled ? txtCol : COL_TEXT_DISABLED,
          Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
  if (enabled && onClick && regHit) {
    regHit(rc, std::move(onClick));
  }
}

bool containsIgnoreCaseW(const std::wstring &hay, const std::wstring &needleLower) {
  if (needleLower.empty()) return true;
  std::wstring low = hay;
  for (wchar_t &c : low) c = (wchar_t)std::towlower(c);
  return low.find(needleLower) != std::wstring::npos;
}

std::string htmlEscapeUtf8(const std::wstring &ws) {
  std::string u8 = wideToUtf8(ws);
  std::string out;
  out.reserve(u8.size() + 16U);
  for (char c : u8) {
    switch (c) {
      case '&':  out += "&amp;";  break;
      case '<':  out += "&lt;";   break;
      case '>':  out += "&gt;";   break;
      case '"':  out += "&quot;"; break;
      default:   out.push_back(c); break;
    }
  }
  return out;
}

} // namespace

ManualGuideController::ManualGuideController() {
  setAllChaptersCollapsed(true);
}

void ManualGuideController::init(HWND hwnd, ManualSetStatusFn statusCb) {
  m_hwnd      = hwnd;
  m_setStatus = std::move(statusCb);
  setAllChaptersCollapsed(true); // All chapters start MINIMIZED at app launch
}

void ManualGuideController::setAllChaptersCollapsed(bool collapsed) {
  for (int i = 0; i < MAN_CH_COUNT; ++i) {
    m_collapsed[i] = collapsed;
  }
}

void ManualGuideController::openToChapter(int chapterIdx) {
  if (chapterIdx < 0 || chapterIdx >= MAN_CH_COUNT) chapterIdx = 0;
  m_searchQuery.clear();
  m_searchFocused = false;
  for (int i = 0; i < MAN_CH_COUNT; ++i) {
    m_collapsed[i] = (i != chapterIdx);
  }
}

bool ManualGuideController::onKeyDown(WPARAM wp) {
  if (!m_searchFocused) return false;
  if (wp == VK_ESCAPE || wp == VK_RETURN) {
    m_searchFocused = false;
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
    return true;
  }
  if (wp == VK_BACK) {
    if (!m_searchQuery.empty()) {
      m_searchQuery.pop_back();
      if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
    }
    return true;
  }
  return false;
}

bool ManualGuideController::onChar(WPARAM wp) {
  if (!m_searchFocused) return false;
  if (wp >= 32 && wp != 127 && m_searchQuery.size() < 48U) {
    m_searchQuery.push_back((wchar_t)wp);
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
    return true;
  }
  return false;
}

bool ManualGuideController::exportAndOpenPrintableHtml(bool openInBrowser, std::wstring *outHtmlPath) {
  std::wstring appDataBuf(MAX_PATH + 8U, L'\0');
  if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, &appDataBuf[0])) || appDataBuf[0] == L'\0') {
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", &appDataBuf[0], MAX_PATH);
    if (n == 0) return false;
  }
  appDataBuf.resize(wcslen(appDataBuf.c_str()));
  std::wstring dir = appDataBuf + L"\\GunkDongleStudio";
  CreateDirectoryW(dir.c_str(), nullptr);
  std::wstring htmlPath = dir + L"\\GunkDongle_User_Manual_v3.0.0.html";

  std::string html;
  html.reserve(40960U);
  html += "<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"UTF-8\">\n"
          "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\n"
          "<title>Gunk Dongle 9-3NG &amp; BLS Suite v3.0.0 \u2014 Complete Offline User Manual</title>\n"
          "<style>\n"
          "  :root { --bg:#101418; --card:#182026; --bdr:#283640; --txt:#ECF2F6; --sub:#A6B7C4; --em:#14B866; --cy:#00C8FF; --am:#F59E0B; }\n"
          "  * { box-sizing:border-box; }\n"
          "  body { font-family:'Segoe UI',system-ui,-apple-system,sans-serif; background:var(--bg); color:var(--txt); margin:0; padding:32px 20px; line-height:1.58; }\n"
          "  .wrap { max-width:960px; margin:0 auto; }\n"
          "  header { background:var(--card); border:1px solid var(--bdr); border-left:5px solid var(--em); border-radius:10px; padding:22px 26px; margin-bottom:22px; }\n"
          "  h1 { margin:0 0 6px 0; font-size:24px; letter-spacing:0.3px; }\n"
          "  .subtitle { color:var(--sub); font-size:14px; margin:0; }\n"
          "  .print-btn { float:right; background:var(--em); color:#fff; border:none; border-radius:6px; padding:9px 16px; font-weight:700; cursor:pointer; }\n"
          "  nav.toc { background:var(--card); border:1px solid var(--bdr); border-radius:10px; padding:16px 24px; margin-bottom:24px; }\n"
          "  nav.toc h2 { margin:0 0 8px 0; font-size:15px; color:var(--cy); text-transform:uppercase; }\n"
          "  nav.toc ol { margin:0; padding-left:20px; }\n"
          "  nav.toc a { color:var(--txt); text-decoration:none; font-weight:600; }\n"
          "  nav.toc a:hover { color:var(--em); }\n"
          "  section.ch { background:var(--card); border:1px solid var(--bdr); border-radius:10px; padding:22px 26px; margin-bottom:20px; page-break-inside:avoid; }\n"
          "  section.ch h2 { margin:0 0 14px 0; font-size:18px; color:var(--em); border-bottom:1px solid var(--bdr); padding-bottom:8px; }\n"
          "  .topic { margin-bottom:16px; padding:12px 15px; background:#13191F; border:1px solid #222E37; border-radius:8px; }\n"
          "  .topic:last-child { margin-bottom:0; }\n"
          "  .topic h3 { margin:0 0 6px 0; font-size:15px; color:var(--cy); }\n"
          "  .plain { margin:0 0 6px 0; font-size:14px; color:var(--txt); }\n"
          "  .tech { margin:0; font-size:13px; color:var(--sub); font-family:'Cascadia Mono','Consolas',monospace; }\n"
          "  footer { text-align:center; color:var(--sub); font-size:12px; margin-top:28px; }\n"
          "  @media print {\n"
          "    body { background:#fff; color:#111; padding:0; }\n"
          "    header, nav.toc, section.ch, .topic { background:#fff !important; border-color:#ccc !important; color:#111 !important; }\n"
          "    section.ch h2, .topic h3, nav.toc a { color:#0B5E34 !important; }\n"
          "    .plain { color:#111 !important; } .tech, .subtitle, footer { color:#333 !important; }\n"
          "    .print-btn { display:none; }\n"
          "  }\n"
          "</style>\n</head>\n<body>\n<div class=\"wrap\">\n"
          "<header>\n"
          "  <button class=\"print-btn\" onclick=\"window.print()\">Print / Save PDF</button>\n"
          "  <h1>Gunk Dongle&trade; Suite (9440 &amp; 9460 Edition) v3.0.0 User Manual</h1>\n"
          "  <p class=\"subtitle\">Offline Calibration (.gpack), Unplugged-SCL CIM, Auto-VIN Read Car, Module Settings, Cluster Info HUD &amp; AW55 TCM Reference for 2003&ndash;2014 Saab 9-3 / Cadillac BLS Vehicles</p>\n"
          "</header>\n"
          "<nav class=\"toc\"><h2>Chapters</h2><ol>\n";

  for (int c = 0; c < MAN_CH_COUNT; ++c) {
    char anchor[32];
    snprintf(anchor, sizeof(anchor), "ch%d", c + 1);
    html += "  <li><a href=\"#";
    html += anchor;
    html += "\">";
    html += htmlEscapeUtf8(kChapters[c].title);
    html += "</a></li>\n";
  }
  html += "</ol></nav>\n";

  for (int c = 0; c < MAN_CH_COUNT; ++c) {
    char anchor[32];
    snprintf(anchor, sizeof(anchor), "ch%d", c + 1);
    html += "<section class=\"ch\" id=\"";
    html += anchor;
    html += "\">\n  <h2>";
    html += htmlEscapeUtf8(kChapters[c].title);
    html += "</h2>\n";
    for (size_t i = 0; i < kChapters[c].itemCount; ++i) {
      const auto &it = kChapters[c].items[i];
      html += "  <div class=\"topic\">\n    <h3>";
      html += htmlEscapeUtf8(it.heading);
      html += "</h3>\n    <p class=\"plain\">";
      html += htmlEscapeUtf8(it.plainEnglish);
      html += "</p>\n    <p class=\"tech\">";
      html += htmlEscapeUtf8(it.techDetail);
      html += "</p>\n  </div>\n";
    }
    html += "</section>\n";
  }

  html += "<footer>Copyright &copy; 2026 John Benjamin Sanderson / Sanderson Tech LLC &bull; 100% Offline Reference Manual &bull; Zero OEM Data Embedded &bull; Independent aftermarket tool not affiliated with, endorsed by, or sponsored by any vehicle manufacturer (brand/platform designations used strictly for nominative compatibility).</footer>\n"
          "</div>\n</body>\n</html>\n";

  HANDLE hf = CreateFileW(htmlPath.c_str(), GENERIC_WRITE, 0, nullptr,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  DWORD wr = 0;
  const bool ok = WriteFile(hf, html.data(), (DWORD)html.size(), &wr, nullptr) && (wr == (DWORD)html.size());
  CloseHandle(hf);
  if (!ok) return false;

  if (outHtmlPath) *outHtmlPath = htmlPath;
  if (openInBrowser) {
    ShellExecuteW(m_hwnd, L"open", htmlPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  }
  if (m_setStatus) {
    m_setStatus(L"Wrote offline printable manual -> " + htmlPath, COL_EMERALD);
  }
  return true;
}

float ManualGuideController::renderTab(Gdiplus::Graphics &g,
                                       float contentX,
                                       float startY,
                                       float contentW,
                                       float scale,
                                       const ManualUiFonts &inFonts,
                                       ManualRegisterHitFn regHit) {
  // Null-guard lazy GDI+ fonts across rapid tab switch / DPI resize so renderTab NEVER crashes!
  Gdiplus::Font *fHdrSafe  = inFonts.fHdr      ? inFonts.fHdr      : (inFonts.fBodyBold ? inFonts.fBodyBold : inFonts.fBody);
  Gdiplus::Font *fBodySafe = inFonts.fBody     ? inFonts.fBody     : fHdrSafe;
  Gdiplus::Font *fBoldSafe = inFonts.fBodyBold ? inFonts.fBodyBold : fBodySafe;
  Gdiplus::Font *fSubSafe  = inFonts.fSub      ? inFonts.fSub      : fBodySafe;
  Gdiplus::Font *fSubBSafe = inFonts.fSubBold  ? inFonts.fSubBold  : fBoldSafe;
  if (!fHdrSafe || contentW <= 16.0f || scale <= 0.05f) {
    return 24.0f;
  }
  const ManualUiFonts fonts{fHdrSafe, fBodySafe, fBoldSafe, fSubSafe, fSubBSafe};

  auto S = [&](float v) { return v * scale; };
  float y = startY;
  const float pad = S(20.0f);
  const float cx  = contentX + pad;
  const float cw  = contentW - pad * 2.0f;

  std::wstring qLow = m_searchQuery;
  for (wchar_t &c : qLow) c = (wchar_t)std::towlower(c);
  const bool hasFilter = !qLow.empty();

  // ==========================================================================
  // TOP SUB-BAR: SUBTITLE + [EXPAND ALL] / [COLLAPSE ALL]
  // ==========================================================================
  {
    const float barH = S(36.0f);
    const float expW = S(112.0f);
    const float colW = S(126.0f);
    const float gap  = S(8.0f);
    const float rTot = expW + colW + gap;

    drawTxt(g, L"Built-In Offline Gunk Dongle\u2122 User Manual \u2014 Plain-English Explanations + Full Wire & Hardware Specifications.",
            fonts.fSubBold, Gdiplus::RectF(contentX + S(4), y, contentW - rTot - S(12), barH), COL_CYAN);

    float rx = contentX + contentW - rTot;
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(rx, y + S(2), expW, S(32)),
            L"EXPAND ALL", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_PRIMARY,
            scale, true, regHit, [this]() { setAllChaptersCollapsed(false); });
    rx += expW + gap;

    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(rx, y + S(2), colW, S(32)),
            L"COLLAPSE ALL", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_SECONDARY,
            scale, true, regHit, [this]() { setAllChaptersCollapsed(true); });

    y += barH + S(10.0f);
  }

  // ==========================================================================
  // TOP HERO BAR (ALWAYS VISIBLE): SEARCH FILTER + CHAPTER PILLS + HTML EXPORT
  // ==========================================================================
  auto layoutHero = [&](bool drawPass) -> float {
    float cy = y + S(16.0f);
    if (drawPass) {
      fillCardRect(g, Gdiplus::RectF(cx, cy + S(3), S(4.5f), S(24.0f)), S(2), COL_CYAN);
      drawTxt(g, L"GUNK DONGLE SUITE v3.0 REFERENCE MANUAL (9440 / 9460 / 9600 / 9400)",
              fonts.fHdr, Gdiplus::RectF(cx + S(14), cy, cw - S(290), S(28)), COL_TEXT_PRIMARY);
      drawTxt(g, L"Click any chapter below to expand, type to filter topics instantly, or open the printable single-file HTML manual.",
              fonts.fSub, Gdiplus::RectF(cx + S(14), cy + S(28), cw - S(290), S(20)), COL_TEXT_SECONDARY);

      const float htmlBtnW = S(268.0f);
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + cw - htmlBtnW, cy + S(4), htmlBtnW, S(42)),
              L"OPEN PRINTABLE HTML MANUAL", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
              scale, true, regHit, [this]() { exportAndOpenPrintableHtml(true, nullptr); });
    }
    cy += S(56.0f);

    // Search Input Box + [CLEAR] + Quick Chapter Jump Pills
    if (drawPass) {
      const float clrW = S(86.0f);
      const float srchW = cw - clrW - S(8.0f);
      Gdiplus::RectF rcSearch(cx, cy, srchW, S(36));
      fillCardRect(g, rcSearch, S(7), COL_BG_CTRL, m_searchFocused ? COL_CYAN : COL_BORDER_CARD, S(1.25f));
      std::wstring disp = m_searchQuery.empty()
                              ? (m_searchFocused ? L"Type keyword (e.g. HVWU, Always-On Sport, $3E, VBAT, CH343)... |"
                                                 : L"Search manual topics (click here and type keyword)...")
                              : (L"Filter: " + m_searchQuery + (m_searchFocused ? L"|" : L""));
      drawTxt(g, disp, m_searchQuery.empty() ? fonts.fSub : fonts.fSubBold,
              Gdiplus::RectF(cx + S(12), cy, srchW - S(24), S(36)),
              m_searchQuery.empty() ? COL_TEXT_MUTED : COL_TEXT_PRIMARY);
      if (regHit) {
        regHit(rcSearch, [this]() { m_searchFocused = true; });
      }

      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + srchW + S(8.0f), cy, clrW, S(36)),
              L"CLEAR", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_SECONDARY,
              scale, !m_searchQuery.empty() || m_searchFocused, regHit, [this]() {
                m_searchQuery.clear();
                m_searchFocused = false;
              });
    }
    cy += S(44.0f);

    // 12 Quick Chapter Jump Buttons (2 rows x 6 columns — every single entry non-null & bounds-checked!)
    static const wchar_t * const kJumpLbls[] = {
      L"CH 1: PINOUT & BOOT",
      L"CH 2: LED MODES",
      L"CH 3: USB / BLE / YIELD",
      L"CH 4: MAUTO & GUNK",
      L"CH 5: 64KB TCM SUITE",
      L"CH 6: P4 & VAULT",
      L"CH 7: CIM & KEYS",
      L"CH 8: SMART LED FW",
      L"CH 9: 18-ECU & FLASH",
      L"CH 10: 1,712 CATALOG",
      L"CH 11: UNPLUGGED-SCL",
      L"CH 12: SDM 0x250 SRS"
    };
    static_assert(sizeof(kJumpLbls) / sizeof(kJumpLbls[0]) == MAN_CH_COUNT,
                  "kJumpLbls must match MAN_CH_COUNT");
    if (drawPass) {
      const float gap = S(6.0f);
      const float bw  = (cw - gap * 5.0f) / 6.0f;
      for (int c = 0; c < MAN_CH_COUNT; ++c) {
        const int row = c / 6;
        const int col = c % 6;
        const bool active = !m_collapsed[c];
        const wchar_t *lbl = kJumpLbls[c] ? kJumpLbls[c] : L"CHAPTER";
        drawBtn(g, fonts.fSubBold,
                Gdiplus::RectF(cx + (float)col * (bw + gap), cy + (float)row * S(36.0f), bw, S(31)),
                lbl,
                active ? COL_EMERALD_BG : COL_BG_CTRL_HOVER,
                active ? COL_EMERALD    : COL_BORDER_CARD,
                COL_TEXT_PRIMARY, scale, true, regHit, [this, c]() { openToChapter(c); });
      }
    }
    cy += S(70.0f);

    return cy - y + S(14.0f);
  };

  const float heroH = layoutHero(false);
  fillCardRect(g, Gdiplus::RectF(contentX, y, contentW, heroH), S(11), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
  (void)layoutHero(true);
  y += heroH + S(14.0f);

  // ==========================================================================
  // 6 CLICK-TO-EXPAND CHAPTER ACCORDIONS (ALL MINIMIZED BY DEFAULT AT LAUNCH)
  // ==========================================================================
  for (int c = 0; c < MAN_CH_COUNT; ++c) {
    const auto &ch = kChapters[c];

    std::vector<size_t> matchItems;
    const bool titleMatches = hasFilter && containsIgnoreCaseW(ch.title, qLow);
    for (size_t i = 0; i < ch.itemCount; ++i) {
      if (!hasFilter || titleMatches ||
          containsIgnoreCaseW(ch.items[i].heading, qLow) ||
          containsIgnoreCaseW(ch.items[i].plainEnglish, qLow) ||
          containsIgnoreCaseW(ch.items[i].techDetail, qLow)) {
        matchItems.push_back(i);
      }
    }
    if (hasFilter && matchItems.empty()) continue;

    const bool effCollapsed = hasFilter ? false : m_collapsed[c];

    auto layoutChapter = [&](bool drawPass) -> float {
      const float hdrH = S(48.0f);
      float cy = y;
      if (drawPass) {
        Gdiplus::RectF rcClick(contentX, y, contentW, hdrH);
        if (regHit) {
          regHit(rcClick, [this, c]() {
            m_searchFocused = false;
            m_collapsed[c]  = !m_collapsed[c];
          });
        }
        fillCardRect(g, Gdiplus::RectF(cx, y + S(12), S(4.5f), S(24.0f)), S(2), ch.accent);
        Gdiplus::RectF rcGlyph(cx + S(13), y + S(11), S(26), S(26));
        fillCardRect(g, rcGlyph, S(5), COL_BG_CTRL, COL_BORDER_CARD, S(1.0f));
        drawTxt(g, effCollapsed ? L"+" : L"\u2212", fonts.fBodyBold, rcGlyph, ch.accent, Gdiplus::StringAlignmentCenter);

        std::wstring pillTxt = ch.pillTag ? ch.pillTag : L"";
        Gdiplus::RectF pillBound(0, 0, S(180.0f), S(24.0f));
        Gdiplus::StringFormat mFmt;
        mFmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        if (fonts.fSubBold && !pillTxt.empty()) {
          g.MeasureString(pillTxt.c_str(), -1, fonts.fSubBold, Gdiplus::PointF(0.0f, 0.0f), &mFmt, &pillBound);
        }
        const float pillW = std::clamp(std::ceil(pillBound.Width) + S(28.0f), S(165.0f), S(340.0f));
        drawTxt(g, ch.title, fonts.fHdr,
                Gdiplus::RectF(cx + S(48), y + S(9), cw - S(58) - pillW, S(30)), COL_TEXT_PRIMARY);

        Gdiplus::RectF rcPill(cx + cw - pillW, y + S(10), pillW, S(28));
        fillCardRect(g, rcPill, S(14), effCollapsed ? COL_BG_CTRL : COL_EMERALD_BG,
                     effCollapsed ? COL_BORDER_CARD : ch.accent, S(1.1f));
        drawTxt(g, pillTxt, fonts.fSubBold, rcPill, COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
      }
      cy += hdrH;
      if (effCollapsed) return cy - y;

      cy += S(6.0f);
      const float innerW = cw - S(28.0f);
      for (size_t k = 0; k < matchItems.size(); ++k) {
        const auto &it = ch.items[matchItems[k]];
        const float hPlain = measureWrappedH(g, it.plainEnglish, fonts.fSubBold, innerW);
        const float hTech  = measureWrappedH(g, it.techDetail,   fonts.fSub,     innerW);
        const float boxH   = S(30.0f) + hPlain + hTech + S(14.0f);

        if (drawPass) {
          Gdiplus::RectF rcBox(cx, cy, cw, boxH);
          fillCardRect(g, rcBox, S(8), (k % 2 == 0) ? COL_BG_CTRL : COL_BG_ROW_ALT, COL_BORDER_SUBTLE, S(1.0f));
          drawTxt(g, it.heading, fonts.fBodyBold,
                  Gdiplus::RectF(cx + S(14), cy + S(6), innerW, S(22)), ch.accent);
          drawTxt(g, it.plainEnglish, fonts.fSubBold,
                  Gdiplus::RectF(cx + S(14), cy + S(29), innerW, hPlain),
                  COL_TEXT_PRIMARY, Gdiplus::StringAlignmentNear, Gdiplus::StringAlignmentNear, false);
          drawTxt(g, it.techDetail, fonts.fSub,
                  Gdiplus::RectF(cx + S(14), cy + S(32) + hPlain, innerW, hTech),
                  COL_TEXT_SECONDARY, Gdiplus::StringAlignmentNear, Gdiplus::StringAlignmentNear, false);
        }
        cy += boxH + S(8.0f);
      }

      return cy - y + S(8.0f);
    };

    const float chH = layoutChapter(false);
    fillCardRect(g, Gdiplus::RectF(contentX, y, contentW, chH), S(11), COL_BG_CARD,
                 effCollapsed ? COL_BORDER_CARD : ch.accent, S(1.3f));
    (void)layoutChapter(true);
    y += chH + S(12.0f);
  }

  y += S(12.0f);
  return y - startY;
}

} // namespace manual_ui
} // namespace gd_studio
