/*
 * GunkDongleStudio(TM) v2.4.6 - Clean-Room M16C/6N4 Gunk Patches for CIM 12842079AA
 * Verified via PyGhidra 12.2 M16C/60 Sleigh Disassembly & 3-Bank CIM_3BANK_MCRF4XX Checksums.
 * ZERO OEM ROM images embedded: stores only clean-room hunks, code-cave applets & CRC math.
 * Full 48-bit Hitag2 challenge-response crypto preserved across all key slots.
 *
 * v2.4.6 PyGhidra Hardware-Verified Architecture:
 *   1. Physical 5 KB M16C SRAM Placement (0x1720..0x1777 inside 0x0400..0x17FF above ISP = 0x1678).
 *   2. Unplugged-SCL Delete ON BY DEFAULT (flags bit 5 = 0x20, nv_packed bit 0 = 1):
 *      - Check A: Ignores transient 0x0E53 bit 0 poll timeout & floating ISM Pin 10/11 bits (0x0E44/0x0E45 bit 7 & bit 0).
 *      - Check B: Sleeping 02_TCM (0x320) at LOCK / cold battery-killswitch boot never blocks 1st-insert unlock;
 *                 awake 02_TCM strictly enforces 0x08F3 & 0x80 (P/N Park-Interlock).
 *      - Check C: Pre-seeds +30 cold-boot tokens & persists [0x0D53]=1 across KEY-OUT (zero "Pull out -> Reinsert"),
 *                 asserts [0x0E35] |= 0x80 on 1st valid Hitag2 insert in LOCK (Speed==0), drops solenoid duty
 *                 [0x0E35] &= 0x7F to 0% immediately upon ACC/ON, KEY-OUT, or 0x1053 CAN sleep, and masks all
 *                 33 SCL DTC entries (#44..#48, #77..#104) while keeping B3109 (#67), U2100 (#72..#73),
 *                 B1368/B1383 (#74..#76), B3055/B3056 (#35..#36), B1440 (#12..#16), and U1501 (#42..#43) active.
 *   3. 5-ISK Multi-Car Key Sharing: 4 secondary (32-bit IDE + 48-bit ISK) slots (#2..#5, 40 B @ Flash 0x0F00A0
 *      & SRAM 0x1750..0x1777, live-accessible via 20 B $1A/$3B F8 & F9 within CIM's 32 B ISO-TP channel limit),
 *      leaving stock 512 B 93LC66A, Key #1, and B1000-36 @ 0x0DD69B 100% untouched.
 *   4. Steering-Wheel MAUTO Sentronic Shifter (0x381 b6 bits 6..5, 0x290 M-gate mute, zero B2810, zero P0826)
 *      + AW55 TCM 55560822AA Held-Level Sport (0x380 b1=0x04, b5|=0x01) & Winter (0x380 b1=0x02, b5|=0x01)
 *      + No-ICM Radio Delete (0x0860 = 0x40).
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "cim_12842079_cal_patch.h"
#if defined(__has_include)
  #if __has_include("cim_93lc66_codec.h")
    #include "cim_93lc66_codec.h"
    #define GUNK_HAS_CIM_93LC66_CODEC_H 1
  #elif __has_include("saab_diag/cim_93lc66_codec.h")
    #include "saab_diag/cim_93lc66_codec.h"
    #define GUNK_HAS_CIM_93LC66_CODEC_H 1
  #endif
#endif
#include "cim_nvm_93lc66.h"
#include "gunk_boot_crc_guard.h"
#include "gunk_mod_option_block.h"

namespace gd_studio {
namespace cim_patches {

// Non-overlapping code-cave & table layout inside pure-0xFF Bank 2 flash 0x0F0090..0x0F1760
static constexpr uint32_t kCimCaveOptBlockOff     = 0x20090UL; // 0x0F0090 (16 B  GunkModOptionBlock -> 0x200A0)
static constexpr uint32_t kCimCave5IskSlotsOff    = 0x200A0UL; // 0x0F00A0 (40 B  Cim5IskSlot[4]     -> 0x200C8)
static constexpr uint32_t kCimCaveCustomIskOff    = 0x200A0UL; // Legacy alias for kCimCave5IskSlotsOff
static constexpr uint32_t kCimCaveDtcMaskOff      = 0x200D0UL; // 0x0F00D0 (14 B  DTC allow bitmask  -> 0x200DE)
static constexpr uint32_t kCimCaveTelemFlagOff    = 0x200DEUL; // 0x0F00DE (1 B   opt.param3 mirror  -> 0x200DF)
static constexpr uint32_t kCimCaveRegF8SeedOff    = 0x200E0UL; // 0x0F00E0 (24 B  DID 0xF8 GunkCarRegistry seed -> 0x200F8)
static constexpr uint32_t kCimCave5IskIdeMatchOff = 0x20100UL; // 0x0F0100 (188 B -> 0x201BC)
static constexpr uint32_t kCimCaveOptInitOff      = 0x20200UL; // 0x0F0200 (154 B -> 0x2029A)
static constexpr uint32_t kCimCave5IskOff         = 0x202A0UL; // 0x0F02A0 (107 B -> 0x2030B)
static constexpr uint32_t kCimCaveComfortOff      = 0x20320UL; // 0x0F0320 (227 B -> 0x20403)
static constexpr uint32_t kCimCave1aF7Off         = 0x20410UL; // 0x0F0410 (45 B  -> 0x2043D: $1A F7 16B OptBlock @ 0x1720)
static constexpr uint32_t kCimCave1aF8Off         = 0x20440UL; // 0x0F0440 (45 B  -> 0x2046D: $1A F8 24B GunkCarRegistry @ 0x1778)
static constexpr uint32_t kCimCave1aF9Off         = 0x20470UL; // 0x0F0470 (45 B  -> 0x2049D: $1A F9 20B 5-ISK #2..#3 @ 0x1750)
static constexpr uint32_t kCimCave3bF7Off         = 0x204A0UL; // 0x0F04A0 (66 B  -> 0x204E2: $3B F7 16B OptBlock @ 0x1720)
static constexpr uint32_t kCimCave3bF8Off         = 0x204E8UL; // 0x0F04E8 (69 B  -> 0x2052D: $3B F8 24B GunkCarRegistry -> Data Flash)
static constexpr uint32_t kCimCave3bF9Off         = 0x20530UL; // 0x0F0530 (65 B  -> 0x20571: $3B F9 20B 5-ISK #2..#3 @ 0x1750)
static constexpr uint32_t kCimCave1aFaOff         = 0x20580UL; // 0x0F0580 (45 B  -> 0x205AD: $1A FA 20B 5-ISK #4..#5 @ 0x1764)
static constexpr uint32_t kCimCave3bFaOff         = 0x205B0UL; // 0x0F05B0 (65 B  -> 0x205F1: $3B FA 20B 5-ISK #4..#5 @ 0x1764)
static constexpr uint32_t kCimCave1aFbOff         = 0x205F8UL; // 0x0F05F8 (45 B  -> 0x20625: $1A FB  8B Crank/ISM Status @ 0x1790)
static constexpr uint32_t kCimCave3bFbOff         = 0x20628UL; // 0x0F0628 (65 B  -> 0x20669: $3B FB  8B Crank/ISM Cmd @ 0x1798)
static constexpr uint32_t kCimCaveDataFlashOff    = 0x20670UL; // 0x0F0670 (128 B -> 0x206F0: M16C Data Flash 0x00F000..0x00FFFF EW1)
static constexpr uint32_t kCimCaveCrankSeqOff     = 0x20700UL; // 0x0F0700 (160 B -> 0x207A0: Native CIM Crank + Fob 4th-Btn + ISM Hold)
static constexpr uint32_t kCimCaveColdBootOff     = 0x20BC0UL; // 0x0F0BC0 (67 B  -> 0x20C03)
static constexpr uint32_t kCimCaveSolenoidOff     = 0x20C10UL; // 0x0F0C10 (206 B -> 0x20CDE)
static constexpr uint32_t kCimCaveDtcFilterOff    = 0x20CE0UL; // 0x0F0CE0 (77 B  -> 0x20D2D)
static constexpr uint32_t kCimCaveNoIcmTelemOff   = 0x20D30UL; // 0x0F0D30 (132 B -> 0x20DB4)
static constexpr uint32_t kCimCaveMautoShiftOff   = 0x20DC0UL; // 0x0F0DC0 (195 B -> 0x20E83)
static constexpr uint32_t kCimCaveMautoSidOff     = 0x20EA0UL; // 0x0F0EA0 (80 B  -> 0x20EF0)
static constexpr uint32_t kCimCaveTcmDriveOff     = 0x20F00UL; // 0x0F0F00 (260 B -> 0x21004)
static constexpr uint32_t kCimCave1aTblOff        = 0x21020UL; // 0x0F1020 (54 x 18 B = 972 B -> 0x213EC: 49 stock + F7..FB)
static constexpr uint32_t kCimCave3bTblOff        = 0x213F0UL; // 0x0F13F0 (47 x 18 B = 846 B -> 0x2173E: 42 stock + F7..FB)
static constexpr uint32_t kCimCaveTotalSpanOff    = 0x20090UL;
static constexpr uint32_t kCimCaveTotalSpanEnd    = 0x21760UL;

// 5-ISK Hook 1: Secondary 32-bit Transponder IDE Slot Matcher @ 0x0ECA8D (file off 0x1CA8D)
static constexpr uint8_t kStockHunk5IskIde_0ECA8D[5] = {
  0x74U, 0xCFU, 0xDFU, 0x11U, 0xFFU // MOV.B #0xFF, 0x11DF
};

static constexpr uint8_t kPatchHunk5IskIde_0ECA8D[5] = {
  0xFCU, 0x00U, 0x01U, 0x0FU, 0x04U // JMP.A 0x0F0100; NOP
};

// 5-ISK Hook 2: 48-bit Working ISK Loader @ 0x0EC452 (file off 0x1C452)
static constexpr uint8_t kStockHunk5Isk_0EC452[15] = {
  0xF5U, 0x5BU, 0x01U, 0x72U, 0xFFU, 0x50U, 0x13U, 0x1DU, 0x09U, 0x72U, 0xFFU, 0x51U, 0x13U, 0x1EU, 0x09U
};

static constexpr uint8_t kPatchHunk5Isk_0EC452[15] = {
  0xFDU, 0xA0U, 0x02U, 0x0FU, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U
};

static constexpr uint8_t kLegacyPatchHunk5Isk_0EC452[15] = {
  0xFDU, 0x00U, 0x01U, 0x0FU, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U
};

static constexpr uint8_t kStockHunkComfort_0E7F74[5] = {
  0x0BU, 0x23U, 0x08U, 0xE8U, 0xD0U
};

static constexpr uint8_t kPatchHunkComfort_0E7F74[5] = {
  0xFDU, 0x20U, 0x03U, 0x0FU, 0x04U
};

static constexpr uint8_t kPatchHunkNoIcmOnly_0E7F74[5] = {
  0xFDU, 0x30U, 0x0DU, 0x0FU, 0x04U
};

static constexpr uint8_t kStockHunk1aPtr_0D1221[6] = {
  0x14U, 0x0AU, 0x0DU, 0x00U, 0x31U, 0x00U
};

static constexpr uint8_t kPatchHunk1aPtr_0D1221[6] = {
  0x20U, 0x10U, 0x0FU, 0x00U, 0x36U, 0x00U // 0x0F1020, 54 entries (49 stock + F7 + F8 + F9 + FA + FB)
};

static constexpr uint8_t kPrevPatchHunk1aPtr_0D1221[6] = {
  0x20U, 0x10U, 0x0FU, 0x00U, 0x34U, 0x00U
};

static constexpr uint8_t kLegacyPatchHunk1aPtr_0D1221[6] = {
  0x00U, 0x05U, 0x0FU, 0x00U, 0x32U, 0x00U
};

static constexpr uint8_t kStockHunk3bPtr_0D127B[6] = {
  0xCEU, 0x0DU, 0x0DU, 0x00U, 0x2AU, 0x00U
};

static constexpr uint8_t kPatchHunk3bPtr_0D127B[6] = {
  0xF0U, 0x13U, 0x0FU, 0x00U, 0x2FU, 0x00U // 0x0F13F0, 47 entries (42 stock + F7 + F8 + F9 + FA + FB)
};

static constexpr uint8_t kPrevPatchHunk3bPtr_0D127B[6] = {
  0xD0U, 0x13U, 0x0FU, 0x00U, 0x2DU, 0x00U
};

static constexpr uint8_t kLegacyPatchHunk3bPtr_0D127B[6] = {
  0xA0U, 0x08U, 0x0FU, 0x00U, 0x2BU, 0x00U
};

// Unplugged-SCL Cold-Boot (+30 Battery/Killswitch Reconnect) Hook @ 0x0E0088 (file off 0x10088)
static constexpr uint8_t kStockHunkColdBoot_0E0088[5] = {
  0x76U, 0x0FU, 0x96U, 0x0EU, 0x02U
};

static constexpr uint8_t kPatchHunkColdBoot_0E0088[5] = {
  0xFDU, 0xC0U, 0x0BU, 0x0FU, 0x04U // JSR.A 0x0F0BC0; NOP
};

// 1st-Insert Hitag2-Authenticated Force Pin-2 Solenoid Release Hook @ 0x0E3676 (file off 0x13676)
static constexpr uint8_t kStockHunkSolenoid_0E3676[9] = {
  0x80U, 0x00U, 0x6EU, 0x35U, 0x76U, 0x0FU, 0x53U, 0x0EU, 0x01U
};

static constexpr uint8_t kPatchHunkSolenoid_0E3676[9] = {
  0xFCU, 0x10U, 0x0CU, 0x0FU, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U // JMP.A 0x0F0C10; NOP x4
};

static constexpr uint8_t kLegacyPatchHunkSolenoid_0E3676[9] = {
  0xFCU, 0x20U, 0x0CU, 0x0FU, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U
};

// Unplugged-SCL DTC/SID Popup Allow-Filter Hook @ 0x0DCAE6 (file off 0x0CAE6)
static constexpr uint8_t kStockHunkDtcGate_0DCAE6[5] = {
  0x0FU, 0x14U, 0x0CU, 0xE8U, 0xA1U
};

static constexpr uint8_t kPatchHunkDtcGate_0DCAE6[5] = {
  0xFCU, 0xE0U, 0x0CU, 0x0FU, 0x04U // JMP.A 0x0F0CE0; NOP
};

// Pickable Steering-Wheel MAUTO Sentronic Shifter Hook @ 0x0E30E1 (file off 0x130E1)
static constexpr uint8_t kStockHunkMautoLeft_0E30E1[6] = {
  0x74U, 0xC0U, 0xFFU, 0x13U, 0x22U, 0x08U
};

static constexpr uint8_t kPatchHunkMautoLeft_0E30E1[6] = {
  0xFDU, 0xC0U, 0x0DU, 0x0FU, 0x04U, 0x04U // JSR.A 0x0F0DC0; NOP; NOP
};

// Right-Pad SID Button Capture & M-Gate Mute Hook @ 0x0E89E9 (file off 0x189E9)
static constexpr uint8_t kStockHunkMautoSid_0E89E9[4] = {
  0xFDU, 0xB1U, 0x4FU, 0x0DU // JSR.A 0x0D4FB1
};

static constexpr uint8_t kPatchHunkMautoSid_0E89E9[4] = {
  0xFDU, 0xA0U, 0x0EU, 0x0FU // JSR.A 0x0F0EA0
};

// @ 0x0F0100 (off 0x20100, 188 B): Secondary 5-ISK (32-bit IDE + non-blank 48-bit ISK) Slot Matcher (#2..#5 @ SRAM 0x1750..0x1777)
static constexpr uint8_t kCave5IskIdeMatch[188] = {
  0x76U, 0x8FU, 0x30U, 0x17U, 0xA5U, 0x6AU, 0x05U, 0xFDU, 0x00U, 0x02U, 0x0FU, 0xB7U, 0x3EU, 0x17U, 0x0BU, 0x0CU,
  0x09U, 0x1BU, 0x0BU, 0x09U, 0x1BU, 0x0AU, 0x09U, 0x1BU, 0x09U, 0x09U, 0x6EU, 0x05U, 0xFCU, 0xB2U, 0x01U, 0x0FU,
  0x0BU, 0x0CU, 0x09U, 0x13U, 0x0BU, 0x09U, 0x13U, 0x0AU, 0x09U, 0x13U, 0x09U, 0x09U, 0x76U, 0x80U, 0xFFU, 0x6EU,
  0x05U, 0xFCU, 0xB2U, 0x01U, 0x0FU, 0x74U, 0xC2U, 0x00U, 0xD9U, 0x04U, 0xC0U, 0xFCU, 0x0CU, 0x09U, 0x50U, 0x17U,
  0x6EU, 0x65U, 0xC0U, 0xFCU, 0x0BU, 0x09U, 0x51U, 0x17U, 0x6EU, 0x5DU, 0xC0U, 0xFCU, 0x0AU, 0x09U, 0x52U, 0x17U,
  0x6EU, 0x55U, 0xC0U, 0xFCU, 0x09U, 0x09U, 0x53U, 0x17U, 0x6EU, 0x4DU, 0x72U, 0xC0U, 0x54U, 0x17U, 0x90U, 0xC0U,
  0x55U, 0x17U, 0x90U, 0xC0U, 0x56U, 0x17U, 0x90U, 0xC0U, 0x57U, 0x17U, 0x90U, 0xC0U, 0x58U, 0x17U, 0x90U, 0xC0U,
  0x59U, 0x17U, 0x76U, 0x80U, 0xFFU, 0x6AU, 0x30U, 0x72U, 0xC0U, 0x54U, 0x17U, 0x98U, 0xC0U, 0x55U, 0x17U, 0x98U,
  0xC0U, 0x56U, 0x17U, 0x98U, 0xC0U, 0x57U, 0x17U, 0x98U, 0xC0U, 0x58U, 0x17U, 0x98U, 0xC0U, 0x59U, 0x17U, 0x80U,
  0x00U, 0x6AU, 0x14U, 0x72U, 0x20U, 0x9CU, 0x80U, 0x03U, 0x3EU, 0x17U, 0x72U, 0x20U, 0xA4U, 0x03U, 0xDFU, 0x11U,
  0xC4U, 0x01U, 0xFCU, 0x93U, 0xCAU, 0x0EU, 0x77U, 0x44U, 0x0AU, 0x00U, 0x76U, 0x42U, 0x01U, 0x76U, 0x82U, 0x04U,
  0x6CU, 0x89U, 0x74U, 0xCFU, 0xDFU, 0x11U, 0xFFU, 0xB4U, 0xFCU, 0x93U, 0xCAU, 0x0EU
};

// @ 0x0F0200 (off 0x20200, 154 B): Boot Option & 5-ISK SRAM Initializer (0x0F0090 -> 0x1720, 0x0F00A0 -> 0x1750, 93LC66A[0x01FF])
static constexpr uint8_t kCaveBootOptInit[154] = {
  0xECU, 0xCCU, 0xD9U, 0x04U, 0x74U, 0x90U, 0x90U, 0x00U, 0x0FU, 0x72U, 0x0CU, 0x20U, 0x17U, 0xB2U, 0x77U, 0x84U,
  0x10U, 0x00U, 0x6CU, 0xF1U, 0xD9U, 0x04U, 0x74U, 0x90U, 0xA0U, 0x00U, 0x0FU, 0x72U, 0x0CU, 0x50U, 0x17U, 0xB2U,
  0x77U, 0x84U, 0x28U, 0x00U, 0x6CU, 0xF1U, 0xD9U, 0x04U, 0xD8U, 0x0CU, 0x31U, 0x17U, 0xB2U, 0x77U, 0x84U, 0x18U,
  0x00U, 0x6CU, 0xF6U, 0x7DU, 0xE2U, 0x01U, 0x00U, 0x7DU, 0xE2U, 0xFFU, 0x01U, 0x75U, 0xC0U, 0x37U, 0x17U, 0xFDU,
  0x07U, 0xD8U, 0x0DU, 0x7DU, 0xB4U, 0x80U, 0x00U, 0x6EU, 0x4AU, 0x0BU, 0x37U, 0x17U, 0x76U, 0x00U, 0x80U, 0x6EU,
  0x42U, 0x03U, 0x2EU, 0x17U, 0x76U, 0x00U, 0x40U, 0x6AU, 0x0BU, 0x9FU, 0x80U, 0x23U, 0x17U, 0x9FU, 0x01U, 0x24U,
  0x17U, 0xFEU, 0x09U, 0x97U, 0x7FU, 0x23U, 0x17U, 0x97U, 0xFEU, 0x24U, 0x17U, 0x0BU, 0x37U, 0x17U, 0x76U, 0x00U,
  0x01U, 0x6AU, 0x07U, 0x9FU, 0x20U, 0x24U, 0x17U, 0xFEU, 0x05U, 0x97U, 0xDFU, 0x24U, 0x17U, 0x0BU, 0x37U, 0x17U,
  0xE8U, 0xA0U, 0x94U, 0x07U, 0x76U, 0x40U, 0x03U, 0x76U, 0x80U, 0x08U, 0x6CU, 0x04U, 0x74U, 0xC0U, 0x03U, 0x03U,
  0x25U, 0x17U, 0x74U, 0xCFU, 0x30U, 0x17U, 0xA5U, 0xEDU, 0x33U, 0xF3U
};

// @ 0x0F02A0 (off 0x202A0, 107 B): Secondary 5-ISK 48-Bit Working Secret Key Loader -> 0x0919..0x091E
static constexpr uint8_t kCave5IskTrampoline[107] = {
  0xECU, 0xCCU, 0xFDU, 0xAEU, 0xC5U, 0x0EU, 0x72U, 0xFFU, 0x50U, 0x13U, 0x1DU, 0x09U, 0x72U, 0xFFU, 0x51U, 0x13U,
  0x1EU, 0x09U, 0x0BU, 0x3EU, 0x17U, 0xB7U, 0x3EU, 0x17U, 0x76U, 0x00U, 0x80U, 0x6AU, 0x4CU, 0x94U, 0x03U, 0x7CU,
  0x40U, 0x0AU, 0x73U, 0x04U, 0xC0U, 0xFCU, 0x0CU, 0x09U, 0x50U, 0x17U, 0x6EU, 0x3DU, 0xC0U, 0xFCU, 0x0BU, 0x09U,
  0x51U, 0x17U, 0x6EU, 0x35U, 0xC0U, 0xFCU, 0x0AU, 0x09U, 0x52U, 0x17U, 0x6EU, 0x2DU, 0xC0U, 0xFCU, 0x09U, 0x09U,
  0x53U, 0x17U, 0x6EU, 0x25U, 0x72U, 0xCFU, 0x54U, 0x17U, 0x19U, 0x09U, 0x72U, 0xCFU, 0x55U, 0x17U, 0x1AU, 0x09U,
  0x72U, 0xCFU, 0x56U, 0x17U, 0x1BU, 0x09U, 0x72U, 0xCFU, 0x57U, 0x17U, 0x1CU, 0x09U, 0x72U, 0xCFU, 0x58U, 0x17U,
  0x1DU, 0x09U, 0x72U, 0xCFU, 0x59U, 0x17U, 0x1EU, 0x09U, 0xEDU, 0x33U, 0xF3U
};

// @ 0x0F0320 (off 0x20320, 227 B): Tap-to-Blink Comfort Turn Signals (SRAM 0x1720..0x1736)
static constexpr uint8_t kCaveComfortBlinker[227] = {
  0xECU, 0xCCU, 0x76U, 0x8FU, 0x30U, 0x17U, 0xA5U, 0x6AU, 0x05U, 0xFDU, 0x00U, 0x02U, 0x0FU, 0x76U, 0x0FU, 0x23U,
  0x17U, 0x80U, 0x6EU, 0x05U, 0xFCU, 0xEEU, 0x03U, 0x0FU, 0x9FU, 0x80U, 0x2DU, 0x08U, 0x0BU, 0xC1U, 0x0DU, 0x80U,
  0x00U, 0x6AU, 0x05U, 0xFCU, 0xF2U, 0x03U, 0x0FU, 0x0BU, 0x96U, 0x0FU, 0x80U, 0x00U, 0x6AU, 0x48U, 0x76U, 0x8FU,
  0x36U, 0x17U, 0x00U, 0x6EU, 0x1FU, 0x0FU, 0x33U, 0x17U, 0x80U, 0x11U, 0x6AU, 0x28U, 0x38U, 0x6AU, 0x1CU, 0xB7U,
  0x33U, 0x17U, 0xB7U, 0x34U, 0x17U, 0xB7U, 0x35U, 0x17U, 0xB7U, 0x31U, 0x17U, 0xB7U, 0x32U, 0x17U, 0x74U, 0xCFU,
  0x36U, 0x17U, 0x01U, 0xB7U, 0x96U, 0x0FU, 0xFCU, 0xFBU, 0x03U, 0x0FU, 0xB7U, 0x33U, 0x17U, 0xB7U, 0x34U, 0x17U,
  0xB7U, 0x35U, 0x17U, 0x03U, 0x31U, 0x17U, 0x0BU, 0x32U, 0x17U, 0x76U, 0x80U, 0xFAU, 0x68U, 0x04U, 0xA7U, 0x32U,
  0x17U, 0xFCU, 0xFBU, 0x03U, 0x0FU, 0xB7U, 0x36U, 0x17U, 0x0BU, 0x31U, 0x17U, 0x80U, 0x00U, 0x6AU, 0x31U, 0x0FU,
  0x32U, 0x17U, 0xB7U, 0x31U, 0x17U, 0xB7U, 0x32U, 0x17U, 0x76U, 0x81U, 0x03U, 0x6CU, 0x23U, 0x03U, 0x33U, 0x17U,
  0x08U, 0x3BU, 0x26U, 0x17U, 0x69U, 0x11U, 0x0BU, 0x25U, 0x17U, 0x7CU, 0x40U, 0x40U, 0x77U, 0x50U, 0x10U, 0x00U,
  0x73U, 0x0FU, 0x34U, 0x17U, 0xFEU, 0x0AU, 0xB7U, 0x33U, 0x17U, 0xB7U, 0x34U, 0x17U, 0xB7U, 0x35U, 0x17U, 0x73U,
  0xF0U, 0x34U, 0x17U, 0x77U, 0x80U, 0x00U, 0x00U, 0x6AU, 0x11U, 0x77U, 0x50U, 0x01U, 0x00U, 0x73U, 0x0FU, 0x34U,
  0x17U, 0x72U, 0xFFU, 0x33U, 0x17U, 0x96U, 0x0FU, 0xFEU, 0x13U, 0xB7U, 0x33U, 0x17U, 0xFEU, 0x0EU, 0x97U, 0x7FU,
  0x2DU, 0x08U, 0xB7U, 0x33U, 0x17U, 0xB7U, 0x34U, 0x17U, 0xB7U, 0x35U, 0x17U, 0xEDU, 0x33U, 0x0BU, 0x23U, 0x08U,
  0xE8U, 0xD0U, 0xF3U
};

// @ 0x0F0410 (off 0x20410, 45 B): $1A F7 Read 16 B GunkModOptionBlock (0x1720..0x172F)
static constexpr uint8_t kCave1aF7Handler[45] = {
  0xECU, 0x4CU, 0x0CU, 0x76U, 0x8FU, 0x30U, 0x17U, 0xA5U, 0x6AU, 0x06U, 0xFDU, 0x00U, 0x02U, 0x0FU, 0x08U, 0xFDU,
  0xE4U, 0x7CU, 0x0DU, 0xB4U, 0x34U, 0x72U, 0xDCU, 0x20U, 0x17U, 0x63U, 0x09U, 0x77U, 0x44U, 0x01U, 0x00U, 0xA4U,
  0x76U, 0x80U, 0x10U, 0x6CU, 0xF0U, 0x7DU, 0xE2U, 0x10U, 0x00U, 0xFCU, 0xDAU, 0x80U, 0x0DU
};

// @ 0x0F0440 (off 0x20440, 45 B): $1A F8 Read 24 B GunkCarRegistry (SRAM 0x1778..0x178F, backed by M16C Data Flash 0x00F000)
static constexpr uint8_t kCave1aF8Handler[45] = {
  0xECU, 0x4CU, 0x0CU, 0x76U, 0x8FU, 0x30U, 0x17U, 0xA5U, 0x6AU, 0x06U, 0xFDU, 0x00U, 0x02U, 0x0FU, 0x08U, 0xFDU,
  0xE4U, 0x7CU, 0x0DU, 0xB4U, 0x34U, 0x72U, 0xDCU, 0x78U, 0x17U, 0x63U, 0x09U, 0x77U, 0x44U, 0x01U, 0x00U, 0xA4U,
  0x76U, 0x80U, 0x18U, 0x6CU, 0xF0U, 0x7DU, 0xE2U, 0x18U, 0x00U, 0xFCU, 0xDAU, 0x80U, 0x0DU
};

// @ 0x0F0470 (off 0x20470, 45 B): $1A F9 Read 20 B 5-ISK Slots #2..#3 (0x1750..0x1763)
static constexpr uint8_t kCave1aF9Handler[45] = {
  0xECU, 0x4CU, 0x0CU, 0x76U, 0x8FU, 0x30U, 0x17U, 0xA5U, 0x6AU, 0x06U, 0xFDU, 0x00U, 0x02U, 0x0FU, 0x08U, 0xFDU,
  0xE4U, 0x7CU, 0x0DU, 0xB4U, 0x34U, 0x72U, 0xDCU, 0x50U, 0x17U, 0x63U, 0x09U, 0x77U, 0x44U, 0x01U, 0x00U, 0xA4U,
  0x76U, 0x80U, 0x14U, 0x6CU, 0xF0U, 0x7DU, 0xE2U, 0x14U, 0x00U, 0xFCU, 0xDAU, 0x80U, 0x0DU
};

// @ 0x0F04A0 (off 0x204A0, 66 B): $3B F7 Write 16 B GunkModOptionBlock (0x1720..0x172F + 93LC66A[0x01FF])
static constexpr uint8_t kCave3bF7Handler[66] = {
  0xECU, 0xCCU, 0x76U, 0x8FU, 0x30U, 0x17U, 0xA5U, 0x6AU, 0x05U, 0xFDU, 0x00U, 0x02U, 0x0FU, 0xFDU, 0x94U, 0x7AU,
  0x0DU, 0x72U, 0xC0U, 0x39U, 0x09U, 0x72U, 0x04U, 0x75U, 0xC5U, 0x20U, 0x17U, 0x74U, 0xC2U, 0x10U, 0x72U, 0xC7U,
  0x63U, 0x09U, 0x77U, 0x44U, 0x01U, 0x00U, 0x77U, 0x45U, 0x01U, 0x00U, 0x76U, 0x52U, 0x01U, 0x6EU, 0xF0U, 0xEDU,
  0x33U, 0x7CU, 0xE2U, 0x01U, 0x7DU, 0xE2U, 0xFFU, 0x01U, 0x7CU, 0xE2U, 0x0EU, 0xFDU, 0xBBU, 0xB7U, 0x0DU, 0x7DU,
  0xB4U, 0xF3U
};

// @ 0x0F04E8 (off 0x204E8, 69 B): $3B F8 Write 24 B GunkCarRegistry (0x1778..0x178F + EW1 Data Flash 0x00F000 append @ 0x0F0670)
static constexpr uint8_t kCave3bF8Handler[69] = {
  0xECU, 0x4CU, 0x0CU, 0x76U, 0x8FU, 0x30U, 0x17U, 0xA5U, 0x6AU, 0x06U, 0xFDU, 0x00U, 0x02U, 0x0FU, 0x08U, 0xFDU,
  0x94U, 0x7AU, 0x0DU, 0x72U, 0xC0U, 0x39U, 0x09U, 0x72U, 0x04U, 0x75U, 0xC5U, 0x78U, 0x17U, 0x74U, 0xC2U, 0x18U,
  0x72U, 0xC7U, 0x63U, 0x09U, 0x77U, 0x44U, 0x01U, 0x00U, 0x77U, 0x45U, 0x01U, 0x00U, 0x76U, 0x52U, 0x01U, 0x6EU,
  0xF0U, 0xFDU, 0x70U, 0x06U, 0x0FU, 0x04U, 0x04U, 0x04U, 0x08U, 0xFDU, 0xE4U, 0x7CU, 0x0DU, 0x7DU, 0xE2U, 0x00U,
  0x00U, 0xFCU, 0xDAU, 0x80U, 0x0DU
};

// @ 0x0F0530 (off 0x20530, 65 B): $3B F9 Write 20 B 5-ISK Slots #2..#3 (0x1750..0x1763)
static constexpr uint8_t kCave3bF9Handler[65] = {
  0xECU, 0x4CU, 0x0CU, 0x76U, 0x8FU, 0x30U, 0x17U, 0xA5U, 0x6AU, 0x06U, 0xFDU, 0x00U, 0x02U, 0x0FU, 0x08U, 0xFDU,
  0x94U, 0x7AU, 0x0DU, 0x72U, 0xC0U, 0x39U, 0x09U, 0x72U, 0x04U, 0x75U, 0xC5U, 0x50U, 0x17U, 0x74U, 0xC2U, 0x14U,
  0x72U, 0xC7U, 0x63U, 0x09U, 0x77U, 0x44U, 0x01U, 0x00U, 0x77U, 0x45U, 0x01U, 0x00U, 0x76U, 0x52U, 0x01U, 0x6EU,
  0xF0U, 0xB7U, 0x3EU, 0x17U, 0x08U, 0xFDU, 0xE4U, 0x7CU, 0x0DU, 0x7DU, 0xE2U, 0x00U, 0x00U, 0xFCU, 0xDAU, 0x80U,
  0x0DU
};

// @ 0x0F0580 (off 0x20580, 45 B): $1A FA Read 20 B 5-ISK Slots #4..#5 (0x1764..0x1777)
static constexpr uint8_t kCave1aFaHandler[45] = {
  0xECU, 0x4CU, 0x0CU, 0x76U, 0x8FU, 0x30U, 0x17U, 0xA5U, 0x6AU, 0x06U, 0xFDU, 0x00U, 0x02U, 0x0FU, 0x08U, 0xFDU,
  0xE4U, 0x7CU, 0x0DU, 0xB4U, 0x34U, 0x72U, 0xDCU, 0x64U, 0x17U, 0x63U, 0x09U, 0x77U, 0x44U, 0x01U, 0x00U, 0xA4U,
  0x76U, 0x80U, 0x14U, 0x6CU, 0xF0U, 0x7DU, 0xE2U, 0x14U, 0x00U, 0xFCU, 0xDAU, 0x80U, 0x0DU
};

// @ 0x0F05B0 (off 0x205B0, 65 B): $3B FA Write 20 B 5-ISK Slots #4..#5 (0x1764..0x1777)
static constexpr uint8_t kCave3bFaHandler[65] = {
  0xECU, 0x4CU, 0x0CU, 0x76U, 0x8FU, 0x30U, 0x17U, 0xA5U, 0x6AU, 0x06U, 0xFDU, 0x00U, 0x02U, 0x0FU, 0x08U, 0xFDU,
  0x94U, 0x7AU, 0x0DU, 0x72U, 0xC0U, 0x39U, 0x09U, 0x72U, 0x04U, 0x75U, 0xC5U, 0x64U, 0x17U, 0x74U, 0xC2U, 0x14U,
  0x72U, 0xC7U, 0x63U, 0x09U, 0x77U, 0x44U, 0x01U, 0x00U, 0x77U, 0x45U, 0x01U, 0x00U, 0x76U, 0x52U, 0x01U, 0x6EU,
  0xF0U, 0xB7U, 0x3EU, 0x17U, 0x08U, 0xFDU, 0xE4U, 0x7CU, 0x0DU, 0x7DU, 0xE2U, 0x00U, 0x00U, 0xFCU, 0xDAU, 0x80U,
  0x0DU
};

// @ 0x0F05F8 (off 0x205F8, 45 B): $1A FB Read 8 B GunkCimControlStatus (0x1790..0x1797)
static constexpr uint8_t kCave1aFbHandler[45] = {
  0xECU, 0x4CU, 0x0CU, 0x76U, 0x8FU, 0x30U, 0x17U, 0xA5U, 0x6AU, 0x06U, 0xFDU, 0x00U, 0x02U, 0x0FU, 0x08U, 0xFDU,
  0xE4U, 0x7CU, 0x0DU, 0xB4U, 0x34U, 0x72U, 0xDCU, 0x90U, 0x17U, 0x63U, 0x09U, 0x77U, 0x44U, 0x01U, 0x00U, 0xA4U,
  0x76U, 0x80U, 0x08U, 0x6CU, 0xF0U, 0x7DU, 0xE2U, 0x08U, 0x00U, 0xFCU, 0xDAU, 0x80U, 0x0DU
};

// @ 0x0F0628 (off 0x20628, 69 B): $3B FB Write 8 B GunkCimControlCmd (0x1798..0x179F -> JSR 0x0F0700 Crank/ISM Gate Sequencer)
static constexpr uint8_t kCave3bFbHandler[69] = {
  0xECU, 0x4CU, 0x0CU, 0x76U, 0x8FU, 0x30U, 0x17U, 0xA5U, 0x6AU, 0x06U, 0xFDU, 0x00U, 0x02U, 0x0FU, 0x08U, 0xFDU,
  0x94U, 0x7AU, 0x0DU, 0x72U, 0xC0U, 0x39U, 0x09U, 0x72U, 0x04U, 0x75U, 0xC5U, 0x98U, 0x17U, 0x74U, 0xC2U, 0x08U,
  0x72U, 0xC7U, 0x63U, 0x09U, 0x77U, 0x44U, 0x01U, 0x00U, 0x77U, 0x45U, 0x01U, 0x00U, 0x76U, 0x52U, 0x01U, 0x6EU,
  0xF0U, 0xFDU, 0x00U, 0x07U, 0x0FU, 0x04U, 0x04U, 0x04U, 0x08U, 0xFDU, 0xE4U, 0x7CU, 0x0DU, 0x7DU, 0xE2U, 0x00U,
  0x00U, 0xFCU, 0xDAU, 0x80U, 0x0DU
};

// @ 0x0F0670 (off 0x20670, 96 B): M16C/6N4 EW1 Data Flash (0x00F000..0x00FFFF) Wear-Leveled 32B Slot Appender
//   - Scans 128 x 32B slots in 0x00F000..0x00FFFF for first blank (0xFFFF) slot (ping-pong erases inactive 2KB block on wrap),
//     enters EW1 mode via FMR0 (0x03B7) & FMR1 (0x03B5), programs [0xA5F8, seq16, SRAM 0x1778..0x178F, crc16, 0x0000],
//     exits EW1 mode cleanly, and NEVER touches external 93LC66A EEPROM!
static constexpr uint8_t kCaveM16cDataFlashF8[96] = {
  0xECU, 0xCCU, 0xEBU, 0x04U, 0x40U, 0x75U, 0xC4U, 0x00U, 0xF0U, 0x75U, 0xC2U, 0x80U, 0x00U, 0xD9U, 0xFFU, 0x00U,
  0x81U, 0xFFU, 0xFFU, 0x6AU, 0x12U, 0x77U, 0x44U, 0x20U, 0x00U, 0x77U, 0x52U, 0x01U, 0x00U, 0x6EU, 0xEDU, 0x75U,
  0xC4U, 0x00U, 0xF0U, 0xFEU, 0x02U, 0x04U, 0x04U, 0x9FU, 0x02U, 0xB7U, 0x03U, 0x97U, 0xFDU, 0xB7U, 0x03U, 0x9FU,
  0x02U, 0xB7U, 0x03U, 0x9FU, 0x02U, 0xB5U, 0x03U, 0x75U, 0xCFU, 0x78U, 0x17U, 0x75U, 0xC5U, 0x78U, 0x17U, 0x74U,
  0xC2U, 0x0CU, 0x75U, 0xC0U, 0x40U, 0x00U, 0x73U, 0x06U, 0x73U, 0x76U, 0x76U, 0x0FU, 0xB7U, 0x03U, 0x01U, 0x6AU,
  0xF9U, 0x77U, 0x44U, 0x02U, 0x00U, 0x77U, 0x45U, 0x02U, 0x00U, 0x76U, 0x52U, 0x01U, 0x6EU, 0xDFU, 0xEDU, 0x33U
};

// @ 0x0F0700 (off 0x20700, 112 B): Native CIM Crank Sequencer ([ Start Engine ] + 4th-Btn Fob Hold + ISM Key-Swap Gate Hold)
//   - Verifies in CIM RAM: Key authenticated in ISM at ON (+15 & +X), RPM==0, Speed==0, Park/Neutral (0x08F3 & 0x80), VBAT>=10.2V.
//   - Asserts native P-Bus ignition ST (+54 load-shed) until RPM >= 650 for 250 ms or 3.5 s timeout, OR holds ISM gate
//     unlocked (0x0E35 |= 0x80) while inhibiting starter crank during guided Add-Blank-Key / Share-Key swap!
static constexpr uint8_t kCaveCimCrankSequencer[112] = {
  0xECU, 0xCCU, 0x76U, 0x8FU, 0x98U, 0x17U, 0x47U, 0x6EU, 0x5DU, 0x76U, 0x8FU, 0x99U, 0x17U, 0x43U, 0x6EU, 0x55U,
  0x0BU, 0x9AU, 0x17U, 0x76U, 0x80U, 0x02U, 0x6EU, 0x14U, 0x74U, 0xCFU, 0x90U, 0x17U, 0x05U, 0x9FU, 0x30U, 0x91U,
  0x17U, 0x9FU, 0x80U, 0x35U, 0x0EU, 0xFCU, 0x6AU, 0x07U, 0x0FU, 0x76U, 0x80U, 0x03U, 0x6EU, 0x14U, 0xB7U, 0x90U,
  0x17U, 0x97U, 0xCFU, 0x91U, 0x17U, 0x97U, 0x7FU, 0x35U, 0x0EU, 0xFCU, 0x6AU, 0x07U, 0x0FU, 0x76U, 0x80U, 0x01U,
  0x6EU, 0x26U, 0x76U, 0x0FU, 0x91U, 0x17U, 0x20U, 0x6EU, 0x1AU, 0x76U, 0x0FU, 0x44U, 0x0EU, 0x20U, 0x6AU, 0x12U,
  0x76U, 0x0FU, 0xF3U, 0x08U, 0x80U, 0x6AU, 0x0AU, 0x74U, 0xCFU, 0x90U, 0x17U, 0x01U, 0x9FU, 0x40U, 0x91U, 0x17U,
  0xFEU, 0x06U, 0x74U, 0xCFU, 0x90U, 0x17U, 0x04U, 0x72U, 0xDCU, 0x09U, 0x09U, 0x92U, 0x17U, 0xEDU, 0x33U, 0xF3U
};

static constexpr uint8_t kCaveDid1aF7Entry18[18] = {
  0xF7U, 0x10U, 0x04U, 0x0FU, 0x00U, 0xDFU, 0x77U, 0x0DU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x04U, 0x02U, 0x02U,
  0x02U, 0x0FU
};

static constexpr uint8_t kCaveDid1aF8Entry18[18] = {
  0xF8U, 0x40U, 0x04U, 0x0FU, 0x00U, 0xDFU, 0x77U, 0x0DU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x04U, 0x02U, 0x02U,
  0x02U, 0x0FU
};

static constexpr uint8_t kCaveDid1aF9Entry18[18] = {
  0xF9U, 0x70U, 0x04U, 0x0FU, 0x00U, 0xDFU, 0x77U, 0x0DU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x04U, 0x02U, 0x02U,
  0x02U, 0x0FU
};

static constexpr uint8_t kCaveDid1aFaEntry18[18] = {
  0xFAU, 0x80U, 0x05U, 0x0FU, 0x00U, 0xDFU, 0x77U, 0x0DU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x04U, 0x02U, 0x02U,
  0x02U, 0x0FU
};

static constexpr uint8_t kCaveDid1aFbEntry18[18] = {
  0xFBU, 0xF8U, 0x05U, 0x0FU, 0x00U, 0xDFU, 0x77U, 0x0DU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x04U, 0x02U, 0x02U,
  0x02U, 0x0FU
};

static constexpr uint8_t kCaveDid3bF7Entry18[18] = {
  0xF7U, 0xA0U, 0x04U, 0x0FU, 0x00U, 0xF2U, 0xBDU, 0x0DU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x07U, 0x02U, 0x12U,
  0x12U, 0x0FU
};

static constexpr uint8_t kCaveDid3bF8Entry18[18] = {
  0xF8U, 0xE8U, 0x04U, 0x0FU, 0x00U, 0xE7U, 0x77U, 0x0DU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x07U, 0x02U, 0x1AU,
  0x1AU, 0x0FU
};

static constexpr uint8_t kCaveDid3bF9Entry18[18] = {
  0xF9U, 0x30U, 0x05U, 0x0FU, 0x00U, 0xE7U, 0x77U, 0x0DU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x07U, 0x02U, 0x16U,
  0x16U, 0x0FU
};

static constexpr uint8_t kCaveDid3bFaEntry18[18] = {
  0xFAU, 0xB0U, 0x05U, 0x0FU, 0x00U, 0xE7U, 0x77U, 0x0DU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x07U, 0x02U, 0x16U,
  0x16U, 0x0FU
};

static constexpr uint8_t kCaveDid3bFbEntry18[18] = {
  0xFBU, 0x28U, 0x06U, 0x0FU, 0x00U, 0xE7U, 0x77U, 0x0DU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x07U, 0x02U, 0x0AU,
  0x0AU, 0x0FU
};

// @ 0x0F0BC0 (off 0x20BC0, 67 B): Pre-seeds +30 cold-boot / killswitch SCL state & Unlocked Hall tokens
static constexpr uint8_t kCaveUnpluggedSclColdBoot[67] = {
  0x74U, 0xCFU, 0xEAU, 0x13U, 0x06U, 0x74U, 0xCFU, 0xEBU, 0x13U, 0x51U, 0x74U, 0xCFU, 0xECU, 0x13U, 0xC5U, 0x74U,
  0xCFU, 0x12U, 0x0DU, 0x01U, 0x74U, 0xCFU, 0x13U, 0x0DU, 0x01U, 0x74U, 0xCFU, 0x27U, 0x0DU, 0x0CU, 0xB7U, 0x17U,
  0x0DU, 0x74U, 0xCFU, 0xFFU, 0x0EU, 0xABU, 0x74U, 0xCFU, 0x00U, 0x0FU, 0xC6U, 0xB7U, 0x01U, 0x0FU, 0x74U, 0xCFU,
  0x04U, 0x0FU, 0x52U, 0x74U, 0xCFU, 0x05U, 0x0FU, 0x52U, 0x74U, 0xCFU, 0x06U, 0x0FU, 0x52U, 0x76U, 0x0FU, 0x96U,
  0x0EU, 0x02U, 0xF3U
};

// @ 0x0F0C10 (off 0x20C10, 206 B): Unplugged-SCL 1st-Insert ISM Pin-2 Solenoid Release + 0% Idle Coil Duty
static constexpr uint8_t kCaveUnpluggedSclSolenoid[206] = {
  0x76U, 0x8FU, 0x30U, 0x17U, 0xA5U, 0x6AU, 0x0DU, 0x74U, 0x81U, 0x94U, 0x00U, 0x0FU, 0x76U, 0x01U, 0x20U, 0x6EU,
  0x21U, 0xFEU, 0x08U, 0x76U, 0x0FU, 0x24U, 0x17U, 0x20U, 0x6EU, 0x18U, 0x80U, 0x00U, 0x6EU, 0x0CU, 0x76U, 0x0FU,
  0x53U, 0x0EU, 0x01U, 0x6EU, 0x09U, 0xFCU, 0x81U, 0x36U, 0x0EU, 0xFCU, 0xAEU, 0x36U, 0x0EU, 0xFCU, 0xABU, 0x36U,
  0x0EU, 0x74U, 0xCFU, 0x53U, 0x0DU, 0x01U, 0x74U, 0xCFU, 0x12U, 0x0DU, 0x01U, 0x0FU, 0x53U, 0x10U, 0x93U, 0x03U,
  0x76U, 0x81U, 0x03U, 0x6AU, 0x6DU, 0x76U, 0x0FU, 0x53U, 0x0EU, 0x06U, 0x6AU, 0x66U, 0x0FU, 0x44U, 0x0EU, 0x93U,
  0x78U, 0x6AU, 0x5FU, 0x76U, 0x81U, 0x08U, 0x6EU, 0x6DU, 0x0FU, 0x45U, 0x0EU, 0x93U, 0x78U, 0x76U, 0x81U, 0x70U,
  0x6EU, 0x63U, 0x76U, 0x8FU, 0x55U, 0x0DU, 0x01U, 0x6EU, 0x52U, 0x76U, 0x8FU, 0x56U, 0x0DU, 0x00U, 0x6EU, 0x4BU,
  0x76U, 0x0FU, 0xC2U, 0x0DU, 0x03U, 0x6EU, 0x07U, 0xD1U, 0x5FU, 0x9FU, 0x0DU, 0x68U, 0x48U, 0x76U, 0x0FU, 0x28U,
  0x13U, 0x01U, 0x6AU, 0x24U, 0x76U, 0x0FU, 0x53U, 0x10U, 0x02U, 0x6EU, 0x1DU, 0x76U, 0x0FU, 0xD4U, 0x08U, 0x80U,
  0x6AU, 0x16U, 0x76U, 0x0FU, 0x24U, 0x11U, 0x60U, 0x6AU, 0x0FU, 0x76U, 0x0FU, 0xFBU, 0x08U, 0x80U, 0x6EU, 0x08U,
  0x76U, 0x0FU, 0xF3U, 0x08U, 0x80U, 0x6AU, 0x1EU, 0x9FU, 0x80U, 0x35U, 0x0EU, 0xC4U, 0x02U, 0xFCU, 0x34U, 0x38U,
  0x0EU, 0x97U, 0x7FU, 0x35U, 0x0EU, 0xB4U, 0xFCU, 0x34U, 0x38U, 0x0EU, 0x97U, 0x7FU, 0x35U, 0x0EU, 0xC4U, 0x01U,
  0xFCU, 0x34U, 0x38U, 0x0EU, 0x97U, 0x7FU, 0x35U, 0x0EU, 0xC4U, 0x03U, 0xFCU, 0x34U, 0x38U, 0x0EU
};

// @ 0x0F0CE0 (off 0x20CE0, 77 B): Unplugged-SCL DTC & SID Popup Filter reading 14 B allow bitmask @ 0x0F00D0
static constexpr uint8_t kCaveDtcAllowFilter[77] = {
  0x76U, 0x8FU, 0x30U, 0x17U, 0xA5U, 0x6AU, 0x0DU, 0x74U, 0x80U, 0x94U, 0x00U, 0x0FU, 0x76U, 0x00U, 0x20U, 0x6AU,
  0x27U, 0xFEU, 0x08U, 0x76U, 0x0FU, 0x24U, 0x17U, 0x20U, 0x6AU, 0x1EU, 0x0FU, 0x14U, 0x0CU, 0xE8U, 0xA1U, 0x30U,
  0x74U, 0x92U, 0xD0U, 0x00U, 0x0FU, 0x0BU, 0x14U, 0x0CU, 0x94U, 0x07U, 0x6AU, 0x07U, 0xE8U, 0x82U, 0xC8U, 0xF0U,
  0x6EU, 0xFBU, 0x76U, 0x02U, 0x01U, 0x6AU, 0x0AU, 0x0FU, 0x14U, 0x0CU, 0xE8U, 0xA1U, 0xFCU, 0xEBU, 0xCAU, 0x0DU,
  0x0BU, 0x14U, 0x0CU, 0x72U, 0x04U, 0xD8U, 0x0CU, 0xA9U, 0x0BU, 0xFCU, 0xE7U, 0xCBU, 0x0DU
};

// @ 0x0F0D30 (off 0x20D30, 132 B): Live $3B F7 No-ICM 0x045 Marriage Spoof + Optional 5 Hz Awake-Only Telemetry (0x1053 gated)
static constexpr uint8_t kCaveNoIcmTelemetry[132] = {
  0xECU, 0xCCU, 0x76U, 0x8FU, 0x30U, 0x17U, 0xA5U, 0x6AU, 0x05U, 0xFDU, 0x00U, 0x02U, 0x0FU, 0x04U, 0x76U, 0x0FU,
  0x53U, 0x10U, 0x01U, 0x6EU, 0x68U, 0x0BU, 0x28U, 0x17U, 0x76U, 0x00U, 0x01U, 0x6AU, 0x06U, 0x74U, 0xCFU, 0x60U,
  0x08U, 0x40U, 0x76U, 0x00U, 0x02U, 0x6AU, 0x56U, 0x87U, 0x01U, 0x40U, 0x17U, 0x76U, 0x8FU, 0x40U, 0x17U, 0x14U,
  0x6CU, 0x4BU, 0xB7U, 0x40U, 0x17U, 0x74U, 0xC0U, 0x47U, 0x76U, 0x0FU, 0xD4U, 0x08U, 0x20U, 0x6AU, 0x04U, 0x76U,
  0x10U, 0x80U, 0x03U, 0x01U, 0x08U, 0x0BU, 0x3CU, 0x08U, 0x03U, 0x02U, 0x08U, 0x0BU, 0x4EU, 0x08U, 0x03U, 0x03U,
  0x08U, 0x0BU, 0x3EU, 0x08U, 0x03U, 0x04U, 0x08U, 0x0BU, 0x3FU, 0x08U, 0x03U, 0x05U, 0x08U, 0x0BU, 0xA5U, 0x08U,
  0x03U, 0x06U, 0x08U, 0x0BU, 0xC4U, 0x06U, 0x03U, 0x07U, 0x08U, 0x87U, 0x01U, 0x41U, 0x17U, 0x0BU, 0x41U, 0x17U,
  0x94U, 0x0FU, 0x03U, 0x08U, 0x08U, 0x74U, 0xC0U, 0x04U, 0xFDU, 0xB6U, 0x9AU, 0x0EU, 0xEDU, 0x33U, 0x0BU, 0x23U,
  0x08U, 0xE8U, 0xD0U, 0xF3U
};

// @ 0x0F0DC0 (off 0x20DC0, 195 B): Pickable Steering-Wheel MAUTO Sentronic Shifter Remap (0x1729..0x172B, 0x1053 gated)
static constexpr uint8_t kCaveMautoWheelShifter[195] = {
  0xECU, 0xCCU, 0x76U, 0x8FU, 0x30U, 0x17U, 0xA5U, 0x6AU, 0x05U, 0xFDU, 0x00U, 0x02U, 0x0FU, 0x04U, 0x76U, 0x0FU,
  0x53U, 0x10U, 0x02U, 0x6AU, 0x08U, 0xB7U, 0x43U, 0x17U, 0xFCU, 0x7AU, 0x0EU, 0x0FU, 0x0BU, 0x29U, 0x17U, 0x3BU,
  0x2AU, 0x17U, 0x6EU, 0x05U, 0xFCU, 0x7AU, 0x0EU, 0x0FU, 0x74U, 0xC3U, 0x01U, 0x76U, 0x0FU, 0x32U, 0x08U, 0x02U,
  0x6EU, 0x0EU, 0x0BU, 0xE8U, 0x06U, 0x94U, 0x0FU, 0x76U, 0x80U, 0x06U, 0x6AU, 0x04U, 0x74U, 0xC3U, 0x00U, 0x72U,
  0xF2U, 0x50U, 0x0DU, 0x76U, 0x83U, 0x00U, 0x6EU, 0x08U, 0x76U, 0x8FU, 0x2BU, 0x17U, 0x00U, 0x6AU, 0x14U, 0x72U,
  0x20U, 0x80U, 0x00U, 0x6AU, 0x0EU, 0x3BU, 0x29U, 0x17U, 0x6AU, 0x06U, 0x3BU, 0x2AU, 0x17U, 0x6EU, 0x04U, 0xB7U,
  0x50U, 0x0DU, 0xB3U, 0x76U, 0x83U, 0x01U, 0x6EU, 0x39U, 0x0BU, 0x42U, 0x17U, 0x80U, 0x00U, 0x6AU, 0x04U, 0x76U,
  0x10U, 0x80U, 0x72U, 0x03U, 0x0BU, 0x29U, 0x17U, 0x80U, 0x00U, 0x6AU, 0x0CU, 0xC0U, 0x20U, 0x6AU, 0x05U, 0xC0U,
  0x30U, 0x6EU, 0x04U, 0x74U, 0xC1U, 0x40U, 0x0BU, 0x2AU, 0x17U, 0x80U, 0x00U, 0x6AU, 0x14U, 0xC0U, 0x20U, 0x6AU,
  0x05U, 0xC0U, 0x30U, 0x6EU, 0x0CU, 0x76U, 0x81U, 0x00U, 0x6AU, 0x04U, 0xB3U, 0xFEU, 0x04U, 0x74U, 0xC1U, 0x20U,
  0x08U, 0x3BU, 0x43U, 0x17U, 0x6AU, 0x15U, 0x03U, 0x43U, 0x17U, 0x74U, 0xC0U, 0x1FU, 0x13U, 0x7EU, 0x06U, 0x1CU,
  0x07U, 0x7EU, 0x06U, 0x74U, 0xC0U, 0x05U, 0xFDU, 0xF0U, 0x9FU, 0x0EU, 0xEDU, 0x33U, 0x74U, 0xC0U, 0xFFU, 0x13U,
  0x22U, 0x08U, 0xF3U
};

// @ 0x0F0EA0 (off 0x20EA0, 80 B): Right-Pad SID Button Capture & M-Gate 0x290 Byte-1 Mute
static constexpr uint8_t kCaveMautoRightSidMute[80] = {
  0xECU, 0xCCU, 0x76U, 0x8FU, 0x30U, 0x17U, 0xA5U, 0x6AU, 0x05U, 0xFDU, 0x00U, 0x02U, 0x0FU, 0x0BU, 0xADU, 0x0FU,
  0x03U, 0x42U, 0x17U, 0x80U, 0x00U, 0x6AU, 0x34U, 0x0BU, 0x29U, 0x17U, 0x3BU, 0x2AU, 0x17U, 0x6AU, 0x2CU, 0x76U,
  0x0FU, 0x32U, 0x08U, 0x02U, 0x6EU, 0x12U, 0x0FU, 0xE8U, 0x06U, 0x93U, 0x0FU, 0x76U, 0x81U, 0x06U, 0x6AU, 0x08U,
  0x76U, 0x8FU, 0x2BU, 0x17U, 0x00U, 0x6AU, 0x14U, 0x0BU, 0x42U, 0x17U, 0x76U, 0x10U, 0x80U, 0x3BU, 0x29U, 0x17U,
  0x6AU, 0x06U, 0x3BU, 0x2AU, 0x17U, 0x6EU, 0x04U, 0xB7U, 0xADU, 0x0FU, 0xEDU, 0x33U, 0xFCU, 0xB1U, 0x4FU, 0x0DU
};

// @ 0x0F0F00 (off 0x20F00, 260 B): PyGhidra-Verified CIM -> AW55 TCM (55560822AA) Held-Level Sport (0x04) & Winter (0x02)
static constexpr uint8_t kCaveTcmDriveMode[260] = {
  0x76U, 0x0FU, 0x53U, 0x10U, 0x02U, 0x6AU, 0x0BU, 0xB7U, 0x44U, 0x17U, 0xB7U, 0x48U, 0x17U, 0xFCU, 0xFCU, 0x0FU,
  0x0FU, 0x0BU, 0x2CU, 0x17U, 0x80U, 0x00U, 0x6EU, 0x08U, 0xB7U, 0x44U, 0x17U, 0xFCU, 0xCBU, 0x0FU, 0x0FU, 0x76U,
  0x0FU, 0x32U, 0x08U, 0x02U, 0x6EU, 0x0BU, 0x0FU, 0xE8U, 0x06U, 0x93U, 0x0FU, 0x76U, 0x81U, 0x06U, 0x6EU, 0x0EU,
  0xB7U, 0x44U, 0x17U, 0xB7U, 0x46U, 0x17U, 0xB7U, 0x47U, 0x17U, 0xFCU, 0xCBU, 0x0FU, 0x0FU, 0x76U, 0x80U, 0x03U,
  0x6EU, 0x08U, 0x0BU, 0x20U, 0x08U, 0x94U, 0x80U, 0xFEU, 0x06U, 0x0BU, 0x21U, 0x08U, 0x94U, 0x30U, 0x80U, 0x00U,
  0x6AU, 0x04U, 0x74U, 0xC0U, 0x01U, 0x0FU, 0x45U, 0x17U, 0x03U, 0x45U, 0x17U, 0x80U, 0x00U, 0x6AU, 0x0EU, 0x76U,
  0x81U, 0x00U, 0x6EU, 0x09U, 0xA7U, 0x46U, 0x17U, 0x74U, 0xCFU, 0x47U, 0x17U, 0x48U, 0x0BU, 0x47U, 0x17U, 0x80U,
  0x00U, 0x6AU, 0x59U, 0xC8U, 0xF0U, 0x03U, 0x47U, 0x17U, 0x6EU, 0x52U, 0x0BU, 0x46U, 0x17U, 0xB7U, 0x46U, 0x17U,
  0x76U, 0x8FU, 0x2CU, 0x17U, 0x03U, 0x6EU, 0x10U, 0xA7U, 0x44U, 0x17U, 0x76U, 0x8FU, 0x44U, 0x17U, 0x03U, 0x6EU,
  0x3BU, 0xB7U, 0x44U, 0x17U, 0xFEU, 0x36U, 0x76U, 0x80U, 0x02U, 0x6EU, 0x14U, 0x76U, 0x8FU, 0x44U, 0x17U, 0x01U,
  0x6EU, 0x06U, 0xB7U, 0x44U, 0x17U, 0xFEU, 0x25U, 0x74U, 0xCFU, 0x44U, 0x17U, 0x01U, 0xFEU, 0x1EU, 0x76U, 0x80U,
  0x03U, 0x6EU, 0x19U, 0x76U, 0x8FU, 0x2CU, 0x17U, 0x02U, 0x6EU, 0x12U, 0x76U, 0x8FU, 0x44U, 0x17U, 0x02U, 0x6EU,
  0x06U, 0xB7U, 0x44U, 0x17U, 0xFEU, 0x06U, 0x74U, 0xCFU, 0x44U, 0x17U, 0x02U, 0x0BU, 0x90U, 0x06U, 0x94U, 0xF8U,
  0x0FU, 0x44U, 0x17U, 0x76U, 0x81U, 0x01U, 0x6EU, 0x04U, 0x76U, 0x10U, 0x04U, 0x76U, 0x81U, 0x02U, 0x6EU, 0x04U,
  0x76U, 0x10U, 0x02U, 0x03U, 0x90U, 0x06U, 0x9FU, 0x01U, 0x94U, 0x06U, 0x0BU, 0x44U, 0x17U, 0x3BU, 0x48U, 0x17U,
  0x6AU, 0x0BU, 0x03U, 0x48U, 0x17U, 0x74U, 0xC0U, 0x08U, 0xFDU, 0xF0U, 0x9FU, 0x0EU, 0xEDU, 0x33U, 0x0BU, 0x23U,
  0x08U, 0xE8U, 0xD0U, 0xF3U
};

// Builds 14-byte DTC allow bitmask for CIM's 107-entry DTC table (0x0D1910 + 8*idx, #0..#106).
// Preserves real key/ISM diagnostics (#6/#7 B3057, #12..#16 B1440, #35/#36 B3055/B3056, #42/#43 U1501),
// Key 1 Fob Low Battery (#67 B3109-00), real P-Bus/I-Bus CAN Bus-Off (#72/#73 U2100-00/-0F),
// and real Ignition Switch faults (#74..#76 B1368/B1383)!
inline void buildCimDtcAllowMask14(bool maskUnpluggedScl, bool /*maskNoIcm*/, uint8_t outMask14[14]) {
  memset(outMask14, 0xFF, 14U);
  auto maskOut = [&](uint8_t idx) {
    if (idx < 107U) outMask14[idx >> 3U] &= (uint8_t)~(1U << (idx & 7U));
  };
  if (maskUnpluggedScl) {
    // B1445-01/02 (#44..#45) & U1500-01/0F/38 (#46..#48)
    for (uint8_t i = 44U; i <= 48U; ++i) maskOut(i);
    // Switched SCL supply B0997 (#77..#80), B3945/46/48 (#81..#84), B1020 (#85..#91),
    // C0490-01/06 (#92..#93), C0547-01/02/04 (#94..#96), C0549-01/06/08 (#97..#99),
    // C0548-01/06/08 (#100..#102), B3943-48 & B3947-00 (#103..#104)
    for (uint8_t i = 77U; i <= 104U; ++i) maskOut(i);
  }
}

