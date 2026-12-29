/*
 * GunkDongleStudio(TM) v2.4.5 - Shared 16-Byte GunkModOptionBlock ($1A F7 / $3B F7)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace gd_studio {

static constexpr uint8_t kGunkOptMagic0    = 'G';   // 0x47
static constexpr uint8_t kGunkOptMagic1    = 'K';   // 0x4B
static constexpr uint8_t kGunkOptSchemaVer = 0x26U; // v2.4.6 (accepts 0x23..0x26)
static constexpr uint8_t kGunkOptDid       = 0xF7U;

static constexpr uint8_t kGunkModIdCim = 0x03U; // 03_CIM 12842079AA (M16C/6N4)
static constexpr uint8_t kGunkModIdUec = 0x04U; // 04_UEC 12783250BE (NEC 78K0)
static constexpr uint8_t kGunkModIdRec = 0x05U; // 05_REC 12772126AE (NEC 78K0)
static constexpr uint8_t kGunkModIdAcc = 0x16U; // 16_ACC 12758248CA (MC9S12DG128)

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
  CIM_MAUTO_MUTE_ALWAYS     = 1U, // No-ICM mode: always mute mapped wheel buttons on 0x290; shift in M-gate
};

// v2.4.6 PyGhidra-verified CIM -> AW55 TCM (55560822AA @ 0x012950..0x0129EC) Sport & Winter P-Bus 0x380 Drive Mode Selector:
//   - Sport Mode  : 0x380 byte 1 (CIM 0x0690) bit 2 (0x04) -> TCM r4[0x28] -> 0x320 byte 0 bit 6 (0x40 SPORT lamp)
//   - Winter Mode : 0x380 byte 1 (CIM 0x0690) bits 1..0 (0x02) -> TCM r4[0x27] -> 0x320 byte 0 bit 5 (0x20 WINTER lamp)
enum GunkCimTcmDriveBtnMode : uint8_t {
  CIM_TCM_BTN_OFF                   = 0U, // OFF (Stock)
  CIM_TCM_BTN_FOG_2X_SPORT          = 1U, // Fog Double-Tap = Sport
  CIM_TCM_BTN_FOG_2X_SPORT_3X_WINT  = 2U, // Fog 2x = Sport / 3x = Winter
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
};

static constexpr GunkWheelBtnChoice kGunkWheelBtnChoices[13] = {
  {CIM_WBTN_OFF,     L"OFF (Disabled)",          "OFF"},
  {CIM_WBTN_SEEK_UP, L"SEEK >> (Track Up)",      "SEEK>>"},
  {CIM_WBTN_SEEK_DN, L"<< SEEK (Track Down)",    "<<SEEK"},
  {CIM_WBTN_VOL_UP,  L"VOL + (Volume Up)",       "VOL+"},
  {CIM_WBTN_VOL_DN,  L"VOL - (Volume Down)",     "VOL-"},
  {CIM_WBTN_SRC,     L"SRC (Audio Source)",      "SRC"},
  {CIM_WBTN_NXT,     L"NXT (Next Preset)",       "NXT"},
  {CIM_WBTN_VOICE,   L"VOICE (Speech Btn)",      "VOICE"},
  {CIM_WBTN_PHONE,   L"PHONE (Call Btn)",        "PHONE"},
  {CIM_WBTN_SID_UP,  L"SID UP (Right Pad ^)",    "SID_UP"},
  {CIM_WBTN_SID_DN,  L"SID DOWN (Right Pad v)",  "SID_DOWN"},
  {CIM_WBTN_CLR,     L"CLR (Right Pad Clear)",   "CLR"},
  {CIM_WBTN_SET,     L"SET (Right Pad Set)",     "SET"},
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
struct GunkModOptionBlock {
  uint8_t magic0;     // 'G' (0x47)
  uint8_t magic1;     // 'K' (0x4B)
  uint8_t schema_ver; // 0x25 (v2.4.5)
  uint8_t mod_id_en;  // (mod_id & 0x3F) | (master_enable ? 0x80 : 0x00)
  uint8_t flags;      // Module-specific option bitmask
  uint8_t param0;
  uint8_t param1;
  uint8_t param2;
  uint8_t param3;
  uint8_t param4;     // CIM: mauto_up_btn        | REC: tail/brake bulb mode
  uint8_t param5;     // CIM: mauto_dn_btn        | REC: turn/rev bulb mode
  uint8_t param6;     // CIM: mauto_mute_mode     | UEC/REC: voltage reg mode
  uint8_t param7;     // CIM: tcm_drive_mode_btn (0=OFF, 1=Fog2x Sport, 2=Fog2x Sport/3x Winter, 3=Cruise Sport/Winter)
  uint8_t param8;     // CIM: reserved / active preset flags
  uint8_t nv_packed;  // bit7=0 valid single-byte NVM mirror where applicable
  uint8_t crc8;       // (sum(bytes[0..14]) + 0x5A) & 0xFF
};
#pragma pack(pop)

static_assert(sizeof(GunkModOptionBlock) == 16, "GunkModOptionBlock must be 16 bytes");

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

inline GunkModOptionBlock makeDefaultCimOptionBlock(bool enableComfort,
                                                    uint8_t flashes,
                                                    uint8_t tapMode,
                                                    bool oppCancel,
                                                    bool hazardCancel = true,
                                                    uint8_t mautoUpBtn = CIM_WBTN_OFF,
                                                    uint8_t mautoDnBtn = CIM_WBTN_OFF,
                                                    uint8_t mautoMuteMode = CIM_MAUTO_MUTE_MGATE_AUTO,
                                                    bool enableNoIcm = false,
                                                    bool enableTelem5Hz = false,
                                                    uint8_t tcmDriveBtnMode = CIM_TCM_BTN_OFF,
                                                    bool enableDriveChime = true) {
  if (flashes < 3U || flashes > 7U) flashes = 3U;
  if (tapMode > 2U) tapMode = 0U;
  if (tcmDriveBtnMode > 3U) tcmDriveBtnMode = 0U;
  if (mautoUpBtn != CIM_WBTN_OFF && mautoUpBtn == mautoDnBtn) {
    mautoDnBtn = CIM_WBTN_OFF; // Enforce Up != Down
  }
  const bool mautoEn = (mautoUpBtn != CIM_WBTN_OFF || mautoDnBtn != CIM_WBTN_OFF) && (mautoUpBtn != mautoDnBtn);
  const uint8_t tapTicks = (tapMode == 1U) ? 25U : ((tapMode == 2U) ? 45U : 35U);
  GunkModOptionBlock b{};
  b.flags     = static_cast<uint8_t>((enableComfort ? 0x01U : 0x00U) |
                                     (oppCancel ? 0x02U : 0x00U) |
                                     (hazardCancel ? 0x04U : 0x00U) |
                                     (mautoEn ? 0x08U : 0x00U) |
                                     ((tcmDriveBtnMode != 0U) ? 0x10U : 0x00U));
  b.param0    = flashes;
  b.param1    = tapTicks;
  b.param2    = tapMode;
  b.param3    = static_cast<uint8_t>((enableNoIcm ? 0x01U : 0x00U) |
                                     (enableTelem5Hz ? 0x02U : 0x00U) |
                                     (enableDriveChime ? 0x04U : 0x00U)); // No-ICM & 5Hz OFF by default!
  b.param4    = mautoUpBtn;
  b.param5    = mautoDnBtn;
  b.param6    = (mautoMuteMode != 0U) ? 1U : 0U;
  b.param7    = tcmDriveBtnMode;
  b.nv_packed = static_cast<uint8_t>((enableComfort ? 0x40U : 0x00U) |
                                     (((flashes - 3U) & 0x07U) << 3) |
                                     ((tapMode & 0x03U) << 1) |
                                     (oppCancel ? 0x01U : 0x00U)); // bit7 = 0 -> valid
  finalizeGunkOptionBlock(b, kGunkModIdCim, enableComfort);
  return b;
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

// Reference evaluator for v2.4.6 PyGhidra-verified CIM -> AW55 TCM 0x380 Sport (0x04) & Winter (0x02) drive mode bits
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
    io380Byte1 |= 0x04U; // 55560822AA @ 0x012978: 0x380 byte 1 bit 2 -> r4[0x28] Sport Mode
    io380Byte5 |= 0x01U; // 55560822AA @ 0x012954: 0x380 byte 5 bit 0 -> r4[0x29] Validity
  } else if (activeMode == 2U && btnMode != CIM_TCM_BTN_FOG_2X_SPORT) {
    io380Byte1 |= 0x02U; // 55560822AA @ 0x0129A0: 0x380 byte 1 bits 1..0 == 2 -> r4[0x27] Winter Mode
    io380Byte5 |= 0x01U;
  }
}

} // namespace gd_studio
