/*
 * GunkDongleStudio(TM) v2.4.6 - Shared 16-Byte GunkModOptionBlock ($1A F7 / $3B F7)
 *                             + 4-Slot 5-ISK (32-bit IDE + 48-bit ISK) ($1A F8..F9 / $3B F8..F9)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace gd_studio {

static constexpr uint8_t kGunkOptMagic0    = 'G';   // 0x47
static constexpr uint8_t kGunkOptMagic1    = 'K';   // 0x4B
static constexpr uint8_t kGunkOptSchemaVer = 0x26U; // v2.4.6 (accepts 0x23..0x26)
static constexpr uint8_t kGunkOptDid       = 0xF7U; // 16 B GunkModOptionBlock @ CIM SRAM 0x1720..0x172F
static constexpr uint8_t kGunk5IskDidLo    = 0xF8U; // 20 B Cim5IskSlot[0..1] (Slots #2..#3) @ CIM SRAM 0x1750..0x1763
static constexpr uint8_t kGunk5IskDidHi    = 0xF9U; // 20 B Cim5IskSlot[2..3] (Slots #4..#5) @ CIM SRAM 0x1764..0x1777

static constexpr uint8_t kGunkModIdCim = 0x03U; // 03_CIM 12842079AA (M16C/6N4)
static constexpr uint8_t kGunkModIdUec = 0x04U; // 04_UEC 12783250BE (NEC 78K0)
static constexpr uint8_t kGunkModIdRec = 0x05U; // 05_REC 12772126AE (NEC 78K0)
static constexpr uint8_t kGunkModIdAcc = 0x16U; // 16_ACC 12758248CA (MC9S12DG128)

// CIM GunkModOptionBlock.flags bitmask (@ Flash 0x0F0094 / SRAM 0x1724):
static constexpr uint8_t kCimOptFlagComfort      = 0x01U;
static constexpr uint8_t kCimOptFlagOppCancel    = 0x02U;
static constexpr uint8_t kCimOptFlagHazardCancel = 0x04U;
static constexpr uint8_t kCimOptFlagMauto        = 0x08U;
static constexpr uint8_t kCimOptFlagTcmDrive     = 0x10U;
static constexpr uint8_t kCimOptFlagUnpluggedScl = 0x20U; // Default ON (1) when 03_CIM is Gunked!

// CIM GunkModOptionBlock.param3 bitmask (@ Flash 0x0F0098 / SRAM 0x1728):
static constexpr uint8_t kCimOptP3NoIcm             = 0x01U;
static constexpr uint8_t kCimOptP3Telem5Hz          = 0x02U;
static constexpr uint8_t kCimOptP3DriveChime        = 0x04U;
static constexpr uint8_t kCimOptP3HasUnpluggedSclBit = 0x08U;

// Unified 2003-2006 Saab 9-3 (9440) Steering-Wheel Button IDs for CIM MAUTO Sentronic Remap:
//   - 0x01..0x13: Left/Wheel Audio & Phone buttons (I-Bus 0x290 byte 3 @ CIM 0x0822 / 0x0D50)
//   - 0x80|nib  : Right-Pad SID buttons (I-Bus 0x290 byte 1 low nibble @ CIM 0x0820 / 0x0FAD)
enum GunkCimWheelBtnId : uint8_t {
  CIM_WBTN_OFF      = 0x00U,
  CIM_WBTN_VOL_DN   = 0x01U, // VOL-
  CIM_WBTN_VOL_UP   = 0x02U, // VOL+
  CIM_WBTN_SRC      = 0x03U, // SRC
  CIM_WBTN_SEEK_UP  = 0x04U, // SEEK>>
  CIM_WBTN_SEEK_DN  = 0x05U, // <<SEEK
  CIM_WBTN_NXT      = 0x06U, // NXT
  CIM_WBTN_PHONE    = 0x11U, // PHONE
  CIM_WBTN_VOICE    = 0x12U, // VOICE
  CIM_WBTN_MUTE     = 0x13U, // PLAY/MUTE
  CIM_WBTN_CLR      = 0x81U, // CLR      (0x290 b1 lo = 0x01)
  CIM_WBTN_SET      = 0x8AU, // SET      (0x290 b1 lo = 0x0A)
  CIM_WBTN_SID_DN   = 0x8BU, // SID_DOWN (0x290 b1 lo = 0x0B)
  CIM_WBTN_SID_UP   = 0x8DU, // SID_UP   (0x290 b1 lo = 0x0D)
};

enum GunkCimMautoMuteMode : uint8_t {
  CIM_MAUTO_MUTE_MGATE_AUTO = 0U, // Default: pass through on 0x290 in P/R/N/D; mute & shift in M-gate
  CIM_MAUTO_MUTE_ALWAYS     = 1U, // Full-Time No-Radio: always mute mapped wheel buttons on 0x290; shift in M-gate
};

// v2.4.6 PyGhidra-verified CIM -> AW55 TCM (55560822AA @ 0x012950..0x0129EC & 0x019276..0x019330)
// Held-Level Sport & Winter P-Bus 0x380 Drive Mode Selector:
//   - Sport Mode  : 0x380 byte 1 (CIM 0x0690) bit 2 (0x04) + byte 5 bit 0 (0x01) -> TCM r4[0x28] -> @(0x84,gbr)
//   - Winter Mode : 0x380 byte 1 (CIM 0x0690) bits 1..0 (0x02) + byte 5 bit 0 (0x01) -> TCM r4[0x27]
enum GunkCimTcmDriveBtnMode : uint8_t {
  CIM_TCM_BTN_OFF                   = 0U, // OFF (Stock)
  CIM_TCM_BTN_FOG_2X_SPORT          = 1U, // Front Fog 2x = Sport
  CIM_TCM_BTN_FOG_2X_SPORT_3X_WINT  = 2U, // Front Fog 2x = Sport, 3x = Winter
  CIM_TCM_BTN_CRUISE_SPORT_WINTER   = 3U, // Cruise Toggle = Sport / Winter
};

// 3-Mode Per-Circuit Bulb Type for 04_UEC & 05_REC:
enum GunkBulbDiagMode : uint8_t {
  GUNK_BULB_HALOGEN_STOCK = 0U, // Stock cold-strobe + stock warm open-load check
  GUNK_BULB_SMART_LED     = 1U, // Cold-Strobe OFF + ~75 mA Warm Bulb-Out Check ON
  GUNK_BULB_FULL_LED      = 2U, // All Open-Load Checks & 0x370/0x380 Bulb-Out Bits OFF
};

// Regulated Lamp Voltage Scaling Mode (2006 vs 2008-2011 12.6V Bulb-Saver):
enum GunkVoltageRegMode : uint8_t {
  GUNK_VREG_BULB_SAVER_12V6 = 0U, // 9.5-12.6 V Daytime DRL / 12.2-12.8 V Night RMS floor
  GUNK_VREG_NIGHT_13V4      = 1U, // 12.2-13.4 V RMS High-Output Night Halogen floor
  GUNK_VREG_DC_100_LOCK     = 2U, // 100% DC Lock (Xenon HID / LED anti-chopper mode)
};

struct GunkWheelBtnChoice {
  uint8_t        id;
  const wchar_t *label;
  const char    *asciiLabel;
  const char    *plainLabel;
};

static constexpr GunkWheelBtnChoice kGunkWheelBtnChoices[13] = {
  {CIM_WBTN_OFF,     L"OFF (Disabled)",          "OFF",      "OFF"},
  {CIM_WBTN_SEEK_UP, L"SEEK >> (Track Up)",      "SEEK>>",   "Seek >>"},
  {CIM_WBTN_SEEK_DN, L"<< SEEK (Track Down)",    "<<SEEK",   "<< Seek"},
  {CIM_WBTN_VOL_UP,  L"VOL + (Volume Up)",       "VOL+",     "Vol +"},
  {CIM_WBTN_VOL_DN,  L"VOL - (Volume Down)",     "VOL-",     "Vol -"},
  {CIM_WBTN_SRC,     L"SRC (Audio Source)",      "SRC",      "SRC"},
  {CIM_WBTN_NXT,     L"NXT (Next Preset)",       "NXT",      "NXT"},
  {CIM_WBTN_VOICE,   L"VOICE (Speech Btn)",      "VOICE",    "Voice"},
  {CIM_WBTN_PHONE,   L"PHONE (Call Btn)",        "PHONE",    "Phone"},
  {CIM_WBTN_SID_UP,  L"SID UP (Right Pad ^)",    "SID_UP",   "SID Up"},
  {CIM_WBTN_SID_DN,  L"SID DOWN (Right Pad v)",  "SID_DOWN", "SID Down"},
  {CIM_WBTN_CLR,     L"CLR (Right Pad Clear)",   "CLR",      "CLR"},
  {CIM_WBTN_SET,     L"SET (Right Pad Set)",     "SET",      "SET"},
};

inline const wchar_t *cimWheelBtnLabelW(uint8_t id) {
  for (const auto &c : kGunkWheelBtnChoices) {
    if (c.id == id) return c.label;
  }
  if (id == CIM_WBTN_MUTE) return L"PLAY / MUTE";
  return L"Custom Button";
}

inline const char *cimWheelBtnLabelA(uint8_t id) {
  for (const auto &c : kGunkWheelBtnChoices) {
    if (c.id == id) return c.asciiLabel;
  }
  if (id == CIM_WBTN_MUTE) return "MUTE";
  return "CUSTOM";
}

inline const char *cimWheelBtnPlainLabelA(uint8_t id) {
  for (const auto &c : kGunkWheelBtnChoices) {
    if (c.id == id) return c.plainLabel;
  }
  if (id == CIM_WBTN_MUTE) return "Mute";
  return "Custom";
}

// Decodes a live 5-byte I-Bus 0x290 frame into GunkCimWheelBtnId (0 = no wheel button pressed)
inline uint8_t decodeCimWheelBtnFrom290(const uint8_t *d, size_t dlc) {
  if (!d || dlc < 4U) return CIM_WBTN_OFF;
  const uint8_t b3 = d[3];
  if (b3 != 0x00U) return b3;
  const uint8_t sidLo = (uint8_t)(d[1] & 0x0FU);
  if (sidLo == 0x01U || sidLo == 0x0AU || sidLo == 0x0BU || sidLo == 0x0DU) {
    return (uint8_t)(0x80U | sidLo);
  }
  return CIM_WBTN_OFF;
}

#pragma pack(push, 1)
// 10-byte secondary (32-bit Key IDE + 48-bit ISK) slot for Gunk 5-ISK Multi-Car Key Sharing
// Stored in Flash 0x0F00A0..0x0F00C7 (4 x 10 = 40 B) and mirrored to physical SRAM 0x1750..0x1777
// (leaving stock 512 B 93LC66A, Key #1, and B1000-36 @ 0x0DD69B 100% untouched!).
struct Cim5IskSlot {
  uint8_t ide[4]; // Big-endian 32-bit PCF7946 Page 0 IDE (matches [0x090C,0x090B,0x090A,0x0909] & rec_08 0x1352..0x1355)
  uint8_t isk[6]; // 48-bit Hitag2 Secret Key (matches rec_08 0x134C..0x1351 -> 0x0919..0x091E)
};

struct GunkModOptionBlock {
  uint8_t magic0;     // 'G' (0x47)
  uint8_t magic1;     // 'K' (0x4B)
  uint8_t schema_ver; // 0x26 (v2.4.6)
  uint8_t mod_id_en;  // (mod_id & 0x3F) | (master_enable ? 0x80 : 0x00)
  uint8_t flags;      // CIM: bit0=Comfort, bit1=OppCancel, bit2=HazCancel, bit3=MAUTO, bit4=TcmDrive, bit5=UnpluggedSCL (Default 1)
  uint8_t param0;     // CIM: comfort flashes (3..7)
  uint8_t param1;     // CIM: tap window ticks
  uint8_t param2;     // CIM: tap mode (0..2)
  uint8_t param3;     // CIM: bit0=NoICM, bit1=5HzTelem, bit2=DriveChime, bit3=HasUnpluggedSclBit
  uint8_t param4;     // CIM: mauto_up_btn        | REC: tail/brake bulb mode
  uint8_t param5;     // CIM: mauto_dn_btn        | REC: turn/rev bulb mode
  uint8_t param6;     // CIM: mauto_mute_mode     | UEC/REC: voltage reg mode
  uint8_t param7;     // CIM: tcm_drive_mode_btn (0=OFF, 1=Fog2x Sport, 2=Fog2x Sport/3x Winter, 3=Cruise Sport/Winter)
  uint8_t param8;     // CIM: reserved / active preset flags
  uint8_t nv_packed;  // CIM 93LC66A[0x01FF]: bit7=0 valid, bit6=ComfortEn, bits5..3=(flashes-3), bits2..1=tapMode, bit0=UnpluggedSCL
  uint8_t crc8;       // (sum(bytes[0..14]) + 0x5A) & 0xFF
};
#pragma pack(pop)

static_assert(sizeof(Cim5IskSlot) == 10, "Cim5IskSlot must be 10 bytes");
static_assert(sizeof(GunkModOptionBlock) == 16, "GunkModOptionBlock must be 16 bytes");

inline void initEmptyCim5IskSlots(Cim5IskSlot outSlots4[4]) {
  if (outSlots4) memset(outSlots4, 0xFF, sizeof(Cim5IskSlot) * 4U);
}

inline bool isCim5IskSlotPopulated(const Cim5IskSlot &s) {
  uint8_t ideOr = 0U, ideAnd = 0xFFU;
  for (int i = 0; i < 4; ++i) {
    ideOr  |= s.ide[i];
    ideAnd &= s.ide[i];
  }
  if (ideOr == 0x00U || ideAnd == 0xFFU) return false;
  uint8_t iskOr = 0U, iskAnd = 0xFFU;
  for (int i = 0; i < 6; ++i) {
    iskOr  |= s.isk[i];
    iskAnd &= s.isk[i];
  }
  if (iskOr == 0x00U || iskAnd == 0xFFU) return false;
  return true;
}

inline uint8_t computeGunkOptCrc8(const uint8_t *b15) {
  uint32_t sum = 0x5AU;
  for (size_t i = 0; i < 15U; ++i) sum += b15[i];
  return static_cast<uint8_t>(sum & 0xFFU);
}

inline void finalizeGunkOptionBlock(GunkModOptionBlock &blk, uint8_t modId, bool masterEnable) {
  blk.magic0     = kGunkOptMagic0;
  blk.magic1     = kGunkOptMagic1;
  blk.schema_ver = kGunkOptSchemaVer;
  blk.mod_id_en  = static_cast<uint8_t>((modId & 0x3FU) | (masterEnable ? 0x80U : 0x00U));
  blk.crc8       = computeGunkOptCrc8(reinterpret_cast<const uint8_t *>(&blk));
}

inline bool validateGunkOptionBlock(const uint8_t *raw16, size_t len, GunkModOptionBlock *outBlk = nullptr) {
  if (!raw16 || len < sizeof(GunkModOptionBlock)) return false;
  if (raw16[0] != kGunkOptMagic0 || raw16[1] != kGunkOptMagic1) return false;
  const uint8_t calc = computeGunkOptCrc8(raw16);
  if (raw16[15] != calc && raw16[15] != 0x00U) return false;
  if (outBlk) memcpy(outBlk, raw16, sizeof(GunkModOptionBlock));
  return true;
}

inline bool isCimUnpluggedSclEnabled(const GunkModOptionBlock &b) {
  if ((b.param3 & kCimOptP3HasUnpluggedSclBit) != 0U) {
    return (b.flags & kCimOptFlagUnpluggedScl) != 0U;
  }
  return true; // Default ON when CIM is Gunked
}

inline void setCimUnpluggedSclEnabled(GunkModOptionBlock &b, bool en) {
  b.param3 |= kCimOptP3HasUnpluggedSclBit;
  if (en) {
    b.flags     |= kCimOptFlagUnpluggedScl;
    b.nv_packed |= 0x01U;
  } else {
    b.flags     &= static_cast<uint8_t>(~kCimOptFlagUnpluggedScl);
    b.nv_packed &= static_cast<uint8_t>(~0x01U);
  }
  b.nv_packed &= 0x7FU;
  b.crc8 = computeGunkOptCrc8(reinterpret_cast<const uint8_t *>(&b));
}

inline GunkModOptionBlock makeDefaultCimOptionBlock(bool enableComfort = true,
                                                    uint8_t flashes = 3U,
                                                    uint8_t tapMode = 0U,
                                                    bool oppCancel = true,
                                                    bool hazardCancel = true,
                                                    uint8_t mautoUpBtn = CIM_WBTN_OFF,
                                                    uint8_t mautoDnBtn = CIM_WBTN_OFF,
                                                    uint8_t mautoMuteMode = CIM_MAUTO_MUTE_MGATE_AUTO,
                                                    bool enableNoIcm = false,
                                                    bool enableTelem5Hz = false,
                                                    uint8_t tcmDriveBtnMode = CIM_TCM_BTN_OFF,
                                                    bool enableDriveChime = true,
                                                    bool enableUnpluggedScl = true) {
  if (flashes < 3U || flashes > 7U) flashes = 3U;
  if (tapMode > 2U) tapMode = 0U;
  if (tcmDriveBtnMode > 3U) tcmDriveBtnMode = 0U;
  if (mautoUpBtn != CIM_WBTN_OFF && mautoUpBtn == mautoDnBtn) {
    mautoDnBtn = CIM_WBTN_OFF; // Enforce Up != Down
  }
  const bool mautoEn = (mautoUpBtn != CIM_WBTN_OFF || mautoDnBtn != CIM_WBTN_OFF) && (mautoUpBtn != mautoDnBtn);
  const uint8_t tapTicks = (tapMode == 1U) ? 25U : ((tapMode == 2U) ? 45U : 35U);
  GunkModOptionBlock b{};
  b.flags     = static_cast<uint8_t>((enableComfort ? kCimOptFlagComfort : 0x00U) |
                                     (oppCancel ? kCimOptFlagOppCancel : 0x00U) |
                                     (hazardCancel ? kCimOptFlagHazardCancel : 0x00U) |
                                     (mautoEn ? kCimOptFlagMauto : 0x00U) |
                                     ((tcmDriveBtnMode != 0U) ? kCimOptFlagTcmDrive : 0x00U) |
                                     (enableUnpluggedScl ? kCimOptFlagUnpluggedScl : 0x00U));
  b.param0    = flashes;
  b.param1    = tapTicks;
  b.param2    = tapMode;
  b.param3    = static_cast<uint8_t>((enableNoIcm ? kCimOptP3NoIcm : 0x00U) |
                                     (enableTelem5Hz ? kCimOptP3Telem5Hz : 0x00U) |
                                     (enableDriveChime ? kCimOptP3DriveChime : 0x00U) |
                                     kCimOptP3HasUnpluggedSclBit);
  b.param4    = mautoUpBtn;
  b.param5    = mautoDnBtn;
  b.param6    = (mautoMuteMode != 0U) ? 1U : 0U;
  b.param7    = tcmDriveBtnMode;
  b.nv_packed = static_cast<uint8_t>((enableComfort ? 0x40U : 0x00U) |
                                     (((flashes - 3U) & 0x07U) << 3) |
                                     ((tapMode & 0x03U) << 1) |
                                     (enableUnpluggedScl ? 0x01U : 0x00U)); // bit7=0 valid, bit0=UnpluggedSCL
  finalizeGunkOptionBlock(b, kGunkModIdCim, enableComfort);
  return b;
}

// Reference evaluator mirroring M16C kCaveUnpluggedSclSolenoid @ 0x0F0C10 1:1 (verified in --selftest):
//   - Checks A (open SCL Pin 10/11 bits & transient 0x0E53 bit 0 ignored; requires 0x0E53 & 0x06),
//   - Checks B (sleeping 02_TCM at LOCK / cold killswitch boot never blocks 1st-insert unlock; awake TCM requires P/N),
//   - Checks C (0% solenoid duty [0x0E35 &= ~0x80] immediately upon ACC/ON, KEY-OUT, or 0x1053 CAN sleep).
inline bool evalCimUnpluggedSclSolenoid(bool unpluggedSclEn,
                                        uint8_t canSleep1053,
                                        uint8_t ismUart0E53,
                                        uint8_t ismSw0E44,
                                        uint8_t ismSw0E45,
                                        uint8_t sclAuth0D55,
                                        uint8_t sclReject0D56,
                                        uint8_t speedInv0DC2,
                                        uint16_t speedRaw0D9F,
                                        uint8_t transCfg1328,
                                        uint8_t ignStatus08D4,
                                        uint8_t pbusNodes1124,
                                        uint8_t tcmTimeout08FB,
                                        uint8_t tcmPn08F3,
                                        uint8_t &ioSolenoid0E35,
                                        uint8_t &ioSclSync0D53) {
  if (!unpluggedSclEn) return false;
  ioSclSync0D53 = 1U; // Persistent across KEY-OUT so zero "Pull out -> Reinsert" cycle
  if ((canSleep1053 & 0x03U) == 0x03U || (ismUart0E53 & 0x06U) == 0U) {
    ioSolenoid0E35 &= 0x7FU; // 0% coil duty on bus sleep or dead UART2
    return false;
  }
  const uint8_t swA = static_cast<uint8_t>(ismSw0E44 & 0x78U); // Excludes open Pin 10/11 bit 7 & bits 2..0
  const uint8_t swB = static_cast<uint8_t>(ismSw0E45 & 0x78U); // Excludes open Pin 10/11 bit 7 & bit 0
  if (swA == 0U || swA != 0x08U || swB != 0x70U) {
    ioSolenoid0E35 &= 0x7FU; // 0% coil duty on KEY-OUT, ACC, ON, or START
    return false;
  }
  if (sclAuth0D55 != 1U || sclReject0D56 != 0U) {
    ioSolenoid0E35 &= 0x7FU; // Unauthenticated or rejected key stays 100% locked
    return false;
  }
  if ((speedInv0DC2 & 0x03U) == 0U && speedRaw0D9F >= 5U) {
    ioSolenoid0E35 &= 0x7FU; // Moving vehicle stays locked
    return false;
  }
  if ((transCfg1328 & 0x01U) != 0U) {
    // Automatic transmission: only enforce 0x08F3 P/N bit 0x80 when P-Bus & 02_TCM (0x320) are AWAKE and NOT timed out
    const bool tcmAwakeValid = ((canSleep1053 & 0x02U) == 0U) &&
                               ((ignStatus08D4 & 0x80U) != 0U) &&
                               ((pbusNodes1124 & 0x60U) != 0U) &&
                               ((tcmTimeout08FB & 0x80U) == 0U);
    if (tcmAwakeValid && (tcmPn08F3 & 0x80U) == 0U) {
      ioSolenoid0E35 &= 0x7FU; // Awake TCM reporting R/D/M blocks unlock
      return false;
    }
  }
  ioSolenoid0E35 |= 0x80U; // Assert ISM Pin 2 barrel-release solenoid on 1st insert!
  return true;
}

// Reference evaluator mirroring M16C kCave5IskIdeMatch @ 0x0F0100 + kCave5IskTrampoline @ 0x0F02A0 1:1:
inline bool evalCim5IskMatch(const uint8_t liveCoil0909Le[4],
                             const uint8_t stockRec08Keys[5][4],
                             uint8_t stockKeyCount,
                             const uint8_t stockCarIsk6[6],
                             const Cim5IskSlot gunkSlots4[4],
                             uint8_t &outMatchedSlot1To5,
                             uint8_t outWorkingIsk0919[6],
                             bool &outUsedSecondaryIsk) {
  outMatchedSlot1To5  = 0U;
  outUsedSecondaryIsk = false;
  const uint8_t liveBe[4] = {liveCoil0909Le[3], liveCoil0909Le[2], liveCoil0909Le[1], liveCoil0909Le[0]};
  const uint8_t cnt = (stockKeyCount <= 5U) ? stockKeyCount : 5U;
  for (uint8_t s = 0U; s < cnt; ++s) {
    if (memcmp(liveBe, stockRec08Keys[s], 4U) == 0) {
      outMatchedSlot1To5 = static_cast<uint8_t>(s + 1U);
      memcpy(outWorkingIsk0919, stockCarIsk6, 6U);
      return true;
    }
  }
  uint8_t ideOr = static_cast<uint8_t>(liveBe[0] | liveBe[1] | liveBe[2] | liveBe[3]);
  uint8_t ideAnd = static_cast<uint8_t>(liveBe[0] & liveBe[1] & liveBe[2] & liveBe[3]);
  if (ideOr == 0x00U || ideAnd == 0xFFU || !gunkSlots4) return false;
  for (uint8_t i = 0U; i < 4U; ++i) {
    if (!isCim5IskSlotPopulated(gunkSlots4[i])) continue;
    if (memcmp(liveBe, gunkSlots4[i].ide, 4U) == 0) {
      outMatchedSlot1To5  = static_cast<uint8_t>(i + 2U); // Gunk Secondary Slot #2..#5
      outUsedSecondaryIsk = true;
      memcpy(outWorkingIsk0919, gunkSlots4[i].isk, 6U);
      return true;
    }
  }
  return false;
}

// Reference evaluator mirroring M16C kCaveMautoWheelShifter + kCaveMautoRightSidMute 1:1 (verified in --selftest):
//   - io290[5]: outgoing I-Bus 0x290 frame (b1 low nibble = SID, b3 = Audio/Phone)
//   - out381Byte6: outgoing P-Bus 0x381 byte 6 (bits 6..5: 0x40=Up+, 0x20=Down-, 0x00=Neutral; bit7 fault=0)
//   - Enforces strict mutual exclusion (Up && Down -> 0x00 Neutral) so TCM 55560822AA never logs P0826!
inline void evalCimMautoIntercept(const GunkModOptionBlock &opt,
                                  bool busAwake,
                                  bool mGateActive,
                                  uint8_t io290[5],
                                  uint8_t &io381Byte6) {
  if (!busAwake) return;
  const uint8_t upId = opt.param4;
  const uint8_t dnId = opt.param5;
  if ((upId == 0U && dnId == 0U) || (upId == dnId)) return;

  const uint8_t rawLeft  = io290[3];
  const uint8_t rawSidLo = (uint8_t)(io290[1] & 0x0FU);
  const uint8_t encSid   = (rawSidLo != 0U) ? (uint8_t)(0x80U | rawSidLo) : 0U;

  const bool shouldMute = mGateActive || (opt.param6 != 0U);
  if (shouldMute) {
    if (rawLeft != 0U && (rawLeft == upId || rawLeft == dnId)) {
      io290[3] = 0x00U;
    }
    if (encSid != 0U && (encSid == upId || encSid == dnId)) {
      io290[1] = (uint8_t)(io290[1] & 0xF0U); // Preserve Cruise high nibble!
    }
  }

  uint8_t cmd = 0x00U;
  if (mGateActive) {
    const bool upHit = (upId != 0U) && ((upId == rawLeft) || (upId == encSid));
    const bool dnHit = (dnId != 0U) && ((dnId == rawLeft) || (dnId == encSid));
    if (upHit && dnHit) {
      cmd = 0x00U; // Zero-P0826 mutual-exclusion guard!
    } else if (upHit) {
      cmd = 0x40U; // Sentronic Upshift (+)
    } else if (dnHit) {
      cmd = 0x20U; // Sentronic Downshift (-)
    }
  }
  io381Byte6 = (uint8_t)((io381Byte6 & 0x1FU) | cmd);
}

// Reference evaluator for v2.4.6 PyGhidra-verified CIM -> AW55 TCM 0x380 Held-Level Sport (0x04) & Winter (0x02) bits
inline void evalCimTcmDriveMode380(uint8_t btnMode,
                                   uint8_t activeMode, // 0=Normal, 1=Sport, 2=Winter
                                   bool mGateActive,
                                   uint8_t &io380Byte1,
                                   uint8_t &io380Byte5) {
  io380Byte1 &= (uint8_t)~0x07U;
  if (btnMode == CIM_TCM_BTN_OFF || mGateActive || activeMode == 0U) {
    return;
  }
  if (activeMode == 1U) {
    io380Byte1 |= 0x04U; // 55560822AA @ 0x0129D0..0x0129E0: 0x380 byte 1 bit 2 -> r4[0x28] Held Sport Level
    io380Byte5 |= 0x01U; // 55560822AA @ 0x01296C..0x01297E: 0x380 byte 5 bit 0 -> r4[0x29] Validity
  } else if (activeMode == 2U && btnMode != CIM_TCM_BTN_FOG_2X_SPORT) {
    io380Byte1 |= 0x02U; // 55560822AA @ 0x0129E6..0x0129EC: 0x380 byte 1 bits 1..0 == 2 -> r4[0x27] Held Winter Level
    io380Byte5 |= 0x01U;
  }
}

// =============================================================================
// 16_ACC (12758248CA) 2-Stage Coolant-Driven ACC Start Option Schema & Helpers
// =============================================================================
static constexpr uint8_t kAccOptFlagStage1Cold       = 0x01U; // bit0: enableStage1Cold (>900 RPM post-start)
static constexpr uint8_t kAccOptFlagStage2Warm       = 0x02U; // bit1: enableStage2Warm ($23A3 >= param0)
static constexpr uint8_t kAccOptFlagParkedOnlyWin    = 0x04U; // bit2: 1 = Speed == 0, 0 = Speed < 15 mph (24.1 km/h)
static constexpr uint8_t kAccOptFlagTouchToCancel    = 0x08U; // bit3: physical panel button/knob disarms ACC Start
static constexpr uint8_t kAccOptFlagSkipStg1IfWarm   = 0x10U; // bit4: jump directly to Stage 2 if already warm at +3.0s
static constexpr uint8_t kAccOptFlagAutoPassSrs070   = 0x20U; // bit5: sync passenger seat heat if 0x070 ($2393 & 0x20)

enum GunkAccAirflowMode : uint8_t {
  ACC_AIR_KEEP       = 0U,
  ACC_AIR_DEFROST    = 1U,
  ACC_AIR_DEF_FLOOR  = 2U,
  ACC_AIR_FLOOR      = 3U,
  ACC_AIR_VENT_FLOOR = 4U,
  ACC_AIR_VENTS      = 5U,
  ACC_AIR_AUTO       = 6U,
};

enum GunkAccWinRollMode : uint8_t {
  ACC_WIN_OFF        = 0U,
  ACC_WIN_CRACK_10   = 1U, // ~280 ms (3 ticks)
  ACC_WIN_VENT_25    = 2U, // ~750 ms (8 ticks)
  ACC_WIN_HALF_50    = 3U, // ~1500 ms (15 ticks)
  ACC_WIN_FULL_100   = 4U, // ~3400 ms (34 ticks)
};

struct Acc2StageConfig {
  bool    masterEnable            = true;  // ACC Start Override (Replaces Stock Auto)
  bool    enableStage1Cold        = true;  // flags bit 0
  bool    enableStage2Warm        = true;  // flags bit 1
  bool    parkedOnlyWindows       = true;  // flags bit 2 (true = Speed==0, false = <15 mph)
  bool    touchToCancel           = true;  // flags bit 3 (default ON)
  bool    skipStage1IfAlreadyWarm = true;  // flags bit 4 (default ON)
  bool    autoPassSeatSrs070      = true;  // flags bit 5 (0x070 passenger occupied)

  // Stage 1: When Car Starts (>900 RPM for 3.0s, VBAT >= 12.0V, Flaps Idle)
  uint8_t stage1TempCode          = 16U;   // 0=Keep Last, 1=LO, 2..28=15.0..28.0 C (60..82 F), 29=HI (16 = 22.0C / 72F)
  uint8_t stage1Fan               = 0U;    // 0=0% OFF, 1..7=15%..100%, 8=Auto
  uint8_t stage1Airflow           = ACC_AIR_DEFROST;
  uint8_t stage1Ac                = 0U;    // 0=OFF/ECON, 1=ON, 2=Keep
  uint8_t stage1Recirc            = 0U;    // 0=Fresh, 1=Recirc, 2=Keep
  uint8_t stage1RearDefrost       = 1U;    // 0=OFF, 1=ON
  uint8_t stage1SeatHeat          = 3U;    // 0=OFF, 1=1 Bar, 2=2 Bars, 3=3 Bars

  // Stage 2: When Coolant ($23A3) Hits Target
  uint8_t coolantTargetC          = 55U;   // 20..95 C (68..203 F), stored as param0 = coolantTargetC + 40
  uint8_t stage2TempCode          = 16U;   // 0=Keep Stage 1, 1=LO, 2..28=15.0..28.0 C (60..82 F), 29=HI
  uint8_t stage2Fan               = 6U;    // 0=0% OFF, 1..7=15%..100% (6 = 80%), 8=Auto, 9=Keep
  uint8_t stage2Airflow           = ACC_AIR_DEF_FLOOR;
  uint8_t stage2Ac                = 0U;    // 0=OFF/ECON, 1=ON, 2=Keep
  uint8_t stage2Recirc            = 2U;    // 0=Fresh, 1=Recirc, 2=Keep
  uint8_t stage2RearDefrost       = 2U;    // 0=OFF, 1=ON, 2=Keep
  uint8_t stage2SeatHeat          = 0U;    // 0=Keep, 1=OFF, 2=1 Bar
  uint8_t winMode                 = ACC_WIN_OFF; // 0=OFF, 1=10%, 2=25%, 3=50%, 4=100%
  uint8_t winDoorMask             = 0x03U; // 0x01=Driver, 0x03=Front L+R, 0x0F=All 4
  uint8_t postStartDelayTicks     = 30U;   // 30 = 3.0s @ 10 Hz

  bool operator==(const Acc2StageConfig &o) const {
    return masterEnable == o.masterEnable &&
           enableStage1Cold == o.enableStage1Cold &&
           enableStage2Warm == o.enableStage2Warm &&
           parkedOnlyWindows == o.parkedOnlyWindows &&
           touchToCancel == o.touchToCancel &&
           skipStage1IfAlreadyWarm == o.skipStage1IfAlreadyWarm &&
           autoPassSeatSrs070 == o.autoPassSeatSrs070 &&
           stage1TempCode == o.stage1TempCode &&
           stage1Fan == o.stage1Fan &&
           stage1Airflow == o.stage1Airflow &&
           stage1Ac == o.stage1Ac &&
           stage1Recirc == o.stage1Recirc &&
           stage1RearDefrost == o.stage1RearDefrost &&
           stage1SeatHeat == o.stage1SeatHeat &&
           coolantTargetC == o.coolantTargetC &&
           stage2TempCode == o.stage2TempCode &&
           stage2Fan == o.stage2Fan &&
           stage2Airflow == o.stage2Airflow &&
           stage2Ac == o.stage2Ac &&
           stage2Recirc == o.stage2Recirc &&
           stage2RearDefrost == o.stage2RearDefrost &&
           stage2SeatHeat == o.stage2SeatHeat &&
           winMode == o.winMode &&
           winDoorMask == o.winDoorMask &&
           postStartDelayTicks == o.postStartDelayTicks;
  }
  bool operator!=(const Acc2StageConfig &o) const { return !(*this == o); }
};

inline GunkModOptionBlock encodeAcc2StageOptionBlock(const Acc2StageConfig &in) {
  Acc2StageConfig c = in;
  if (c.coolantTargetC < 20U) c.coolantTargetC = 20U;
  if (c.coolantTargetC > 95U) c.coolantTargetC = 95U;
  if (c.stage1TempCode > 29U) c.stage1TempCode = 16U;
  if (c.stage2TempCode > 29U) c.stage2TempCode = 0U;
  if (c.stage1Fan > 8U)       c.stage1Fan = 8U;
  if (c.stage2Fan > 9U)       c.stage2Fan = 9U;
  if (c.stage1Airflow > 6U)   c.stage1Airflow = 0U;
  if (c.stage2Airflow > 6U)   c.stage2Airflow = 0U;
  if (c.stage1Ac > 2U)        c.stage1Ac = 0U;
  if (c.stage2Ac > 2U)        c.stage2Ac = 2U;
  if (c.stage1Recirc > 2U)    c.stage1Recirc = 0U;
  if (c.stage2Recirc > 2U)    c.stage2Recirc = 2U;
  if (c.stage1RearDefrost > 1U) c.stage1RearDefrost = 1U;
  if (c.stage2RearDefrost > 2U) c.stage2RearDefrost = 2U;
  if (c.stage1SeatHeat > 3U)  c.stage1SeatHeat = 3U;
  if (c.stage2SeatHeat > 2U)  c.stage2SeatHeat = 0U;
  if (c.winMode > 4U)         c.winMode = 0U;
  c.winDoorMask &= 0x0FU;
  if (c.winDoorMask == 0U)    c.winDoorMask = 0x03U;
  if (c.postStartDelayTicks < 5U || c.postStartDelayTicks > 120U) c.postStartDelayTicks = 30U;

  const bool active = c.masterEnable && (c.enableStage1Cold || c.enableStage2Warm);
  GunkModOptionBlock b{};
  b.flags = static_cast<uint8_t>((c.enableStage1Cold ? kAccOptFlagStage1Cold : 0x00U) |
                                 (c.enableStage2Warm ? kAccOptFlagStage2Warm : 0x00U) |
                                 (c.parkedOnlyWindows ? kAccOptFlagParkedOnlyWin : 0x00U) |
                                 (c.touchToCancel ? kAccOptFlagTouchToCancel : 0x00U) |
                                 (c.skipStage1IfAlreadyWarm ? kAccOptFlagSkipStg1IfWarm : 0x00U) |
                                 (c.autoPassSeatSrs070 ? kAccOptFlagAutoPassSrs070 : 0x00U));
  b.param0 = static_cast<uint8_t>(c.coolantTargetC + 40U); // matches 0x170 b1 ($23A3 = Coolant_C + 40)
  b.param1 = c.stage1TempCode;
  b.param2 = static_cast<uint8_t>((c.stage1Fan & 0x0FU) | ((c.stage1Airflow & 0x0FU) << 4U));
  b.param3 = static_cast<uint8_t>((c.stage1Ac & 0x03U) |
                                  ((c.stage1Recirc & 0x03U) << 2U) |
                                  ((c.stage1RearDefrost & 0x01U) << 4U) |
                                  ((c.stage1SeatHeat & 0x03U) << 5U));
  b.param4 = c.stage2TempCode;
  b.param5 = static_cast<uint8_t>((c.stage2Fan & 0x0FU) | ((c.stage2Airflow & 0x0FU) << 4U));
  b.param6 = static_cast<uint8_t>((c.stage2Ac & 0x03U) |
                                  ((c.stage2Recirc & 0x03U) << 2U) |
                                  ((c.stage2RearDefrost & 0x03U) << 4U) |
                                  ((c.stage2SeatHeat & 0x03U) << 6U));
  b.param7 = static_cast<uint8_t>((c.winMode & 0x07U) | ((c.winDoorMask & 0x0FU) << 3U));
  b.param8 = c.postStartDelayTicks;
  b.nv_packed = static_cast<uint8_t>(0x80U | // bit7=1 marks v2.6 full 2-stage ACC schema
                                     (active ? 0x40U : 0x00U) |
                                     ((c.winMode & 0x07U) << 2U) |
                                     (c.parkedOnlyWindows ? 0x02U : 0x00U) |
                                     (c.touchToCancel ? 0x01U : 0x00U));
  finalizeGunkOptionBlock(b, kGunkModIdAcc, active);
  return b;
}

inline Acc2StageConfig decodeAcc2StageOptionBlock(const GunkModOptionBlock &b) {
  Acc2StageConfig c{};
  c.masterEnable = (b.mod_id_en & 0x80U) != 0U;
  if ((b.nv_packed & 0x80U) == 0U) {
    // Legacy v2.5 block fallback upgrade
    c.enableStage1Cold        = (b.flags & 0x01U) != 0U;
    c.enableStage2Warm        = true;
    c.parkedOnlyWindows       = (b.flags & 0x04U) != 0U;
    c.touchToCancel           = true;
    c.skipStage1IfAlreadyWarm = true;
    c.autoPassSeatSrs070      = true;
    c.coolantTargetC          = (b.param0 >= 60U && b.param0 <= 135U) ? static_cast<uint8_t>(b.param0 - 40U) : 55U;
    c.winMode                 = (b.param2 <= 4U) ? b.param2 : 0U;
    c.winDoorMask             = (b.param3 & 0x0FU) ? static_cast<uint8_t>(b.param3 & 0x0FU) : 0x03U;
    return c;
  }
  c.enableStage1Cold        = (b.flags & kAccOptFlagStage1Cold) != 0U;
  c.enableStage2Warm        = (b.flags & kAccOptFlagStage2Warm) != 0U;
  c.parkedOnlyWindows       = (b.flags & kAccOptFlagParkedOnlyWin) != 0U;
  c.touchToCancel           = (b.flags & kAccOptFlagTouchToCancel) != 0U;
  c.skipStage1IfAlreadyWarm = (b.flags & kAccOptFlagSkipStg1IfWarm) != 0U;
  c.autoPassSeatSrs070      = (b.flags & kAccOptFlagAutoPassSrs070) != 0U;

  c.coolantTargetC    = (b.param0 >= 60U && b.param0 <= 135U) ? static_cast<uint8_t>(b.param0 - 40U) : 55U;
  c.stage1TempCode    = (b.param1 <= 29U) ? b.param1 : 16U;
  c.stage1Fan         = ((b.param2 & 0x0FU) <= 8U) ? static_cast<uint8_t>(b.param2 & 0x0FU) : 8U;
  c.stage1Airflow     = (((b.param2 >> 4U) & 0x0FU) <= 6U) ? static_cast<uint8_t>((b.param2 >> 4U) & 0x0FU) : 0U;
  c.stage1Ac          = (b.param3 & 0x03U) <= 2U ? static_cast<uint8_t>(b.param3 & 0x03U) : 0U;
  c.stage1Recirc      = ((b.param3 >> 2U) & 0x03U) <= 2U ? static_cast<uint8_t>((b.param3 >> 2U) & 0x03U) : 0U;
  c.stage1RearDefrost = static_cast<uint8_t>((b.param3 >> 4U) & 0x01U);
  c.stage1SeatHeat    = static_cast<uint8_t>((b.param3 >> 5U) & 0x03U);

  c.stage2TempCode    = (b.param4 <= 29U) ? b.param4 : 0U;
  c.stage2Fan         = ((b.param5 & 0x0FU) <= 9U) ? static_cast<uint8_t>(b.param5 & 0x0FU) : 9U;
  c.stage2Airflow     = (((b.param5 >> 4U) & 0x0FU) <= 6U) ? static_cast<uint8_t>((b.param5 >> 4U) & 0x0FU) : 0U;
  c.stage2Ac          = (b.param6 & 0x03U) <= 2U ? static_cast<uint8_t>(b.param6 & 0x03U) : 2U;
  c.stage2Recirc      = ((b.param6 >> 2U) & 0x03U) <= 2U ? static_cast<uint8_t>((b.param6 >> 2U) & 0x03U) : 2U;
  c.stage2RearDefrost = ((b.param6 >> 4U) & 0x03U) <= 2U ? static_cast<uint8_t>((b.param6 >> 4U) & 0x03U) : 2U;
  c.stage2SeatHeat    = ((b.param6 >> 6U) & 0x03U) <= 2U ? static_cast<uint8_t>((b.param6 >> 6U) & 0x03U) : 0U;

  c.winMode           = ((b.param7 & 0x07U) <= 4U) ? static_cast<uint8_t>(b.param7 & 0x07U) : 0U;
  c.winDoorMask       = ((b.param7 >> 3U) & 0x0FU) ? static_cast<uint8_t>((b.param7 >> 3U) & 0x0FU) : 0x03U;
  c.postStartDelayTicks = (b.param8 >= 5U && b.param8 <= 120U) ? b.param8 : 30U;
  return c;
}

// Lossless °F (70..200°F in 5°F steps) <-> °C (20..95°C in 5°C steps) Coolant Target Helpers
inline int accCoolantCToSnap5F(uint8_t coolC) {
  const int rawF = (static_cast<int>(coolC) * 9 + 2) / 5 + 32;
  int snapF = ((rawF + 2) / 5) * 5;
  if (snapF < 70)  snapF = 70;
  if (snapF > 200) snapF = 200;
  return snapF;
}

inline uint8_t accCoolantFToC(int degF) {
  if (degF < 68)  degF = 68;
  if (degF > 203) degF = 203;
  int c = ((degF - 32) * 5 + 4) / 9;
  if (c < 20) c = 20;
  if (c > 95) c = 95;
  return static_cast<uint8_t>(c);
}

inline uint8_t stepAccCoolantTargetC(uint8_t curC, int dir, bool useFahrenheit) {
  const int step = (dir >= 0) ? 1 : -1;
  if (useFahrenheit) {
    int f = accCoolantCToSnap5F(curC) + step * 5;
    if (f > 200) f = 70;
    if (f < 70)  f = 200;
    return accCoolantFToC(f);
  }
  int snapC = ((static_cast<int>(curC) + 2) / 5) * 5 + step * 5;
  if (snapC > 95) snapC = 20;
  if (snapC < 20) snapC = 95;
  return static_cast<uint8_t>(snapC);
}

inline void formatAccCoolantTargetA(uint8_t coolC, bool useFahrenheit, char *outBuf, size_t cap) {
  if (!outBuf || cap == 0U) return;
  if (useFahrenheit) {
    std::snprintf(outBuf, cap, "%d\xC2\xB0" "F", accCoolantCToSnap5F(coolC));
  } else {
    std::snprintf(outBuf, cap, "%u\xC2\xB0" "C", static_cast<unsigned>(coolC));
  }
}

// Bijective 23-entry 60°F..82°F <-> code 2..28 table (LO=1, 60..82°F -> 2..28, HI=29, Keep=0)
static constexpr uint8_t kAccCabinF60To82Codes[23] = {
  3U,  4U,  5U,  6U,  8U,  9U,  10U, 11U, 12U, 13U, 14U, 15U,
  16U, 17U, 18U, 19U, 21U, 22U, 23U, 24U, 25U, 26U, 28U
};

inline int accCabinCodeToDegF(uint8_t code) {
  if (code <= 2U)  return 60;
  if (code >= 28U) return 82;
  int bestF = 60;
  int bestDiff = 999;
  for (int i = 0; i < 23; ++i) {
    const int d = (static_cast<int>(code) >= static_cast<int>(kAccCabinF60To82Codes[i]))
                    ? (static_cast<int>(code) - static_cast<int>(kAccCabinF60To82Codes[i]))
                    : (static_cast<int>(kAccCabinF60To82Codes[i]) - static_cast<int>(code));
    if (d < bestDiff) {
      bestDiff = d;
      bestF = 60 + i;
    }
  }
  return bestF;
}

inline uint8_t stepAccCabinTempCode(uint8_t curCode, int dir, bool useFahrenheit) {
  const int step = (dir >= 0) ? 1 : -1;
  if (useFahrenheit) {
    // Sequence (26 states): 0=Keep, 1=LO, 60..82°F (23 states), 29=HI
    int idx = 0;
    if (curCode == 0U)       idx = 0;
    else if (curCode == 1U)  idx = 1;
    else if (curCode >= 29U) idx = 25;
    else                     idx = 2 + (accCabinCodeToDegF(curCode) - 60);
    idx = (idx + step) % 26;
    if (idx < 0) idx += 26;
    if (idx == 0)  return 0U;
    if (idx == 1)  return 1U;
    if (idx == 25) return 29U;
    return kAccCabinF60To82Codes[idx - 2];
  }
  // Celsius sequence (17 states): 0=Keep, 1=LO, 15..28°C in 1°C steps (even codes 2,4..28), 29=HI
  int idx = 0;
  if (curCode == 0U)       idx = 0;
  else if (curCode == 1U)  idx = 1;
  else if (curCode >= 29U) idx = 16;
  else                     idx = 2 + ((static_cast<int>(curCode) - 2) / 2);
  idx = (idx + step) % 17;
  if (idx < 0) idx += 17;
  if (idx == 0)  return 0U;
  if (idx == 1)  return 1U;
  if (idx == 16) return 29U;
  return static_cast<uint8_t>(2 + (idx - 2) * 2);
}

inline void formatAccCabinTempA(uint8_t code, bool useFahrenheit, bool isStage2, char *outBuf, size_t cap) {
  if (!outBuf || cap == 0U) return;
  if (code == 0U) {
    std::snprintf(outBuf, cap, "%s", isStage2 ? "Keep Start" : "Keep Last");
    return;
  }
  if (code == 1U)  { std::snprintf(outBuf, cap, "LO"); return; }
  if (code >= 29U) { std::snprintf(outBuf, cap, "HI"); return; }
  if (useFahrenheit) {
    std::snprintf(outBuf, cap, "%d\xC2\xB0" "F", accCabinCodeToDegF(code));
  } else {
    const int halfC = 30 + static_cast<int>(code - 2U);
    if ((halfC & 1) != 0) {
      std::snprintf(outBuf, cap, "%d.5\xC2\xB0" "C", halfC / 2);
    } else {
      std::snprintf(outBuf, cap, "%d\xC2\xB0" "C", halfC / 2);
    }
  }
}

// Reference evaluator mirroring HCS12 2-Stage Coolant-Driven ACC Start + MSCAN0 Window Engine 1:1 (for --selftest)
struct Acc2StageSimState {
  uint8_t  phase          = 0U; // 0=WaitStart, 1=Delay3s, 2=Stage1WaitCoolant, 3=DoneOrCancelled
  uint8_t  timerTicks     = 0U;
  uint8_t  panelSig       = 0U;
  uint8_t  winState       = 0U; // 0=Idle, 1=Rolling, 2=Rel2
  uint8_t  winRemTicks    = 0U;
  uint8_t  winKeepCnt     = 0U;
  uint8_t  winActiveMask  = 0U;

  // Simulated 12758248CA operating RAM
  uint8_t  accOn32B4      = 0U;
  int16_t  tempLeft32B5   = 0;
  int16_t  tempRight32B7  = 0;
  uint16_t fan32BD        = 0x00FFU;
  uint8_t  air32CD        = 0U;
  uint8_t  recirc32CF     = 1U;
  uint8_t  econ32D0       = 0U;
  uint8_t  seatLeft32D3   = 0U;
  uint8_t  seatRight32D4  = 0U;
  uint8_t  rdef32D5       = 0U;

  // Recorded MSCAN0 window TX counters for verification
  uint32_t txRollDownCnt  = 0U;
  uint32_t txKeepAlive3E  = 0U;
  uint32_t txReleaseCnt   = 0U;
  uint8_t  lastRollByte3  = 0U; // 0x20 LHD vs 0x08 RHD
};

inline uint8_t computeAccPanelSigSim(const Acc2StageSimState &s) {
  uint8_t b = s.accOn32B4;
  b = static_cast<uint8_t>(b + static_cast<uint8_t>(s.tempLeft32B5 & 0xFF));
  b = static_cast<uint8_t>(b << 1U);
  b = static_cast<uint8_t>(b + static_cast<uint8_t>(s.tempRight32B7 & 0xFF));
  b = static_cast<uint8_t>(b + static_cast<uint8_t>(s.fan32BD & 0xFFU));
  b = static_cast<uint8_t>(b << 1U);
  b = static_cast<uint8_t>(b + s.air32CD + s.recirc32CF + s.econ32D0 + s.seatLeft32D3 + s.seatRight32D4 + (s.rdef32D5 & 1U));
  return b;
}

inline void applyAccClimateStageSim(const GunkModOptionBlock &opt, bool isStage2,
                                    bool rhd23A9, bool srsPassOcc2393, Acc2StageSimState &s) {
  const uint8_t tempCode = isStage2 ? opt.param4 : opt.param1;
  const uint8_t fanAir   = isStage2 ? opt.param5 : opt.param2;
  const uint8_t sw       = isStage2 ? opt.param6 : opt.param3;

  s.accOn32B4 = 1U;
  if (tempCode == 1U) {
    s.tempLeft32B5 = -7; s.tempRight32B7 = -7;
  } else if (tempCode >= 29U) {
    s.tempLeft32B5 = 7;  s.tempRight32B7 = 7;
  } else if (tempCode >= 2U) {
    int off = ((static_cast<int>(tempCode) - 2) >> 1) - 6;
    if (off > 6) off = 6;
    s.tempLeft32B5  = static_cast<int16_t>(off);
    s.tempRight32B7 = static_cast<int16_t>(off);
  }

  static constexpr uint8_t kFanBars[8] = {0, 1, 2, 3, 4, 5, 6, 8};
  const uint8_t fanNib = static_cast<uint8_t>(fanAir & 0x0FU);
  if (fanNib == 8U) {
    s.fan32BD = 0x00FFU;
  } else if (fanNib < 8U) {
    s.fan32BD = kFanBars[fanNib];
  }

  static constexpr uint8_t kAirCd[7] = {0, 1, 5, 4, 6, 2, 0};
  const uint8_t airNib = static_cast<uint8_t>((fanAir >> 4U) & 0x0FU);
  if (airNib >= 1U && airNib <= 6U) {
    s.air32CD = kAirCd[airNib];
  }

  const uint8_t acBits = static_cast<uint8_t>(sw & 0x03U);
  if (acBits == 0U)      s.econ32D0 = 2U;
  else if (acBits == 1U) s.econ32D0 = 0U;

  const uint8_t recBits = static_cast<uint8_t>((sw >> 2U) & 0x03U);
  if (recBits == 0U)      s.recirc32CF = 1U;
  else if (recBits == 1U) s.recirc32CF = 2U;

  if (!isStage2) {
    if ((sw & 0x10U) != 0U) s.rdef32D5 |= 0x01U; else s.rdef32D5 &= static_cast<uint8_t>(~0x01U);
    const uint8_t bars = static_cast<uint8_t>((sw >> 5U) & 0x03U);
    if (rhd23A9) {
      s.seatRight32D4 = bars;
      if ((opt.flags & kAccOptFlagAutoPassSrs070) != 0U && srsPassOcc2393) s.seatLeft32D3 = bars;
    } else {
      s.seatLeft32D3 = bars;
      if ((opt.flags & kAccOptFlagAutoPassSrs070) != 0U && srsPassOcc2393) s.seatRight32D4 = bars;
    }
  } else {
    const uint8_t rd = static_cast<uint8_t>((sw >> 4U) & 0x03U);
    if (rd == 0U)      s.rdef32D5 &= static_cast<uint8_t>(~0x01U);
    else if (rd == 1U) s.rdef32D5 |= 0x01U;
    const uint8_t st = static_cast<uint8_t>((sw >> 6U) & 0x03U);
    if (st >= 1U) {
      const uint8_t bars = static_cast<uint8_t>(st - 1U);
      if (rhd23A9) {
        s.seatRight32D4 = bars;
        if ((opt.flags & kAccOptFlagAutoPassSrs070) != 0U && srsPassOcc2393) s.seatLeft32D3 = bars;
      } else {
        s.seatLeft32D3 = bars;
        if ((opt.flags & kAccOptFlagAutoPassSrs070) != 0U && srsPassOcc2393) s.seatRight32D4 = bars;
      }
    }
  }
}

inline void evalAcc2StageEngineTick(const GunkModOptionBlock &opt,
                                    uint8_t ign2391,
                                    uint8_t vbat239A,
                                    uint8_t flapCal286E,
                                    uint8_t diagAct28F4,
                                    uint16_t rpm239D,
                                    uint16_t speedKph10_239F,
                                    uint8_t coolantValid23A2,
                                    uint8_t coolantRaw23A3,
                                    bool rhd23A9,
                                    bool srsPassOcc2393,
                                    Acc2StageSimState &s) {
  auto countMaskBits = [](uint8_t m) -> uint32_t {
    uint32_t c = 0U;
    for (int i = 0; i < 4; ++i) if ((m & (1U << i)) != 0U) c++;
    return c;
  };

  // 1. Always service active window roll-down / dual 02 AE 00 release first!
  if (s.winState == 2U) {
    s.txReleaseCnt += countMaskBits(s.winActiveMask);
    s.winState = 0U;
  } else if (s.winState == 1U) {
    const bool ignOff = ((ign2391 & 0x0CU) == 0U) && (rpm239D == 0U);
    const bool spdTrip = ((opt.flags & kAccOptFlagParkedOnlyWin) != 0U)
                           ? (speedKph10_239F != 0U)
                           : (speedKph10_239F >= 241U);
    bool done = ignOff || spdTrip;
    if (!done) {
      if (s.winRemTicks > 0U) s.winRemTicks--;
      if (s.winRemTicks == 0U) done = true;
    }
    if (done) {
      s.txReleaseCnt += countMaskBits(s.winActiveMask);
      s.winState = 2U; // Armed for mandatory 2nd 02 AE 00 release frame on next tick
    } else {
      s.winKeepCnt++;
      if ((s.winKeepCnt & 0x03U) == 0U) {
        s.txKeepAlive3E += countMaskBits(s.winActiveMask);
      }
    }
  }

  // 2. Master enable & key-off / RPM==0 reset
  if ((opt.mod_id_en & 0x80U) == 0U || (opt.flags & 0x03U) == 0U) {
    s.phase = 0U; s.timerTicks = 0U;
    return;
  }
  if (rpm239D == 0U) {
    if ((ign2391 & 0x0CU) == 0U || s.phase <= 1U) {
      s.phase = 0U; s.timerTicks = 0U;
    } else {
      s.timerTicks++;
      if (s.timerTicks >= 10U) { s.phase = 0U; s.timerTicks = 0U; }
    }
    return;
  }

  const bool coolantOk = ((coolantValid23A2 & 0x04U) == 0U) && (coolantRaw23A3 != 0U) && (coolantRaw23A3 != 0xFFU);
  const bool safetyOk  = (vbat239A >= 0x78U) && (flapCal286E == 0U) && (diagAct28F4 == 0U);

  auto triggerStage2 = [&]() {
    applyAccClimateStageSim(opt, true, rhd23A9, srsPassOcc2393, s);
    const uint8_t wm = static_cast<uint8_t>(opt.param7 & 0x07U);
    const uint8_t dm = static_cast<uint8_t>((opt.param7 >> 3U) & 0x0FU);
    const bool spdOk = ((opt.flags & kAccOptFlagParkedOnlyWin) != 0U)
                         ? (speedKph10_239F == 0U)
                         : (speedKph10_239F < 241U);
    if (wm >= 1U && wm <= 4U && dm != 0U && spdOk) {
      static constexpr uint8_t kWinTicks[5] = {0U, 3U, 8U, 15U, 34U};
      s.winRemTicks   = kWinTicks[wm];
      s.winActiveMask = dm;
      s.winKeepCnt    = 0U;
      s.winState      = 1U;
      s.lastRollByte3 = rhd23A9 ? 0x08U : 0x20U;
      s.txRollDownCnt += countMaskBits(dm);
    }
    s.panelSig   = computeAccPanelSigSim(s);
    s.timerTicks = 0U;
    s.phase      = 3U;
  };

  if (s.phase == 0U) {
    if (rpm239D > 900U) {
      s.panelSig   = computeAccPanelSigSim(s);
      s.timerTicks = 0U;
      s.phase      = 1U;
    }
  } else if (s.phase == 1U) {
    if (rpm239D <= 900U) { s.timerTicks = 0U; return; }
    if ((opt.flags & kAccOptFlagTouchToCancel) != 0U && computeAccPanelSigSim(s) != s.panelSig) {
      s.phase = 3U; return;
    }
    const uint8_t targetDelay = (opt.param8 != 0U) ? opt.param8 : 30U;
    if (s.timerTicks < targetDelay) {
      s.timerTicks++;
      return;
    }
    if (!safetyOk) return;

    if ((opt.flags & (kAccOptFlagStage2Warm | kAccOptFlagSkipStg1IfWarm)) ==
            (kAccOptFlagStage2Warm | kAccOptFlagSkipStg1IfWarm) &&
        coolantOk && coolantRaw23A3 >= opt.param0) {
      triggerStage2();
      return;
    }
    if ((opt.flags & kAccOptFlagStage1Cold) != 0U) {
      applyAccClimateStageSim(opt, false, rhd23A9, srsPassOcc2393, s);
    }
    s.panelSig   = computeAccPanelSigSim(s);
    s.timerTicks = 0U;
    s.phase      = ((opt.flags & kAccOptFlagStage2Warm) != 0U) ? 2U : 3U;
  } else if (s.phase == 2U) {
    s.timerTicks = 0U;
    if ((opt.flags & kAccOptFlagTouchToCancel) != 0U && computeAccPanelSigSim(s) != s.panelSig) {
      s.phase = 3U; return;
    }
    if (!safetyOk || !coolantOk || coolantRaw23A3 < opt.param0) return;
    triggerStage2();
  } else {
    s.timerTicks = 0U;
  }
}

} // namespace gd_studio