// Unpacks user-local 01_MOD6186_12842079AA.gbf (179,732 B) or raw 179,712 B .bin
inline bool extractCimApp179kFromGbfOrBin(const std::vector<uint8_t> &raw,
                                          std::vector<uint8_t> &outApp179k,
                                          uint8_t outGbfHdr20[20],
                                          bool &outHadGbfHdr) {
  outHadGbfHdr = false;
  if (outGbfHdr20) memset(outGbfHdr20, 0, 20U);
  if (raw.size() == CIM_APP_FLASH_SIZE_BYTES) {
    outApp179k = raw;
    return true;
  }
  if (raw.size() >= 20U + CIM_APP_FLASH_SIZE_BYTES) {
    const uint32_t baseAddr = ((uint32_t)raw[12] << 24) | ((uint32_t)raw[13] << 16) |
                              ((uint32_t)raw[14] << 8) | (uint32_t)raw[15];
    const uint32_t segLen   = ((uint32_t)raw[16] << 24) | ((uint32_t)raw[17] << 16) |
                              ((uint32_t)raw[18] << 8) | (uint32_t)raw[19];
    if (baseAddr == CIM_APP_FLASH_BASE_ADDR && segLen == CIM_APP_FLASH_SIZE_BYTES) {
      if (outGbfHdr20) memcpy(outGbfHdr20, raw.data(), 20U);
      outHadGbfHdr = true;
      outApp179k.assign(raw.begin() + 20, raw.begin() + 20 + CIM_APP_FLASH_SIZE_BYTES);
      return true;
    }
  }
  return false;
}

// Unpacks user-local 02_MOD749_12789509AA.gbf or raw 867 B loader
inline bool extractCimMod749Loader867(const std::vector<uint8_t> &raw,
                                      std::vector<uint8_t> &outLoader867) {
  if (raw.size() == CIM_MOD749_LOADER_SIZE_BYTES) {
    outLoader867 = raw;
    return true;
  }
  if (raw.size() >= 20U + CIM_MOD749_LOADER_SIZE_BYTES) {
    const uint32_t baseAddr = ((uint32_t)raw[12] << 24) | ((uint32_t)raw[13] << 16) |
                              ((uint32_t)raw[14] << 8) | (uint32_t)raw[15];
    const uint32_t segLen   = ((uint32_t)raw[16] << 24) | ((uint32_t)raw[17] << 16) |
                              ((uint32_t)raw[18] << 8) | (uint32_t)raw[19];
    if ((baseAddr == CIM_MOD749_LOADER_LOAD_ADDR || baseAddr == 0x0C0000UL || baseAddr == 0x000400UL) &&
        segLen == CIM_MOD749_LOADER_SIZE_BYTES) {
      outLoader867.assign(raw.begin() + 20, raw.begin() + 20 + CIM_MOD749_LOADER_SIZE_BYTES);
      return true;
    }
  }
  return false;
}

inline void detectInstalledCimPatches(const uint8_t *app179k, size_t len,
                                      bool &outScl, bool &outComfort, bool &out5Isk,
                                      bool *outNoIcm = nullptr, bool *outTelem5Hz = nullptr) {
  outScl = outComfort = out5Isk = false;
  if (outNoIcm) *outNoIcm = false;
  if (outTelem5Hz) *outTelem5Hz = false;
  if (!app179k || len != CIM_APP_FLASH_SIZE_BYTES) return;
  outScl = (memcmp(app179k + 0x10578U, g_cim_hunk_0_mod, 11U) == 0) &&
           (memcmp(app179k + 0x10A02U, g_cim_hunk_1_mod, 7U) == 0);
  outComfort = (memcmp(app179k + 0x17F74U, kPatchHunkComfort_0E7F74, 5U) == 0);
  out5Isk    = (memcmp(app179k + 0x1C452U, kPatchHunk5Isk_0EC452, 15U) == 0) &&
               (memcmp(app179k + 0x1CA8DU, kPatchHunk5IskIde_0ECA8D, 5U) == 0);
  const uint8_t tf = app179k[kCimCaveTelemFlagOff];
  if (tf != 0xFFU) {
    if (outNoIcm)    *outNoIcm    = ((tf & kCimOptP3NoIcm) != 0U);
    if (outTelem5Hz) *outTelem5Hz = ((tf & kCimOptP3Telem5Hz) != 0U);
  }
}

// Normalizes any genuine stock or Gunk-patched 12842079AA image back to stock, verifies IEEE CRC32 == 0x9EDE969F
// (fail-closed against non-12842079AA files!), applies selected v2.4.6 patches, and updates 3-bank MCRF4XX CRCs.
inline bool buildPatchedCim12842079Slots(const uint8_t *inApp179k,
                                         size_t inLen,
                                         bool enableScl,
                                         bool enableComfort,
                                         uint8_t comfortFlashes,
                                         uint8_t tapMode,
                                         bool oppCancel,
                                         bool enable5Isk,
                                         const Cim5IskSlot customSlots4[4],
                                         std::vector<uint8_t> &out179k,
                                         uint16_t outBankCrcsBe[3],
                                         std::wstring &outErr,
                                         bool enableNoIcm = false,
                                         bool enableTelemetry5Hz = false,
                                         uint8_t mautoUpBtn = CIM_WBTN_OFF,
                                         uint8_t mautoDnBtn = CIM_WBTN_OFF,
                                         uint8_t mautoMuteMode = CIM_MAUTO_MUTE_MGATE_AUTO,
                                         uint8_t tcmDriveBtnMode = CIM_TCM_BTN_OFF,
                                         bool enableDriveChime = true) {
  if (!inApp179k || inLen != CIM_APP_FLASH_SIZE_BYTES) {
    outErr = L"Invalid CIM application size (expected 179,712 B @ 0x0D0000..0x0FBDFF).";
    return false;
  }

  // Stage A (Pre-Patch Baseline CRC + Bootloader Whitelist Proof on Unmodified Input):
  {
    char stageAErr[160]{};
    if (!boot_guard::verifyNoBootloaderOverlap(boot_guard::GUNK_GUARD_ECU_CIM,
                                               CIM_APP_FLASH_BASE_ADDR,
                                               CIM_APP_FLASH_SIZE_BYTES,
                                               boot_guard::GUNK_GUARD_MODE_APP_PATCH,
                                               stageAErr, sizeof(stageAErr)) ||
        !boot_guard::verifyStageAStockBaseline(boot_guard::GUNK_GUARD_ECU_CIM,
                                               inApp179k, inLen,
                                               stageAErr, sizeof(stageAErr))) {
      outErr.assign(stageAErr, stageAErr + strlen(stageAErr));
      return false;
    }
  }

  std::vector<uint8_t> clean(inApp179k, inApp179k + CIM_APP_FLASH_SIZE_BYTES);
  // Revert any previously installed v2.3/v2.4/v2.4.5/v2.4.6 Gunk hunks & caves back to canonical stock before CRC32 check
  if (memcmp(clean.data() + 0x10578U, g_cim_hunk_0_mod, 11U) == 0)
    memcpy(clean.data() + 0x10578U, g_cim_hunk_0_stock, 11U);
  if (memcmp(clean.data() + 0x10A02U, g_cim_hunk_1_mod, 7U) == 0)
    memcpy(clean.data() + 0x10A02U, g_cim_hunk_1_stock, 7U);
  if (memcmp(clean.data() + 0x10088U, kPatchHunkColdBoot_0E0088, 5U) == 0)
    memcpy(clean.data() + 0x10088U, kStockHunkColdBoot_0E0088, 5U);
  if (memcmp(clean.data() + 0x13676U, kPatchHunkSolenoid_0E3676, 9U) == 0 ||
      memcmp(clean.data() + 0x13676U, kLegacyPatchHunkSolenoid_0E3676, 9U) == 0)
    memcpy(clean.data() + 0x13676U, kStockHunkSolenoid_0E3676, 9U);
  if (memcmp(clean.data() + 0x0CAE6U, kPatchHunkDtcGate_0DCAE6, 5U) == 0)
    memcpy(clean.data() + 0x0CAE6U, kStockHunkDtcGate_0DCAE6, 5U);
  if (memcmp(clean.data() + 0x130E1U, kPatchHunkMautoLeft_0E30E1, 6U) == 0)
    memcpy(clean.data() + 0x130E1U, kStockHunkMautoLeft_0E30E1, 6U);
  if (memcmp(clean.data() + 0x189E9U, kPatchHunkMautoSid_0E89E9, 4U) == 0)
    memcpy(clean.data() + 0x189E9U, kStockHunkMautoSid_0E89E9, 4U);
  if (memcmp(clean.data() + 0x17F74U, kPatchHunkComfort_0E7F74, 5U) == 0 ||
      memcmp(clean.data() + 0x17F74U, kPatchHunkNoIcmOnly_0E7F74, 5U) == 0)
    memcpy(clean.data() + 0x17F74U, kStockHunkComfort_0E7F74, 5U);
  if (memcmp(clean.data() + 0x1CA8DU, kPatchHunk5IskIde_0ECA8D, 5U) == 0)
    memcpy(clean.data() + 0x1CA8DU, kStockHunk5IskIde_0ECA8D, 5U);
  if (memcmp(clean.data() + 0x1C452U, kPatchHunk5Isk_0EC452, 15U) == 0 ||
      memcmp(clean.data() + 0x1C452U, kLegacyPatchHunk5Isk_0EC452, 15U) == 0)
    memcpy(clean.data() + 0x1C452U, kStockHunk5Isk_0EC452, 15U);
  if (memcmp(clean.data() + 0x01221U, kPatchHunk1aPtr_0D1221, 6U) == 0 ||
      memcmp(clean.data() + 0x01221U, kPrevPatchHunk1aPtr_0D1221, 6U) == 0 ||
      memcmp(clean.data() + 0x01221U, kLegacyPatchHunk1aPtr_0D1221, 6U) == 0)
    memcpy(clean.data() + 0x01221U, kStockHunk1aPtr_0D1221, 6U);
  if (memcmp(clean.data() + 0x0127BU, kPatchHunk3bPtr_0D127B, 6U) == 0 ||
      memcmp(clean.data() + 0x0127BU, kPrevPatchHunk3bPtr_0D127B, 6U) == 0 ||
      memcmp(clean.data() + 0x0127BU, kLegacyPatchHunk3bPtr_0D127B, 6U) == 0)
    memcpy(clean.data() + 0x0127BU, kStockHunk3bPtr_0D127B, 6U);
  memset(clean.data() + kCimCaveTotalSpanOff, 0xFF, kCimCaveTotalSpanEnd - kCimCaveTotalSpanOff);

  uint16_t stockCrcs[3] = {};
  (void)cim_fw_update_3bank_crc(clean.data(), clean.size(), stockCrcs);
  const uint32_t baseCrc32 = cim_nvm_crc32_ieee(clean.data(), clean.size());
  if (baseCrc32 != CIM_STOCK_APP_CRC32) {
    outErr = L"Fail-Closed Signature Mismatch: Loaded file is NOT a genuine CIM 12842079AA image!";
    return false;
  }

  // Verify 100% of target stock hunk sites match expected unmodified bytes
  if (memcmp(clean.data() + 0x10578U, g_cim_hunk_0_stock, 11U) != 0 ||
      memcmp(clean.data() + 0x10A02U, g_cim_hunk_1_stock, 7U) != 0 ||
      memcmp(clean.data() + 0x10088U, kStockHunkColdBoot_0E0088, 5U) != 0 ||
      memcmp(clean.data() + 0x13676U, kStockHunkSolenoid_0E3676, 9U) != 0 ||
      memcmp(clean.data() + 0x0CAE6U, kStockHunkDtcGate_0DCAE6, 5U) != 0 ||
      memcmp(clean.data() + 0x130E1U, kStockHunkMautoLeft_0E30E1, 6U) != 0 ||
      memcmp(clean.data() + 0x189E9U, kStockHunkMautoSid_0E89E9, 4U) != 0 ||
      memcmp(clean.data() + 0x17F74U, kStockHunkComfort_0E7F74, 5U) != 0 ||
      memcmp(clean.data() + 0x1CA8DU, kStockHunk5IskIde_0ECA8D, 5U) != 0 ||
      memcmp(clean.data() + 0x1C452U, kStockHunk5Isk_0EC452, 15U) != 0 ||
      memcmp(clean.data() + 0x01221U, kStockHunk1aPtr_0D1221, 6U) != 0 ||
      memcmp(clean.data() + 0x0127BU, kStockHunk3bPtr_0D127B, 6U) != 0) {
    outErr = L"Fail-Closed Hunk Verification Failed: Unexpected bytes at patch target addresses.";
    return false;
  }

  if (enableScl) {
    memcpy(clean.data() + 0x10578U, g_cim_hunk_0_mod, 11U);
    memcpy(clean.data() + 0x10A02U, g_cim_hunk_1_mod, 7U);
    memcpy(clean.data() + kCimCaveColdBootOff, kCaveUnpluggedSclColdBoot, sizeof(kCaveUnpluggedSclColdBoot));
    memcpy(clean.data() + kCimCaveSolenoidOff, kCaveUnpluggedSclSolenoid, sizeof(kCaveUnpluggedSclSolenoid));
    memcpy(clean.data() + 0x10088U, kPatchHunkColdBoot_0E0088, 5U);
    memcpy(clean.data() + 0x13676U, kPatchHunkSolenoid_0E3676, 9U);
  }

  const bool anyMauto = (mautoUpBtn != CIM_WBTN_OFF || mautoDnBtn != CIM_WBTN_OFF);
  const bool installOptEngine = enableScl || enableComfort || enable5Isk || enableNoIcm ||
                                enableTelemetry5Hz || anyMauto || (tcmDriveBtnMode != CIM_TCM_BTN_OFF);

  if (enableScl || installOptEngine) {
    uint8_t allowMask14[14]{};
    buildCimDtcAllowMask14(enableScl, enableNoIcm, allowMask14);
    memcpy(clean.data() + kCimCaveDtcMaskOff, allowMask14, 14U);
    memcpy(clean.data() + kCimCaveDtcFilterOff, kCaveDtcAllowFilter, sizeof(kCaveDtcAllowFilter));
    memcpy(clean.data() + 0x0CAE6U, kPatchHunkDtcGate_0DCAE6, 5U);
  }

  if (installOptEngine) {
    GunkModOptionBlock opt = makeDefaultCimOptionBlock(
        enableComfort, comfortFlashes, tapMode, oppCancel, true,
        mautoUpBtn, mautoDnBtn, mautoMuteMode, enableNoIcm, enableTelemetry5Hz,
        tcmDriveBtnMode, enableDriveChime, enableScl);
    GunkCarRegistry seedReg{};
    seedReg.platformEra          = 0x21U; // Era B (2), 9440 (1) default until auto-synced to live VIN
    seedReg.gunkedMask16         = kGunkRegBitCim;
    seedReg.moduleRevAndOpts[0]  = encodeModuleRevAndOpts(3U, &opt);
    seedReg.syncSeq16            = 1U;
    seedReg.flags16              = 0x0006U; // PushStart + Fob4thStart active
    finalizeGunkCarRegistry(seedReg, nullptr);

    memcpy(clean.data() + kCimCaveOptBlockOff, &opt, sizeof(opt));
    memcpy(clean.data() + kCimCaveRegF8SeedOff, &seedReg, sizeof(seedReg));
    memcpy(clean.data() + kCimCaveOptInitOff, kCaveBootOptInit, sizeof(kCaveBootOptInit));
    memcpy(clean.data() + kCimCaveComfortOff, kCaveComfortBlinker, sizeof(kCaveComfortBlinker));
    memcpy(clean.data() + kCimCave1aF7Off, kCave1aF7Handler, sizeof(kCave1aF7Handler));
    memcpy(clean.data() + kCimCave1aF8Off, kCave1aF8Handler, sizeof(kCave1aF8Handler));
    memcpy(clean.data() + kCimCave1aF9Off, kCave1aF9Handler, sizeof(kCave1aF9Handler));
    memcpy(clean.data() + kCimCave3bF7Off, kCave3bF7Handler, sizeof(kCave3bF7Handler));
    memcpy(clean.data() + kCimCave3bF8Off, kCave3bF8Handler, sizeof(kCave3bF8Handler));
    memcpy(clean.data() + kCimCave3bF9Off, kCave3bF9Handler, sizeof(kCave3bF9Handler));
    memcpy(clean.data() + kCimCave1aFaOff, kCave1aFaHandler, sizeof(kCave1aFaHandler));
    memcpy(clean.data() + kCimCave3bFaOff, kCave3bFaHandler, sizeof(kCave3bFaHandler));
    memcpy(clean.data() + kCimCave1aFbOff, kCave1aFbHandler, sizeof(kCave1aFbHandler));
    memcpy(clean.data() + kCimCave3bFbOff, kCave3bFbHandler, sizeof(kCave3bFbHandler));
    memcpy(clean.data() + kCimCaveDataFlashOff, kCaveM16cDataFlashF8, sizeof(kCaveM16cDataFlashF8));
    memcpy(clean.data() + kCimCaveCrankSeqOff, kCaveCimCrankSequencer, sizeof(kCaveCimCrankSequencer));

    // Relocate stock 49-entry $1A table (882 B @ 0x0D0A14) + DIDs 0xF7..0xFB -> 0x0F1020 (54 entries)
    memcpy(clean.data() + kCimCave1aTblOff, clean.data() + 0x00A14U, 49U * 18U);
    memcpy(clean.data() + kCimCave1aTblOff + 49U * 18U, kCaveDid1aF7Entry18, 18U);
    memcpy(clean.data() + kCimCave1aTblOff + 50U * 18U, kCaveDid1aF8Entry18, 18U);
    memcpy(clean.data() + kCimCave1aTblOff + 51U * 18U, kCaveDid1aF9Entry18, 18U);
    memcpy(clean.data() + kCimCave1aTblOff + 52U * 18U, kCaveDid1aFaEntry18, 18U);
    memcpy(clean.data() + kCimCave1aTblOff + 53U * 18U, kCaveDid1aFbEntry18, 18U);
    memcpy(clean.data() + 0x01221U, kPatchHunk1aPtr_0D1221, 6U);

    // Relocate stock 42-entry $3B table (756 B @ 0x0D0DCE) + $27-gated DIDs 0xF7..0xFB -> 0x0F13F0 (47 entries)
    memcpy(clean.data() + kCimCave3bTblOff, clean.data() + 0x00DCEU, 42U * 18U);
    memcpy(clean.data() + kCimCave3bTblOff + 42U * 18U, kCaveDid3bF7Entry18, 18U);
    memcpy(clean.data() + kCimCave3bTblOff + 43U * 18U, kCaveDid3bF8Entry18, 18U);
    memcpy(clean.data() + kCimCave3bTblOff + 44U * 18U, kCaveDid3bF9Entry18, 18U);
    memcpy(clean.data() + kCimCave3bTblOff + 45U * 18U, kCaveDid3bFaEntry18, 18U);
    memcpy(clean.data() + kCimCave3bTblOff + 46U * 18U, kCaveDid3bFbEntry18, 18U);
    memcpy(clean.data() + 0x0127BU, kPatchHunk3bPtr_0D127B, 6U);

    // Install No-ICM / Sleep-Safe Telemetry cave + chain into 0x0F0F00 TCM Held-Level Sport/Winter Drive Mode cave
    clean[kCimCaveTelemFlagOff] = opt.param3;
    memcpy(clean.data() + kCimCaveNoIcmTelemOff, kCaveNoIcmTelemetry, sizeof(kCaveNoIcmTelemetry));
    memcpy(clean.data() + kCimCaveTcmDriveOff, kCaveTcmDriveMode, sizeof(kCaveTcmDriveMode));
    const uint8_t telemToDriveChain[8] = {0xFCU, 0x00U, 0x0FU, 0x0FU, 0x04U, 0x04U, 0x04U, 0x04U};
    memcpy(clean.data() + kCimCaveNoIcmTelemOff + 124U, telemToDriveChain, 8U);

    // Chain tail of kCaveComfortBlinker (after POPM R0,R1,A0,A1 @ +219..+220) into 0x0F0D30
    const uint8_t tailChain[6] = {0xFCU, 0x30U, 0x0DU, 0x0FU, 0x04U, 0x04U};
    memcpy(clean.data() + kCimCaveComfortOff + 221U, tailChain, 6U);
    memcpy(clean.data() + 0x17F74U, kPatchHunkComfort_0E7F74, 5U);

    // Install Pickable Steering-Wheel MAUTO Sentronic Shifter caves (dormant when param4==param5==0, <1s live via $3B F7)
    memcpy(clean.data() + kCimCaveMautoShiftOff, kCaveMautoWheelShifter, sizeof(kCaveMautoWheelShifter));
    memcpy(clean.data() + kCimCaveMautoSidOff, kCaveMautoRightSidMute, sizeof(kCaveMautoRightSidMute));
    memcpy(clean.data() + 0x130E1U, kPatchHunkMautoLeft_0E30E1, 6U);
    memcpy(clean.data() + 0x189E9U, kPatchHunkMautoSid_0E89E9, 4U);
  }

  if (enable5Isk) {
    Cim5IskSlot slots[4];
    initEmptyCim5IskSlots(slots);
    if (customSlots4) {
      memcpy(slots, customSlots4, sizeof(slots));
    }
    memcpy(clean.data() + kCimCave5IskSlotsOff, slots, sizeof(slots));
    memcpy(clean.data() + kCimCave5IskIdeMatchOff, kCave5IskIdeMatch, sizeof(kCave5IskIdeMatch));
    memcpy(clean.data() + kCimCave5IskOff, kCave5IskTrampoline, sizeof(kCave5IskTrampoline));
    memcpy(clean.data() + 0x1CA8DU, kPatchHunk5IskIde_0ECA8D, 5U);
    memcpy(clean.data() + 0x1C452U, kPatchHunk5Isk_0EC452, 15U);
  }

  uint16_t crcsBe[3] = {};
  if (!cim_fw_update_3bank_crc(clean.data(), clean.size(), crcsBe)) {
    outErr = L"Failed computing 3-bank CIM_3BANK_MCRF4XX checksums.";
    return false;
  }
  uint16_t chkStored[3] = {}, chkCalc[3] = {};
  if (!cim_fw_verify_3bank_crc(clean.data(), clean.size(), chkStored, chkCalc)) {
    outErr = L"Internal 3-bank MCRF4XX self-verification failed.";
    return false;
  }
  // Stage B (Independent Read-Only Post-Patch RAM Re-Verification):
  {
    uint8_t sha[32]{};
    uint32_t wireCrc = 0U;
    char stageBErr[160]{};
    if (!boot_guard::verifyStageBPatchedRam(boot_guard::GUNK_GUARD_ECU_CIM,
                                            inApp179k, inLen,
                                            clean.data(), clean.size(),
                                            sha, &wireCrc,
                                            stageBErr, sizeof(stageBErr))) {
      outErr.assign(stageBErr, stageBErr + strlen(stageBErr));
      return false;
    }
  }

  if (outBankCrcsBe) {
    memcpy(outBankCrcsBe, crcsBe, sizeof(crcsBe));
  }
  out179k = std::move(clean);
  return true;
}

// Backwards-compatible overload converting legacy customIsk4x6[4][6] to Cim5IskSlot[4]
inline bool buildPatchedCim12842079(const uint8_t *inApp179k,
                                    size_t inLen,
                                    bool enableScl,
                                    bool enableComfort,
                                    uint8_t comfortFlashes,
                                    uint8_t tapMode,
                                    bool oppCancel,
                                    bool enable5Isk,
                                    const uint8_t customIsk4x6[4][6],
                                    std::vector<uint8_t> &out179k,
                                    uint16_t outBankCrcsBe[3],
                                    std::wstring &outErr,
                                    bool enableNoIcm = false,
                                    bool enableTelemetry5Hz = false,
                                    uint8_t mautoUpBtn = CIM_WBTN_OFF,
                                    uint8_t mautoDnBtn = CIM_WBTN_OFF,
                                    uint8_t mautoMuteMode = CIM_MAUTO_MUTE_MGATE_AUTO,
                                    uint8_t tcmDriveBtnMode = CIM_TCM_BTN_OFF,
                                    bool enableDriveChime = true) {
  Cim5IskSlot slots[4];
  initEmptyCim5IskSlots(slots);
  if (customIsk4x6) {
    for (int i = 0; i < 4; ++i) {
      memcpy(slots[i].isk, customIsk4x6[i], 6U);
    }
  }
  return buildPatchedCim12842079Slots(inApp179k, inLen,
                                      enableScl, enableComfort, comfortFlashes, tapMode, oppCancel,
                                      enable5Isk, slots, out179k, outBankCrcsBe, outErr,
                                      enableNoIcm, enableTelemetry5Hz,
                                      mautoUpBtn, mautoDnBtn, mautoMuteMode,
                                      tcmDriveBtnMode, enableDriveChime);
}

// Canonical 1-Pass Default Gunk CIM Builder shared byte-identically by GunkDongleStudio & GunkDiag Handheld:
//   - Unplugged-SCL Delete: ON by default (1st-insert unlock, zero post-flash setup)
//   - Comfort Blinkers: 3x ON by default
//   - 5-ISK Multi-Car Key Engine: ON by default (4 x 10 B IDE+ISK slots ready via $3B F8/F9)
//   - MAUTO / Sport-Winter / No-ICM: Dormant OFF by default (<1s configurable via Extra Factory Gunk -> CIM)
inline bool buildDefaultGunkCim12842079(const uint8_t *inApp179k,
                                        size_t inLen,
                                        std::vector<uint8_t> &out179k,
                                        uint16_t outBankCrcsBe[3],
                                        std::wstring &outErr,
                                        const Cim5IskSlot customSlots4[4] = nullptr) {
  return buildPatchedCim12842079Slots(inApp179k, inLen,
                                      /*enableScl=*/true,
                                      /*enableComfort=*/true,
                                      /*comfortFlashes=*/3U,
                                      /*tapMode=*/0U,
                                      /*oppCancel=*/true,
                                      /*enable5Isk=*/true,
                                      customSlots4,
                                      out179k,
                                      outBankCrcsBe,
                                      outErr,
                                      /*enableNoIcm=*/false,
                                      /*enableTelemetry5Hz=*/false,
                                      /*mautoUpBtn=*/CIM_WBTN_OFF,
                                      /*mautoDnBtn=*/CIM_WBTN_OFF,
                                      /*mautoMuteMode=*/CIM_MAUTO_MUTE_MGATE_AUTO,
                                      /*tcmDriveBtnMode=*/CIM_TCM_BTN_OFF,
                                      /*enableDriveChime=*/true);
}

// =============================================================================
// Multi-Era (2003-2011 9440 & 2006-2010 9460 BLS) M16C 03_CIM Patcher & Verifier
//   Covers all 5 disassembled CIM calibrations:
//     - Era A: 12805099AD (2003-04, CRC32 0xE9ACF564), 12804200AA (2004, CRC32 0x1B82EA70),
//              12805566AB (2005, CRC32 0x1859FE27)
//     - Era B: 12842079AA (2006-09 9440 & early 9460, CRC32 0x9EDE969F)
//     - Era C: 12821667BA (2010-11 9440 & late 9460 BLS, CRC32 0xFC4F9578)
// =============================================================================
struct CimMultiEraProfile {
  uint32_t    cal_pn;
  const char *alpha;
  uint8_t     era;          // 1 = Era A (03-05), 2 = Era B (06-09), 3 = Era C (10-11/BLS)
  uint32_t    stock_crc32;
  uint32_t    ptr1a_off;
  uint32_t    tbl1a_off;
  uint16_t    tbl1a_cnt;
  uint32_t    ptr3b_off;
  uint32_t    tbl3b_off;
  uint16_t    tbl3b_cnt;
  uint32_t    alloc_va;
  uint32_t    epi_va;
  uint32_t    sec_va;
  uint32_t    val1a_va;
  uint32_t    val3b_va;
  uint16_t    tx_sram;
  uint16_t    rx_sram;
  uint32_t    scl_hunk_off;
};

static constexpr CimMultiEraProfile kCimMultiEraProfiles[5] = {
  {12805099UL, "AD", 1U, 0xE9ACF564UL, 0x0110FUL, 0x0096EUL, 46U, 0x01169UL, 0x00CF2UL, 39U,
   0x0D75B2UL, 0x0D7976UL, 0x0D7362UL, 0x0D70ADUL, 0x0D70B5UL, 0x090CU, 0x08E2U, 0x0FBE7UL},
  {12804200UL, "AA", 1U, 0x1B82EA70UL, 0x0110FUL, 0x0096EUL, 46U, 0x01169UL, 0x00CF2UL, 39U,
   0x0D75B2UL, 0x0D7976UL, 0x0D7362UL, 0x0D70ADUL, 0x0D70B5UL, 0x090CU, 0x08E2U, 0x0F90AUL},
  {12805566UL, "AB", 1U, 0x1859FE27UL, 0x0110FUL, 0x0096EUL, 46U, 0x01169UL, 0x00CF2UL, 39U,
   0x0D754EUL, 0x0D7912UL, 0x0D72FEUL, 0x0D7049UL, 0x0D7051UL, 0x0911U, 0x08E7U, 0x0FB74UL},
  {12842079UL, "AA", 2U, 0x9EDE969FUL, 0x01221UL, 0x00A14UL, 49U, 0x0127BUL, 0x00DCEUL, 42U,
   0x0D7CE4UL, 0x0D80DAUL, 0x0D7A94UL, 0x0D77DFUL, 0x0D77E7UL, 0x0963U, 0x0939U, 0x10A02UL},
  {12821667UL, "BA", 3U, 0xFC4F9578UL, 0x012ACUL, 0x00A9FUL, 49U, 0x01306UL, 0x00E59UL, 42U,
   0x0D8203UL, 0x0D85F9UL, 0x0D7FB3UL, 0x0D7CFEUL, 0x0D7D06UL, 0x09A5U, 0x097BU, 0x10B58UL},
};

inline const CimMultiEraProfile *identifyCimMultiEraApp179k(const uint8_t *inApp179k, size_t inLen) {
  if (!inApp179k || inLen != CIM_APP_FLASH_SIZE_BYTES) return nullptr;
  const uint32_t rawCrc = cim_nvm_crc32_ieee(inApp179k, inLen);
  for (const auto &p : kCimMultiEraProfiles) {
    if (rawCrc == p.stock_crc32) return &p;
  }
  // Check if previously Gunk-patched Era A or Era C (caves >= 0x0F0800) or Era B (12842079AA)
  for (const auto &p : kCimMultiEraProfiles) {
    std::vector<uint8_t> tmp(inApp179k, inApp179k + CIM_APP_FLASH_SIZE_BYTES);
    if (p.cal_pn == 12842079UL) {
      std::vector<uint8_t> dummy;
      std::wstring werr;
      if (buildDefaultGunkCim12842079(inApp179k, inLen, dummy, nullptr, werr)) return &p;
      continue;
    }
    const uint32_t va1a = 0x0D0000UL + p.tbl1a_off;
    const uint32_t va3b = 0x0D0000UL + p.tbl3b_off;
    uint8_t st1a[6], st3b[6];
    st1a[0] = (uint8_t)(va1a & 0xFFU); st1a[1] = (uint8_t)((va1a >> 8) & 0xFFU);
    st1a[2] = (uint8_t)((va1a >> 16) & 0xFFU); st1a[3] = 0U;
    st1a[4] = (uint8_t)(p.tbl1a_cnt & 0xFFU); st1a[5] = (uint8_t)(p.tbl1a_cnt >> 8);
    st3b[0] = (uint8_t)(va3b & 0xFFU); st3b[1] = (uint8_t)((va3b >> 8) & 0xFFU);
    st3b[2] = (uint8_t)((va3b >> 16) & 0xFFU); st3b[3] = 0U;
    st3b[4] = (uint8_t)(p.tbl3b_cnt & 0xFFU); st3b[5] = (uint8_t)(p.tbl3b_cnt >> 8);
    memcpy(tmp.data() + p.ptr1a_off, st1a, 6U);
    memcpy(tmp.data() + p.ptr3b_off, st3b, 6U);
    if (memcmp(tmp.data() + p.scl_hunk_off, g_cim_hunk_1_mod, 7U) == 0) {
      memcpy(tmp.data() + p.scl_hunk_off, g_cim_hunk_1_stock, 7U);
    }
    memset(tmp.data() + 0x20800U, 0xFF, 0x21800U - 0x20800U);
    (void)cim_fw_update_3bank_crc(tmp.data(), tmp.size(), nullptr);
    if (cim_nvm_crc32_ieee(tmp.data(), tmp.size()) == p.stock_crc32) return &p;
  }
  return nullptr;
}

// Builds Stock or Gunk-Enhanced 179,712 B image for ANY of the 5 verified 2003-2011 / 9460 CIM eras!
inline bool buildMultiEraGunkCim179k(const uint8_t *inApp179k,
                                     size_t inLen,
                                     bool restoreStock,
                                     const GunkModOptionBlock *optOverride,
                                     const Cim5IskSlot customSlots4[4],
                                     std::vector<uint8_t> &out179k,
                                     uint32_t *outDetectedPn,
                                     uint8_t *outDetectedEra,
                                     uint16_t outBankCrcsBe[3],
                                     std::wstring &outErr) {
  const CimMultiEraProfile *prof = identifyCimMultiEraApp179k(inApp179k, inLen);
  if (!prof) {
    outErr = L"Fail-Closed CIM Signature Mismatch: Unrecognized M16C CIM calibration.";
    return false;
  }
  if (outDetectedPn)  *outDetectedPn  = prof->cal_pn;
  if (outDetectedEra) *outDetectedEra = prof->era;

  if (prof->cal_pn == 12842079UL) {
    if (restoreStock) {
      return buildPatchedCim12842079Slots(inApp179k, inLen,
                                          false, false, 3U, 0U, true, false, nullptr,
                                          out179k, outBankCrcsBe, outErr);
    }
    if (optOverride) {
      const bool enScl = isCimUnpluggedSclEnabled(*optOverride);
      const bool enCom = (optOverride->flags & kCimOptFlagComfort) != 0U;
      return buildPatchedCim12842079Slots(inApp179k, inLen,
                                          enScl, enCom,
                                          optOverride->param0 ? optOverride->param0 : 3U,
                                          optOverride->param2,
                                          (optOverride->flags & kCimOptFlagOppCancel) != 0U,
                                          true, customSlots4, out179k, outBankCrcsBe, outErr,
                                          (optOverride->param3 & kCimOptP3NoIcm) != 0U,
                                          (optOverride->param3 & kCimOptP3Telem5Hz) != 0U,
                                          optOverride->param4, optOverride->param5,
                                          optOverride->param6, optOverride->param7,
                                          (optOverride->param3 & kCimOptP3DriveChime) != 0U);
    }
    return buildDefaultGunkCim12842079(inApp179k, inLen, out179k, outBankCrcsBe, outErr, customSlots4);
  }

  // Normalize Era A (12805099AD/12804200AA/12805566AB) or Era C (12821667BA) back to verified stock baseline first
  std::vector<uint8_t> clean(inApp179k, inApp179k + CIM_APP_FLASH_SIZE_BYTES);
  const uint32_t va1a = 0x0D0000UL + prof->tbl1a_off;
  const uint32_t va3b = 0x0D0000UL + prof->tbl3b_off;
  auto putPtr6 = [](uint8_t *dst, uint32_t va, uint16_t cnt) {
    dst[0] = (uint8_t)(va & 0xFFU); dst[1] = (uint8_t)((va >> 8) & 0xFFU);
    dst[2] = (uint8_t)((va >> 16) & 0xFFU); dst[3] = 0U;
    dst[4] = (uint8_t)(cnt & 0xFFU); dst[5] = (uint8_t)(cnt >> 8);
  };
  putPtr6(clean.data() + prof->ptr1a_off, va1a, prof->tbl1a_cnt);
  putPtr6(clean.data() + prof->ptr3b_off, va3b, prof->tbl3b_cnt);
  if (memcmp(clean.data() + prof->scl_hunk_off, g_cim_hunk_1_mod, 7U) == 0) {
    memcpy(clean.data() + prof->scl_hunk_off, g_cim_hunk_1_stock, 7U);
  }
  memset(clean.data() + 0x20800U, 0xFF, 0x21800U - 0x20800U);
  uint16_t stockCrcs[3]{};
  (void)cim_fw_update_3bank_crc(clean.data(), clean.size(), stockCrcs);
  if (cim_nvm_crc32_ieee(clean.data(), clean.size()) != prof->stock_crc32) {
    outErr = L"Fail-Closed Stock CRC32 Verification Failed on Era A/C CIM image!";
    return false;
  }
  if (restoreStock) {
    if (outBankCrcsBe) memcpy(outBankCrcsBe, stockCrcs, sizeof(stockCrcs));
    out179k = std::move(clean);
    return true;
  }

  // Verify pure-0xFF cave 0x0F0800..0x0F17FF (file 0x20800..0x217FF)
  for (size_t off = 0x20800U; off < 0x21800U; ++off) {
    if (clean[off] != 0xFFU) {
      outErr = L"Fail-Closed Cave Check: 0x0F0800..0x0F17FF is not clean 0xFF!";
      return false;
    }
  }

  GunkModOptionBlock opt = optOverride ? *optOverride : makeDefaultCimOptionBlock();
  if (isCimUnpluggedSclEnabled(opt) &&
      memcmp(clean.data() + prof->scl_hunk_off, g_cim_hunk_1_stock, 7U) == 0) {
    memcpy(clean.data() + prof->scl_hunk_off, g_cim_hunk_1_mod, 7U);
  }

  GunkCarRegistry seedReg{};
  seedReg.platformEra         = static_cast<uint8_t>((prof->era << 4U) | 1U);
  seedReg.gunkedMask16        = kGunkRegBitCim;
  seedReg.moduleRevAndOpts[0] = encodeModuleRevAndOpts(3U, &opt);
  seedReg.syncSeq16           = 1U;
  seedReg.flags16             = 0x0006U;
  finalizeGunkCarRegistry(seedReg, nullptr);

  Cim5IskSlot slots[4];
  initEmptyCim5IskSlots(slots);
  if (customSlots4) memcpy(slots, customSlots4, sizeof(slots));

  // Cave layout >= 0x0F0800 (file 0x20800):
  //   0x20800: OptBlock (16B), 0x20810: 5IskSlots (40B), 0x20840: SeedRegF8 (24B),
  //   0x20860: BootInit (88B), 0x208C0: DataFlashF8 (96B), 0x20920: CrankSeq (112B),
  //   0x209A0..0x20C20: Parameterized $1A/$3B handlers for F7, F8, F9, FA, FB,
  //   0x21020: Relocated $1A Table (+5 entries), 0x213F0: Relocated $3B Table (+5 entries).
  memcpy(clean.data() + 0x20800U, &opt, sizeof(opt));
  memcpy(clean.data() + 0x20810U, slots, sizeof(slots));
  memcpy(clean.data() + 0x20840U, &seedReg, sizeof(seedReg));
  memcpy(clean.data() + 0x208C0U, kCaveM16cDataFlashF8, sizeof(kCaveM16cDataFlashF8));
  memcpy(clean.data() + 0x20920U, kCaveCimCrankSequencer, sizeof(kCaveCimCrankSequencer));

  // Boot SRAM initializer @ 0x0F0860: seeds 0x1720 (16B), 0x1750 (40B), 0x1778 (24B) & marks 0x1730=0xA5
  const uint8_t bootInit88[88] = {
    0xECU, 0xCCU, 0xD9U, 0x04U, 0x74U, 0x90U, 0x00U, 0x08U, 0x0FU, 0x72U, 0x0CU, 0x20U, 0x17U, 0xB2U, 0x77U, 0x84U,
    0x10U, 0x00U, 0x6CU, 0xF1U, 0xD9U, 0x04U, 0x74U, 0x90U, 0x10U, 0x08U, 0x0FU, 0x72U, 0x0CU, 0x50U, 0x17U, 0xB2U,
    0x77U, 0x84U, 0x28U, 0x00U, 0x6CU, 0xF1U, 0xD9U, 0x04U, 0x74U, 0x90U, 0x40U, 0x08U, 0x0FU, 0x72U, 0x0CU, 0x78U,
    0x17U, 0xB2U, 0x77U, 0x84U, 0x18U, 0x00U, 0x6CU, 0xF1U, 0x74U, 0xCFU, 0x30U, 0x17U, 0xA5U, 0xEDU, 0x33U, 0xF3U,
    0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U,
    0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U, 0x04U
  };
  memcpy(clean.data() + 0x20860U, bootInit88, sizeof(bootInit88));

  auto emit1aHandler = [&](uint32_t off, uint16_t sramSrc, uint8_t payLen) {
    uint8_t h[45];
    memcpy(h, kCave1aF7Handler, sizeof(h));
    // JSR.A 0x0F0860 @ +10..+13
    h[11] = 0x60U; h[12] = 0x08U; h[13] = 0x0FU;
    // JSR.A prof->alloc_va @ +15..+18
    h[16] = (uint8_t)(prof->alloc_va & 0xFFU);
    h[17] = (uint8_t)((prof->alloc_va >> 8) & 0xFFU);
    h[18] = (uint8_t)((prof->alloc_va >> 16) & 0xFFU);
    // sramSrc @ +23..+24, prof->tx_sram @ +25..+26
    h[23] = (uint8_t)(sramSrc & 0xFFU); h[24] = (uint8_t)(sramSrc >> 8);
    h[25] = (uint8_t)(prof->tx_sram & 0xFFU); h[26] = (uint8_t)(prof->tx_sram >> 8);
    h[34] = payLen; h[39] = payLen;
    // JMP.A prof->epi_va @ +41..+44
    h[42] = (uint8_t)(prof->epi_va & 0xFFU);
    h[43] = (uint8_t)((prof->epi_va >> 8) & 0xFFU);
    h[44] = (uint8_t)((prof->epi_va >> 16) & 0xFFU);
    memcpy(clean.data() + off, h, sizeof(h));
  };

  auto emit3bHandler = [&](uint32_t off, uint16_t sramDst, uint8_t payLen, uint32_t optPostHookVa) {
    uint8_t h[69];
    memcpy(h, kCave3bF8Handler, sizeof(h));
    h[11] = 0x60U; h[12] = 0x08U; h[13] = 0x0FU;
    h[16] = (uint8_t)(prof->sec_va & 0xFFU);
    h[17] = (uint8_t)((prof->sec_va >> 8) & 0xFFU);
    h[18] = (uint8_t)((prof->sec_va >> 16) & 0xFFU);
    h[20] = (uint8_t)(prof->rx_sram & 0xFFU); h[21] = (uint8_t)(prof->rx_sram >> 8);
    h[27] = (uint8_t)(sramDst & 0xFFU); h[28] = (uint8_t)(sramDst >> 8);
    h[31] = payLen;
    h[34] = (uint8_t)(prof->tx_sram & 0xFFU); h[35] = (uint8_t)(prof->tx_sram >> 8);
    if (optPostHookVa != 0U) {
      h[49] = 0xFDU;
      h[50] = (uint8_t)(optPostHookVa & 0xFFU);
      h[51] = (uint8_t)((optPostHookVa >> 8) & 0xFFU);
      h[52] = (uint8_t)((optPostHookVa >> 16) & 0xFFU);
    } else {
      h[49] = 0x04U; h[50] = 0x04U; h[51] = 0x04U; h[52] = 0x04U;
    }
    h[58] = (uint8_t)(prof->alloc_va & 0xFFU);
    h[59] = (uint8_t)((prof->alloc_va >> 8) & 0xFFU);
    h[60] = (uint8_t)((prof->alloc_va >> 16) & 0xFFU);
    h[66] = (uint8_t)(prof->epi_va & 0xFFU);
    h[67] = (uint8_t)((prof->epi_va >> 8) & 0xFFU);
    h[68] = (uint8_t)((prof->epi_va >> 16) & 0xFFU);
    memcpy(clean.data() + off, h, sizeof(h));
  };

  emit1aHandler(0x209A0U, 0x1720U, 16U); // $1A F7
  emit1aHandler(0x209D0U, 0x1778U, 24U); // $1A F8
  emit1aHandler(0x20A00U, 0x1750U, 20U); // $1A F9
  emit1aHandler(0x20A30U, 0x1764U, 20U); // $1A FA
  emit1aHandler(0x20A60U, 0x1790U,  8U); // $1A FB

  emit3bHandler(0x20AA0U, 0x1720U, 16U, 0U);          // $3B F7
  emit3bHandler(0x20AE8U, 0x1778U, 24U, 0x0F08C0UL);  // $3B F8 -> Data Flash EW1 @ 0x0F08C0
  emit3bHandler(0x20B30U, 0x1750U, 20U, 0U);          // $3B F9
  emit3bHandler(0x20B78U, 0x1764U, 20U, 0U);          // $3B FA
  emit3bHandler(0x20BC0U, 0x1798U,  8U, 0x0F0920UL);  // $3B FB -> Crank/ISM Sequencer @ 0x0F0920

  auto makeDidRec18 = [](uint8_t did, uint32_t hVa, uint32_t vVa, bool isWrite, uint8_t pduLen, uint8_t out[18]) {
    memset(out, 0, 18U);
    out[0] = did;
    out[1] = (uint8_t)(hVa & 0xFFU); out[2] = (uint8_t)((hVa >> 8) & 0xFFU); out[3] = (uint8_t)((hVa >> 16) & 0xFFU);
    out[5] = (uint8_t)(vVa & 0xFFU); out[6] = (uint8_t)((vVa >> 8) & 0xFFU); out[7] = (uint8_t)((vVa >> 16) & 0xFFU);
    out[13] = isWrite ? 0x07U : 0x04U;
    out[14] = 0x02U;
    out[15] = pduLen;
    out[16] = pduLen;
    out[17] = 0x0FU;
  };

  memcpy(clean.data() + 0x21020U, clean.data() + prof->tbl1a_off, prof->tbl1a_cnt * 18U);
  const uint8_t  dids5[5]    = {0xF7U, 0xF8U, 0xF9U, 0xFAU, 0xFBU};
  const uint32_t h1aOffs[5]  = {0x209A0U, 0x209D0U, 0x20A00U, 0x20A30U, 0x20A60U};
  const uint32_t h3bOffs[5]  = {0x20AA0U, 0x20AE8U, 0x20B30U, 0x20B78U, 0x20BC0U};
  const uint8_t  wPduLens[5] = {0x12U, 0x1AU, 0x16U, 0x16U, 0x0AU};
  for (uint16_t i = 0; i < 5U; ++i) {
    uint8_t rec1a[18], rec3b[18];
    makeDidRec18(dids5[i], 0x0D0000UL + h1aOffs[i], prof->val1a_va, false, 0x02U, rec1a);
    makeDidRec18(dids5[i], 0x0D0000UL + h3bOffs[i], prof->val3b_va, true,  wPduLens[i], rec3b);
    memcpy(clean.data() + 0x21020U + (prof->tbl1a_cnt + i) * 18U, rec1a, 18U);
    memcpy(clean.data() + 0x213F0U + (prof->tbl3b_cnt + i) * 18U, rec3b, 18U);
  }
  memcpy(clean.data() + 0x213F0U, clean.data() + prof->tbl3b_off, prof->tbl3b_cnt * 18U);

  putPtr6(clean.data() + prof->ptr1a_off, 0x0F1020UL, static_cast<uint16_t>(prof->tbl1a_cnt + 5U));
  putPtr6(clean.data() + prof->ptr3b_off, 0x0F13F0UL, static_cast<uint16_t>(prof->tbl3b_cnt + 5U));

  uint16_t crcsBe[3]{};
  if (!cim_fw_update_3bank_crc(clean.data(), clean.size(), crcsBe)) {
    outErr = L"Failed computing 3-bank MCRF4XX CRCs on Multi-Era CIM.";
    return false;
  }
  uint16_t chkS[3]{}, chkC[3]{};
  if (!cim_fw_verify_3bank_crc(clean.data(), clean.size(), chkS, chkC)) {
    outErr = L"Internal 3-bank MCRF4XX verification failed on Multi-Era CIM.";
    return false;
  }
  if (outBankCrcsBe) memcpy(outBankCrcsBe, crcsBe, sizeof(crcsBe));
  out179k = std::move(clean);
  return true;
}

#if defined(GUNK_HAS_CIM_93LC66_CODEC_H)
// Decodes a 512 B (raw/XOR/word-swapped) or 544 B (raw512 + xor32) 93LC66A backup from another car
// and extracts its 48-bit Hitag2 ISK (rec_08[0..5], 0x134C..0x1351), VIN, and programmed key UIDs.
inline bool extractNativeIsk6From512Backup(const uint8_t *fileBytes,
                                           size_t fileLen,
                                           uint8_t outIsk6[6],
                                           char outVin[18],
                                           uint8_t outKeys[5][4],
                                           uint8_t &outKeyCount,
                                           std::wstring &outErr) {
  if (!fileBytes || (fileLen != 512U && fileLen != 544U)) {
    outErr = L"Expected a 512-byte (93LC66A .bin) or 544-byte (512B + 32B XOR) CIM backup.";
    return false;
  }
  uint8_t plain512[512]{};
  uint8_t scratch512[512]{};
  Cim93Lc66::Report rep{};
  bool decoded = false;

  if (fileLen == 544U) {
    cim_nvm_xor_apply_cyclic(fileBytes, fileBytes + 512U, plain512);
    cim_nvm_validation_t val{};
    cim_nvm_validate_unmasked(plain512, &val);
    if (val.valid_crc_copies >= 16U) {
      (void)Cim93Lc66::inspectAndDecode(plain512, plain512, scratch512, rep);
      decoded = true;
    }
  }
  if (!decoded) {
    if (!Cim93Lc66::inspectAndDecode(fileBytes, plain512, scratch512, rep) ||
        rep.validCrcs24 < 16U) {
      outErr = L"Could not verify >=16/24 MCRF4XX CRCs in 512B CIM backup (corrupt or non-CIM image).";
      return false;
    }
  }

  uint8_t rec08[35]{};
  uint8_t gotLen = 0U;
  if (!cim_nvm_read_record(plain512, CIM_NVM_REC_ID_08, rec08, sizeof(rec08), &gotLen) ||
      gotLen < 27U) {
    outErr = L"Failed reading Hitag2 Immobilizer Record 08 (0x134C) from 512B backup.";
    return false;
  }

  memcpy(outIsk6, &rec08[0], 6U);
  if (outKeys) memcpy(outKeys, &rec08[6], 20U);
  outKeyCount = (rec08[26] <= 5U) ? rec08[26] : rep.keyCount;
  if (outVin) {
    memcpy(outVin, rep.vin, 18U);
    outVin[17] = '\0';
  }
  bool allZero = true, allFf = true;
  for (int i = 0; i < 6; ++i) {
    if (outIsk6[i] != 0x00U) allZero = false;
    if (outIsk6[i] != 0xFFU) allFf   = false;
  }
  if (allZero || allFf) {
    outErr = L"Source 512B backup appears virgin/blank (48-bit ISK is all 0x00 or 0xFF).";
    return false;
  }
  return true;
}
#endif // GUNK_HAS_CIM_93LC66_CODEC_H

} // namespace cim_patches
} // namespace gd_studio
