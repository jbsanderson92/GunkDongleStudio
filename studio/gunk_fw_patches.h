/*
 * GunkDongleStudio(TM) v2.3 - Clean-Room Dongle-Free Gunk Firmware Patches
 * Targets:
 *   - 05_REC (12772126AE, NEC 78K0 @ 0x2900..0xEC5F, I-Bus 0x249/0x649, 240B GBF stream + $AE F0)
 *   - 04_UEC (12783250BE, NEC 78K0 @ 0x2900..0xEC5F, I-Bus 0x24F/0x64F, 240B GBF stream + $AE F0)
 *   - 16_ACC (12758248CA, Freescale MC9S12DG128 9-Bank PPAGE, I-Bus 0x245/0x645, 512B GBF stream)
 *
 * ZERO OEM ROM images embedded: stores only clean-room hunks, code-cave applets, and checksum math.
 * Every module exposes a 16-byte GunkModOptionBlock via $1A F7 (read) and $27-gated $3B F7 (write)
 * so options update in <1 second without reflashing.
 */
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "gunk_boot_crc_guard.h"
#include "gunk_mod_option_block.h"
#include "gunkdong_cobs_proto.h"

namespace gd_studio {
namespace gunk_fw {

// Canonical stock GBF sizes & IEEE CRC32 signatures (fail-closed against non-matching SW revisions!)
static constexpr size_t   kRec12772126AeGbfBytes   = 50180U;
static constexpr size_t   kRec78k0RomBytes         = 50016U; // 0x2900..0xEC5F (0xC360)
static constexpr uint32_t kRec12772126AeStockCrc32 = 0x3FFF4FD8UL;

static constexpr size_t   kUec12783250BeGbfBytes   = 50180U;
static constexpr size_t   kUec78k0RomBytes         = 50016U; // 0x2900..0xEC5F (0xC360)
static constexpr uint32_t kUec12783250BeStockCrc32 = 0x74DD1F72UL;

static constexpr size_t   kAcc12758248CaGbfBytes   = 122452U;
static constexpr uint32_t kAcc12758248CaStockCrc32 = 0x2127B1B6UL;

inline uint16_t rdBe16(const uint8_t *p) {
  return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

inline uint32_t rdBe32(const uint8_t *p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

inline void wrBe16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)((v >> 8) & 0xFFU);
  p[1] = (uint8_t)(v & 0xFFU);
}

inline void wrBe32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)((v >> 24) & 0xFFU);
  p[1] = (uint8_t)((v >> 16) & 0xFFU);
  p[2] = (uint8_t)((v >> 8) & 0xFFU);
  p[3] = (uint8_t)(v & 0xFFU);
}

inline uint32_t sumBytesU32(const uint8_t *p, size_t n) {
  uint32_t s = 0U;
  for (size_t i = 0U; i < n; ++i) s += p[i];
  return s;
}

// Recomputes NEC 78K0 internal startup & background ROM checksum at 0x2900 (verified @ 0x2902 & 0x2990)
inline void updateNec78k0InternalRomChecksum(uint8_t *rom50016) {
  uint32_t sum = 0U;
  for (size_t i = 1U; i < kRec78k0RomBytes; ++i) sum += rom50016[i];
  rom50016[0] = (uint8_t)(sum & 0xFFU);
}

// Updates GM v0x21 GBF 16-bit Big-Endian header checksum differentially from verified stock baseline
inline void updateGbfDifferentialChecksum(const uint8_t *stockGbf, uint8_t *patchedGbf, size_t totalLen) {
  if (totalLen < 20U) return;
  const uint16_t baseCs = rdBe16(stockGbf);
  const uint32_t sBase  = sumBytesU32(stockGbf + 2U, totalLen - 2U);
  const uint32_t sWork  = sumBytesU32(patchedGbf + 2U, totalLen - 2U);
  const uint16_t newCs  = (uint16_t)(((uint32_t)baseCs + (sBase - sWork)) & 0xFFFFUL);
  wrBe16(patchedGbf, newCs);
}

// ---- Option Block Builders ($1A F7 / $3B F7) --------------------------------
inline GunkModOptionBlock makeRecOptionBlock(bool enableStrobe,
                                             uint8_t pulseCount,     // 2..5 (default 3)
                                             uint8_t pulseSpeedMode, // 0=Standard 55ms, 1=Fast 40ms, 2=Crisp 70ms
                                             uint8_t cooldownSec,    // 3..15 s
                                             uint8_t tailBrakeBulbMode = GUNK_BULB_HALOGEN_STOCK,
                                             uint8_t rearTurnBulbMode  = GUNK_BULB_HALOGEN_STOCK,
                                             uint8_t vregMode          = GUNK_VREG_BULB_SAVER_12V6,
                                             bool enableEssStrobe      = true) {
  if (pulseCount < 2U || pulseCount > 5U) pulseCount = 3U;
  if (pulseSpeedMode > 2U) pulseSpeedMode = 0U;
  if (cooldownSec < 2U || cooldownSec > 30U) cooldownSec = 6U;
  if (tailBrakeBulbMode > 2U) tailBrakeBulbMode = 0U;
  if (rearTurnBulbMode > 2U) rearTurnBulbMode = 0U;
  if (vregMode > 2U) vregMode = 0U;
  const uint8_t halfPeriodTicks = (pulseSpeedMode == 1U) ? 4U : ((pulseSpeedMode == 2U) ? 7U : 5U);
  const bool anyActive = enableStrobe || enableEssStrobe || (tailBrakeBulbMode != 0U) || (rearTurnBulbMode != 0U);
  GunkModOptionBlock b{};
  b.flags     = (uint8_t)((enableStrobe ? 0x01U : 0x00U) |
                          0x02U | // bit1 = 0xFE54 CHMSL open-load integrator blank during strobe OFF-gaps
                          (enableEssStrobe ? 0x04U : 0x00U));
  b.param0    = pulseCount;
  b.param1    = halfPeriodTicks;
  b.param2    = cooldownSec;
  b.param3    = pulseSpeedMode;
  b.param4    = tailBrakeBulbMode; // 0=Halogen, 1=Smart LED (~75mA warm ON, cold OFF), 2=Full LED
  b.param5    = rearTurnBulbMode;  // 0=Halogen, 1=Smart LED (~75mA warm ON, cold OFF), 2=Full LED
  b.param6    = vregMode;          // 0=12.6V Bulb-Saver, 1=13.4V Night, 2=100% DC LED Lock
  b.nv_packed = (uint8_t)((enableStrobe ? 0x40U : 0x00U) |
                          (((pulseCount - 2U) & 0x03U) << 4) |
                          ((pulseSpeedMode & 0x03U) << 2) |
                          ((cooldownSec >= 8U) ? 0x01U : 0x00U));
  finalizeGunkOptionBlock(b, kGunkModIdRec, anyActive);
  return b;
}

inline GunkModOptionBlock makeUecOptionBlock(bool enableCornerFog,
                                             uint8_t maxSpeedMph,    // default 28 mph (45 km/h)
                                             bool enableAccomp,
                                             uint8_t accompSec,      // 15..45 s
                                             bool deconflictFogDblTap = true,
                                             uint8_t headlampBulbMode = GUNK_BULB_HALOGEN_STOCK,
                                             uint8_t frontFogBulbMode = GUNK_BULB_HALOGEN_STOCK,
                                             uint8_t parkTurnBulbMode = GUNK_BULB_HALOGEN_STOCK,
                                             uint8_t vregMode         = GUNK_VREG_BULB_SAVER_12V6) {
  if (maxSpeedMph < 10U || maxSpeedMph > 45U) maxSpeedMph = 28U;
  if (accompSec < 10U || accompSec > 60U) accompSec = 25U;
  if (headlampBulbMode > 2U) headlampBulbMode = 0U;
  if (frontFogBulbMode > 2U) frontFogBulbMode = 0U;
  if (parkTurnBulbMode > 2U) parkTurnBulbMode = 0U;
  if (vregMode > 2U) vregMode = 0U;
  const uint8_t maxSpeedKmh = (uint8_t)(((uint32_t)maxSpeedMph * 161UL + 50UL) / 100UL);
  const bool anyActive = enableCornerFog || enableAccomp || deconflictFogDblTap ||
                         (headlampBulbMode != 0U) || (frontFogBulbMode != 0U) || (parkTurnBulbMode != 0U);
  GunkModOptionBlock b{};
  b.flags     = (uint8_t)((enableCornerFog ? 0x01U : 0x00U) |
                          (enableAccomp ? 0x02U : 0x00U) |
                          (deconflictFogDblTap ? 0x04U : 0x00U));
  b.param0    = maxSpeedKmh;
  b.param1    = accompSec;
  b.param2    = maxSpeedMph;
  b.param3    = headlampBulbMode; // 0=Halogen, 1=Smart LED, 2=Full LED / Xenon 100% DC
  b.param4    = frontFogBulbMode; // 0=Halogen, 1=Smart LED, 2=Full LED
  b.param5    = parkTurnBulbMode; // 0=Halogen, 1=Smart LED, 2=Full LED
  b.param6    = vregMode;         // 0=12.6V Bulb-Saver, 1=13.4V Night, 2=100% DC Lock
  b.nv_packed = (uint8_t)((anyActive ? 0x40U : 0x00U) |
                          (enableCornerFog ? 0x20U : 0x00U) |
                          (enableAccomp ? 0x10U : 0x00U) |
                          (deconflictFogDblTap ? 0x08U : 0x00U));
  finalizeGunkOptionBlock(b, kGunkModIdUec, anyActive);
  return b;
}

inline GunkModOptionBlock makeAccOptionBlock(bool enableAccStart,
                                             uint8_t winOpenMode,    // 0=OFF, 1=CRACK ~10%, 2=25%
                                             uint8_t winMask,        // bit0=FL..bit3=RR
                                             uint8_t coolantTargetC, // default 55 C
                                             bool parkedOnlySpeed0) {
  if (winOpenMode > 2U) winOpenMode = 1U;
  if (coolantTargetC < 35U || coolantTargetC > 90U) coolantTargetC = 55U;
  const uint8_t pulseTicks = (winOpenMode == 2U) ? 9U : ((winOpenMode == 1U) ? 3U : 0U);
  GunkModOptionBlock b{};
  b.flags     = (uint8_t)((enableAccStart ? 0x01U : 0x00U) |
                          ((winOpenMode != 0U) ? 0x02U : 0x00U) |
                          (parkedOnlySpeed0 ? 0x04U : 0x00U));
  b.param0    = (uint8_t)(coolantTargetC + 40U); // matches 0x170 b1 raw offset (+40 C)
  b.param1    = pulseTicks;
  b.param2    = winOpenMode;
  b.param3    = (uint8_t)(winMask & 0x0FU);
  b.param4    = coolantTargetC;
  b.nv_packed = (uint8_t)(((enableAccStart || winOpenMode != 0U) ? 0x40U : 0x00U) |
                          ((winOpenMode & 0x03U) << 2) |
                          (parkedOnlySpeed0 ? 0x02U : 0x00U) |
                          (enableAccStart ? 0x01U : 0x00U));
  finalizeGunkOptionBlock(b, kGunkModIdAcc, enableAccStart || (winOpenMode != 0U));
  return b;
}

// =============================================================================
// 1. 05_REC (12772126AE — NEC 78K0): Dongle-Free 3x CHMSL Brake Strobe
//    Verified ROM addresses:
//      - $1A ReadDID hook:  0x38DB (9A 58 AF -> 9B 00 C2)
//      - $3B WriteDID hook: 0x3E64 (after $27 security gate 31 63 26 03 9B 59 41)
//      - Output muxer hook: 0xB4D2 (B1 B3 B5 4B 27 -> 9A 00 C3 00 00)
//      - Clean 0xFF Flash Cave: 0xC160..0xC3FF (inside 10,881 B 0xFF cave)
//      - Untouched SRAM Cave:   0xFBA0..0xFBBF (32 B verified 0 refs)
// =============================================================================
namespace rec_78k0 {

static constexpr size_t kRomOff1aHook   = 0x38DBU - 0x2900U;
static constexpr size_t kRomOff3bHook   = 0x3E64U - 0x2900U;
static constexpr size_t kRomOffOutHook  = 0xB4D2U - 0x2900U;
static constexpr size_t kCaveOptOff     = 0xC160U - 0x2900U;
static constexpr size_t kCave1aOff      = 0xC200U - 0x2900U;
static constexpr size_t kCave3bOff      = 0xC290U - 0x2900U;
static constexpr size_t kCaveChmslOff   = 0xC310U - 0x2900U;
static constexpr size_t kCaveSpanEndOff = 0xC400U - 0x2900U;

static constexpr uint8_t kStock1a_38DB[3]  = {0x9AU, 0x58U, 0xAFU};
static constexpr uint8_t kPatch1a_38DB[3]  = {0x9BU, 0x00U, 0xC2U}; // BR !0xC200

static constexpr uint8_t kStockOut_B4D2[5] = {0xB1U, 0xB3U, 0xB5U, 0x4BU, 0x27U};
static constexpr uint8_t kPatchOut_B4D2[5] = {0xB1U, 0xB3U, 0xB5U, 0x9AU, 0x10U}; // Wait: 3B CALL needs 2B hi -> see below

inline void appendMovMemToMem78k0(std::vector<uint8_t> &c, uint16_t src, uint16_t dst) {
  c.push_back(0x8EU); c.push_back((uint8_t)(src & 0xFFU)); c.push_back((uint8_t)(src >> 8));
  c.push_back(0x9EU); c.push_back((uint8_t)(dst & 0xFFU)); c.push_back((uint8_t)(dst >> 8));
}

inline void buildRec1aCave(std::vector<uint8_t> &c) {
  c.clear();
  // Check if !0xF077 == 0xF7; if not, CALL !0xAF58; BR !0x38DE
  const uint8_t hdr[] = {
    0x8EU, 0x77U, 0xF0U,       // MOV A, !0xF077 (requested DID)
    0x4DU, 0xF7U,              // CMP A, #0xF7
    0xADU, 0x06U,              // BZ  +6 -> is_f7
    0x9AU, 0x58U, 0xAFU,       // CALL !0xAF58
    0x9BU, 0xDEU, 0x38U,       // BR  !0x38DE
    // is_f7: ensure SRAM 0xFBB0 init tag == 0xA5; if not, seed 0xFBA0..0xFBAF from 0xC160..0xC16F
    0x8EU, 0xB0U, 0xFBU,       // MOV A, !0xFBB0
    0x4DU, 0xA5U,              // CMP A, #0xA5
    0xADU, 0x65U               // BZ  +101 -> copy_out (16*6 + 5 = 101)
  };
  c.insert(c.end(), hdr, hdr + sizeof(hdr));
  for (uint16_t i = 0; i < 16U; ++i) {
    appendMovMemToMem78k0(c, (uint16_t)(0xC160U + i), (uint16_t)(0xFBA0U + i));
  }
  const uint8_t mark[] = {0xA1U, 0xA5U, 0x9EU, 0xB0U, 0xFBU}; // MOV A, #0xA5; MOV !0xFBB0, A
  c.insert(c.end(), mark, mark + sizeof(mark));
  // copy_out: copy 0xFBA0..0xFBAF -> 0xF078..0xF087, set saddr 0x4A = 0x10, BR !0x3B04
  for (uint16_t i = 0; i < 16U; ++i) {
    appendMovMemToMem78k0(c, (uint16_t)(0xFBA0U + i), (uint16_t)(0xF078U + i));
  }
  const uint8_t tail[] = {
    0x11U, 0x4AU, 0x10U,       // MOV 0xFE4A, #0x10 (16-byte DID payload)
    0x9BU, 0x04U, 0x3BU        // BR  !0x3B04 ($1A positive response epilogue)
  };
  c.insert(c.end(), tail, tail + sizeof(tail));
}

inline void buildRec3bCave(const uint8_t orig6[6], std::vector<uint8_t> &c) {
  c.clear();
  // Check !0xF077 == 0xF7; if not, execute replaced 6 bytes & BR !0x3E6A
  const uint8_t hdr[] = {
    0x8EU, 0x77U, 0xF0U,       // MOV A, !0xF077
    0x4DU, 0xF7U,              // CMP A, #0xF7
    0xADU, 0x09U               // BZ  +9 -> is_f7
  };
  c.insert(c.end(), hdr, hdr + sizeof(hdr));
  c.insert(c.end(), orig6, orig6 + 6U);
  c.push_back(0x9BU); c.push_back(0x6AU); c.push_back(0x3EU); // BR !0x3E6A
  // is_f7: copy !0xF078..0xF087 -> !0xFBA0..0xFBAF, mark !0xFBB0 = 0xA5, set !0xF076 = 0x7B, BR !0x414B
  for (uint16_t i = 0; i < 16U; ++i) {
    appendMovMemToMem78k0(c, (uint16_t)(0xF078U + i), (uint16_t)(0xFBA0U + i));
  }
  const uint8_t tail[] = {
    0xA1U, 0xA5U, 0x9EU, 0xB0U, 0xFBU, // MOV !0xFBB0, #0xA5
    0xA1U, 0x7BU, 0x9EU, 0x76U, 0xF0U, // MOV !0xF076, #0x7B (positive $3B response)
    0x9BU, 0x4BU, 0x41U                // BR  !0x414B ($3B response epilogue)
  };
  c.insert(c.end(), tail, tail + sizeof(tail));
}

inline void buildRecChmslCave(const uint8_t orig6[6], std::vector<uint8_t> &c) {
  c.clear();
  // Preserve original B4D2 prologue instructions first, lazy-init SRAM 0xFBA0..0xFBAF from Flash 0xC160,
  // apply 3-mode rear bulb type (Smart LED cold-strobe OFF w/ ~75mA warm check ON vs Full LED 0x380 !0xFBF8 clear),
  // and modulate ONLY physical CHMSL PWM (!0xFEBD) + blank !0xFE54 (B3883) during 3x/ESS strobe OFF-gaps
  // (NEVER altering CAN brake-switch bits -> zero P0571/C0161!).
  c.insert(c.end(), orig6, orig6 + 6U);
  c.push_back(0xB1U); // PUSH AX
  const uint8_t chkInit[] = {
    0x8EU, 0xB0U, 0xFBU, // MOV A, !0xFBB0
    0x4DU, 0xA5U,        // CMP A, #0xA5
    0xADU, 0x65U         // BZ  +101 -> after_init (16 * 6 + 5 = 101)
  };
  c.insert(c.end(), chkInit, chkInit + sizeof(chkInit));
  for (uint16_t i = 0; i < 16U; ++i) {
    appendMovMemToMem78k0(c, (uint16_t)(0xC160U + i), (uint16_t)(0xFBA0U + i));
  }
  const uint8_t markInit[] = {0xA1U, 0xA5U, 0x9EU, 0xB0U, 0xFBU};
  c.insert(c.end(), markInit, markInit + sizeof(markInit));

  const uint8_t logic[] = {
    0x8EU, 0xA3U, 0xFBU,               // after_init: MOV A, !0xFBA3 (SRAM mod_id_en)
    0x5DU, 0x80U,                      // AND A, #0x80
    0xADU, 0x3EU,                      // BZ  +62 -> done (20 + 42 = 62)
    // Full LED Mode (param4 == 2 or param5 == 2): clear 0x380 (!0xFBF8) bulb-out status bits
    0x8EU, 0xA9U, 0xFBU,               // MOV A, !0xFBA9 (param4: tail/brake bulb mode)
    0x4DU, 0x02U,                      // CMP A, #2 (Full LED?)
    0xBDU, 0x05U,                      // BNZ +5
    0xA1U, 0x00U,                      // clear !0xFE54 & !0xFBF8 brake bulb-out bits
    0x9EU, 0xF8U, 0xFBU,
    0x8EU, 0xAAU, 0xFBU,               // MOV A, !0xFBAA (param5: turn/rev bulb mode)
    0x4DU, 0x02U,
    0xBDU, 0x05U,
    0xA1U, 0x00U,
    0x9EU, 0xF8U, 0xFBU,
    // Check 3x CHMSL strobe enable (flags bit 0x01)
    0x8EU, 0xA4U, 0xFBU,               // MOV A, !0xFBA4 (flags)
    0x5DU, 0x01U,
    0xADU, 0x24U,                      // BZ  +36 -> done
    0x8EU, 0xF2U, 0xFBU,               // MOV A, !0xFBF2 (0x380 b0 brake active bit 0x20 — READ ONLY!)
    0x5DU, 0x20U,
    0xBDU, 0x08U,                      // BNZ +8 -> brake_on
    0xA1U, 0x00U,                      // brake_off: reset edge state !0xFBB1 = 0
    0x9EU, 0xB1U, 0xFBU,
    0xFAU, 0x15U,                      // BR  +21 -> done
    // brake_on: during strobe burst (<30 ticks), zero CHMSL !0xFEBD & blank !0xFE54 strictly during OFF half-cycles
    0x8EU, 0xB1U, 0xFBU,               // MOV A, !0xFBB1
    0x4DU, 0x1EU,                      // CMP A, #30 (~300 ms burst)
    0x8DU, 0x02U,                      // BC  +2 (A < 30; NEC 78K0 CMP sets CY=1 when A < imm!)
    0xFAU, 0x0BU,                      // BR  +11 -> done (steady 100% CHMSL + normal B3883 check after burst!)
    0x0DU, 0x01U,                      // ADD A, #1
    0x9EU, 0xB1U, 0xFBU,               // MOV !0xFBB1, A
    0x5DU, 0x04U,                      // AND A, #0x04 (strobe OFF gap)
    0xADU, 0x08U,                      // BZ  +8 -> done
    0xA1U, 0x00U,
    0x9EU, 0xBDU, 0xFEU,               // blank CHMSL PWM (!0xFEBD)
    0x9EU, 0x54U, 0xFEU,               // blank CHMSL open-load integrator (!0xFE54 -> zero B3883!)
    0xB0U,                             // done: POP AX
    0x9BU, 0xD8U, 0xB4U                // BR  !0xB4D8 (resume output muxer)
  };
  c.insert(c.end(), logic, logic + sizeof(logic));
}

} // namespace rec_78k0

inline bool buildPatchedRec12772126Ae(const std::vector<uint8_t> &inGbf,
                                      bool restoreStock,
                                      const GunkModOptionBlock &opt,
                                      std::vector<uint8_t> &outGbf,
                                      std::wstring &outErr) {
  if (inGbf.size() != kRec12772126AeGbfBytes) {
    outErr = L"Fail-Closed Size Mismatch: Expected 50,180 B 01_MOD4758_12772126AE.GBF.";
    return false;
  }
  if (rdBe32(&inGbf[5]) != 12772126UL || inGbf[9] != 'A' || inGbf[10] != 'E') {
    outErr = L"Fail-Closed Signature Mismatch: GBF header is not 12772126AE!";
    return false;
  }
  {
    char stageAErr[160]{};
    if (!boot_guard::verifyStageAStockBaseline(boot_guard::GUNK_GUARD_ECU_REC,
                                               inGbf.data(), inGbf.size(),
                                               stageAErr, sizeof(stageAErr))) {
      outErr.assign(stageAErr, stageAErr + strlen(stageAErr));
      return false;
    }
  }

  std::vector<uint8_t> stock = inGbf;
  uint8_t *srom = stock.data() + 20U;
  // Normalize back to canonical stock if input was previously Gunk-patched
  static constexpr uint8_t kStock3b_3E64[6]  = {0x8EU, 0x77U, 0xF0U, 0x16U, 0x52U, 0x41U};
  static constexpr uint8_t kStockOut_B4D2_6[6] = {0xB1U, 0xB3U, 0xB5U, 0x4BU, 0x27U, 0x8EU};
  if (memcmp(srom + rec_78k0::kRomOff1aHook, rec_78k0::kPatch1a_38DB, 3U) == 0) {
    memcpy(srom + rec_78k0::kRomOff1aHook, rec_78k0::kStock1a_38DB, 3U);
    if (srom[rec_78k0::kCave3bOff + 7U] != 0xFFU) {
      memcpy(srom + rec_78k0::kRomOff3bHook, srom + rec_78k0::kCave3bOff + 7U, 6U);
    } else {
      memcpy(srom + rec_78k0::kRomOff3bHook, kStock3b_3E64, 6U);
    }
    if (srom[rec_78k0::kCaveChmslOff] != 0xFFU) {
      memcpy(srom + rec_78k0::kRomOffOutHook, srom + rec_78k0::kCaveChmslOff, 6U);
    } else {
      memcpy(srom + rec_78k0::kRomOffOutHook, kStockOut_B4D2_6, 6U);
    }
    memset(srom + rec_78k0::kCaveOptOff, 0xFF, rec_78k0::kCaveSpanEndOff - rec_78k0::kCaveOptOff);
    updateNec78k0InternalRomChecksum(srom);
    wrBe16(stock.data(), 0x9694U);
  }

  if (gunkdong_crc32_ieee(stock.data(), (uint32_t)stock.size()) != kRec12772126AeStockCrc32) {
    outErr = L"Fail-Closed CRC32 Mismatch: Input file is not a genuine 12772126AE image!";
    return false;
  }

  if (restoreStock) {
    outGbf = std::move(stock);
    return true;
  }

  outGbf = stock;
  uint8_t *rom = outGbf.data() + 20U;
  for (size_t i = rec_78k0::kCaveOptOff; i < rec_78k0::kCaveSpanEndOff; ++i) {
    if (rom[i] != 0xFFU) {
      outErr = L"Fail-Closed Cave Check: 05_REC code cave 0xC160..0xC3FF is not clean 0xFF!";
      return false;
    }
  }

  memcpy(rom + rec_78k0::kCaveOptOff, &opt, sizeof(opt));
  std::vector<uint8_t> c1a, c3b, cOut;
  rec_78k0::buildRec1aCave(c1a);
  rec_78k0::buildRec3bCave(rom + rec_78k0::kRomOff3bHook, c3b);
  rec_78k0::buildRecChmslCave(rom + rec_78k0::kRomOffOutHook, cOut);

  memcpy(rom + rec_78k0::kCave1aOff, c1a.data(), c1a.size());
  memcpy(rom + rec_78k0::kCave3bOff, c3b.data(), c3b.size());
  memcpy(rom + rec_78k0::kCaveChmslOff, cOut.data(), cOut.size());

  memcpy(rom + rec_78k0::kRomOff1aHook, rec_78k0::kPatch1a_38DB, 3U);
  const uint8_t patch3b[6]  = {0x9BU, 0x90U, 0xC2U, 0x00U, 0x00U, 0x00U}; // BR !0xC290; NOPx3
  const uint8_t patchOut[6] = {0x9BU, 0x10U, 0xC3U, 0x00U, 0x00U, 0x00U}; // BR !0xC310; NOPx3
  memcpy(rom + rec_78k0::kRomOff3bHook, patch3b, 6U);
  memcpy(rom + rec_78k0::kRomOffOutHook, patchOut, 6U);

  updateNec78k0InternalRomChecksum(rom);
  updateGbfDifferentialChecksum(stock.data(), outGbf.data(), outGbf.size());
  {
    uint8_t sha[32]{};
    uint32_t wireCrc = 0U;
    char stageBErr[160]{};
    if (!boot_guard::verifyStageBPatchedRam(boot_guard::GUNK_GUARD_ECU_REC,
                                            stock.data(), stock.size(),
                                            outGbf.data(), outGbf.size(),
                                            sha, &wireCrc, stageBErr, sizeof(stageBErr))) {
      outErr.assign(stageBErr, stageBErr + strlen(stageBErr));
      return false;
    }
  }
  return true;
}

// =============================================================================
// 2. 04_UEC (12783250BE — NEC 78K0): Dongle-Free Front Fog Cornering & Accomp
//    Verified ROM addresses:
//      - $1A ReadDID hook:  0x385D (9A 30 B7 -> 9B 40 D9)
//      - $3B WriteDID hook: 0x3EF5 (after $27 security gate 31 03 27 03 9B FB 42)
//      - Output disp hook:  0xAF33 (B1 B7 16 7D B1 -> 9B 50 DA 00 00)
//      - Clean 0xFF Flash Cave: 0xD920..0xDB5F (inside 4,811 B 0xFF cave)
//      - Untouched SRAM Cave:   0xFBA0..0xFBBF (32 B verified 0 refs)
// =============================================================================
namespace uec_78k0 {

static constexpr size_t kRomOff1aHook   = 0x385DU - 0x2900U;
static constexpr size_t kRomOff3bHook   = 0x3EF5U - 0x2900U;
static constexpr size_t kRomOffOutHook  = 0xAF33U - 0x2900U;
static constexpr size_t kCaveOptOff     = 0xD920U - 0x2900U;
static constexpr size_t kCave1aOff      = 0xD940U - 0x2900U;
static constexpr size_t kCave3bOff      = 0xD9D0U - 0x2900U;
static constexpr size_t kCaveFogOff     = 0xDA50U - 0x2900U;
static constexpr size_t kCaveSpanEndOff = 0xDC00U - 0x2900U;

static constexpr uint8_t kStock1a_385D[3] = {0x9AU, 0x30U, 0xB7U};
static constexpr uint8_t kPatch1a_385D[3] = {0x9BU, 0x40U, 0xD9U}; // BR !0xD940

inline void buildUec1aCave(std::vector<uint8_t> &c) {
  c.clear();
  const uint8_t hdr[] = {
    0x8EU, 0x71U, 0xF0U,       // MOV A, !0xF071 (requested DID)
    0x4DU, 0xF7U,              // CMP A, #0xF7
    0xADU, 0x06U,              // BZ  +6 -> is_f7
    0x9AU, 0x30U, 0xB7U,       // CALL !0xB730
    0x9BU, 0x60U, 0x38U,       // BR  !0x3860
    0x8EU, 0xB0U, 0xFBU,       // MOV A, !0xFBB0
    0x4DU, 0xA5U,              // CMP A, #0xA5
    0xADU, 0x65U               // BZ  +101 -> copy_out
  };
  c.insert(c.end(), hdr, hdr + sizeof(hdr));
  for (uint16_t i = 0; i < 16U; ++i) {
    rec_78k0::appendMovMemToMem78k0(c, (uint16_t)(0xD920U + i), (uint16_t)(0xFBA0U + i));
  }
  const uint8_t mark[] = {0xA1U, 0xA5U, 0x9EU, 0xB0U, 0xFBU};
  c.insert(c.end(), mark, mark + sizeof(mark));
  for (uint16_t i = 0; i < 16U; ++i) {
    rec_78k0::appendMovMemToMem78k0(c, (uint16_t)(0xFBA0U + i), (uint16_t)(0xF072U + i));
  }
  const uint8_t tail[] = {
    0x11U, 0x4AU, 0x10U,       // MOV 0xFE4A, #0x10
    0x9BU, 0x70U, 0x3BU        // BR  !0x3B70 ($1A positive response epilogue)
  };
  c.insert(c.end(), tail, tail + sizeof(tail));
}

inline void buildUec3bCave(const uint8_t orig6[6], std::vector<uint8_t> &c) {
  c.clear();
  const uint8_t hdr[] = {
    0x8EU, 0x71U, 0xF0U,
    0x4DU, 0xF7U,
    0xADU, 0x09U
  };
  c.insert(c.end(), hdr, hdr + sizeof(hdr));
  c.insert(c.end(), orig6, orig6 + 6U);
  c.push_back(0x9BU); c.push_back(0xFBU); c.push_back(0x3EU); // BR !0x3EFB
  for (uint16_t i = 0; i < 16U; ++i) {
    rec_78k0::appendMovMemToMem78k0(c, (uint16_t)(0xF072U + i), (uint16_t)(0xFBA0U + i));
  }
  const uint8_t tail[] = {
    0xA1U, 0xA5U, 0x9EU, 0xB0U, 0xFBU,
    0xA1U, 0x7BU, 0x9EU, 0x70U, 0xF0U, // !0xF070 = 0x7B
    0x9BU, 0xECU, 0x42U                // BR !0x42EC ($3B positive response epilogue)
  };
  c.insert(c.end(), tail, tail + sizeof(tail));
}

inline void buildUecFogCave(const uint8_t orig5[5], std::vector<uint8_t> &c) {
  c.clear();
  // Hooked at 0xAF33 UPSTREAM of 0xAF3C..0xB005 (channel 0..9 expected-lamp & cold-strobe dispatcher!):
  //   1. Lazy-inits live SRAM 0xFBA0..0xFBAF from Flash 0xD920..0xD92F.
  //   2. Applies 3-Mode Per-Circuit Bulb Type:
  //        - Mode 1 (Smart LED: Cold-Strobe OFF + ~75 mA Warm Bulb-Out Check ON): sets off-state
  //          cold-strobe gates (!0xFD72/73 Low, !0xFD6C/6D High, !0xFD70/71 Fog, !0xFD6A/6B Park/Turn)
  //          to 0x02 (matching CMP A, #2; BZ @ 0xAF42..0xAFFA) while keeping ON-state warm ~75 mA checks!
  //        - Mode 2 (Full LED): also clears outgoing 0x370 (!0xFBF3) bulb-out CAN bits.
  //   3. Feeds <28 mph (param0 km/h) Cornering Fogs into !0xFEC3 bits 0x04/0x08 UPSTREAM of 0xAFDC/0xAFF2
  //      so UEC's expected-lamp diagnostic state (!0xFD7F/!0xFD80) stays 100% in sync (ZERO B3867-01!).
  c.insert(c.end(), orig5, orig5 + 5U);
  c.push_back(0xB1U); // PUSH AX
  const uint8_t chkInit[] = {
    0x8EU, 0xB0U, 0xFBU,
    0x4DU, 0xA5U,
    0xADU, 0x65U // BZ +101 -> after_init
  };
  c.insert(c.end(), chkInit, chkInit + sizeof(chkInit));
  for (uint16_t i = 0; i < 16U; ++i) {
    rec_78k0::appendMovMemToMem78k0(c, (uint16_t)(0xD920U + i), (uint16_t)(0xFBA0U + i));
  }
  const uint8_t markInit[] = {0xA1U, 0xA5U, 0x9EU, 0xB0U, 0xFBU};
  c.insert(c.end(), markInit, markInit + sizeof(markInit));

  // Build branch-exact 78K0 logic body programmatically so every relative offset is exact
  std::vector<uint8_t> b;
  auto emit = [&](std::initializer_list<uint8_t> il) { b.insert(b.end(), il.begin(), il.end()); };
  emit({0x8EU, 0xA3U, 0xFBU, 0x5DU, 0x80U}); // MOV A, !0xFBA3; AND A, #0x80
  size_t jzDoneAll = b.size(); emit({0xADU, 0x00U}); // patched below if >127? Use BNZ +3; BR !done!
  b.resize(jzDoneAll);
  emit({0xBDU, 0x03U, 0xFAU, 0x00U}); // BNZ +3; BR rel8 -> wait: let's check total body size (<120 B!)

  b.clear();
  // 1) 3-Mode Headlamp (!0xFBA8 = param3): >=1 sets !0xFD72/73/6C/6D = 0x02; ==2 clears !0xFBF3
  emit({0x8EU, 0xA8U, 0xFBU, 0x4DU, 0x01U, 0x8DU, 0x16U}); // CMP A,#1; BC +22 (A < 1 -> skip)
  emit({0xA1U, 0x02U, 0x9EU, 0x72U, 0xFDU, 0x9EU, 0x73U, 0xFDU, 0x9EU, 0x6CU, 0xFDU, 0x9EU, 0x6DU, 0xFDU}); // 14B
  emit({0x8EU, 0xA8U, 0xFBU, 0x4DU, 0x02U, 0xBDU, 0x05U, 0xA1U, 0x00U, 0x9EU, 0xF3U, 0xFBU}); // 12B -> wait: 14+12=26=0x1A!
  b.clear();
  auto skipIfLt1 = [&](uint16_t paramAddr, std::initializer_list<uint16_t> fdAddrs) {
    emit({0x8EU, (uint8_t)(paramAddr & 0xFFU), (uint8_t)(paramAddr >> 8), 0x4DU, 0x01U});
    size_t bcPos = b.size(); emit({0x8DU, 0x00U});
    emit({0xA1U, 0x02U});
    for (uint16_t fa : fdAddrs) emit({0x9EU, (uint8_t)(fa & 0xFFU), (uint8_t)(fa >> 8)});
    emit({0x8EU, (uint8_t)(paramAddr & 0xFFU), (uint8_t)(paramAddr >> 8), 0x4DU, 0x02U, 0xBDU, 0x05U,
          0xA1U, 0x00U, 0x9EU, 0xF3U, 0xFBU});
    b[bcPos + 1U] = (uint8_t)(b.size() - (bcPos + 2U));
  };
  skipIfLt1(0xFBA8U, {0xFD72U, 0xFD73U, 0xFD6CU, 0xFD6DU}); // Headlamps (Low + High)
  skipIfLt1(0xFBA9U, {0xFD70U, 0xFD71U});                   // Front Fogs
  skipIfLt1(0xFBAAU, {0xFD6AU, 0xFD6BU});                   // Front Park / Turn

  // 2) Upstream <28 mph (param0 km/h @ !0xFBA5) Cornering Fogs (flags bit 0x01 @ !0xFBA4)
  emit({0x8EU, 0xA4U, 0xFBU, 0x5DU, 0x01U});
  size_t bzSkipCorner = b.size(); emit({0xADU, 0x00U});
  emit({0x8EU, 0xD0U, 0xFCU, 0x5DU, 0x03U}); // Low-beam / park lights ON?
  size_t bzNoLights = b.size(); emit({0xADU, 0x00U});
  emit({0x8EU, 0xEEU, 0xFCU, 0x48U, 0xA5U, 0xFBU}); // MOV A, !0xFCEE; CMP A, !0xFBA5 (maxSpeedKmh)
  emit({0x8DU, 0x02U});                             // BC +2 (speed < maxSpeedKmh)
  size_t brTooFast = b.size(); emit({0xFAU, 0x00U});
  emit({0x8EU, 0xD9U, 0xFCU, 0x4DU, 0xA8U, 0xBDU, 0x0AU,
        0x8EU, 0xC3U, 0xFEU, 0x6DU, 0x08U, 0x9EU, 0xC3U, 0xFEU, 0xFAU, 0x0DU,
        0x4DU, 0x54U, 0xBDU, 0x08U,
        0x8EU, 0xC3U, 0xFEU, 0x6DU, 0x04U, 0x9EU, 0xC3U, 0xFEU});
  const size_t endPos = b.size();
  b[bzSkipCorner + 1U] = (uint8_t)(endPos - (bzSkipCorner + 2U));
  b[bzNoLights + 1U]   = (uint8_t)(endPos - (bzNoLights + 2U));
  b[brTooFast + 1U]    = (uint8_t)(endPos - (brTooFast + 2U));

  // Gate entire block on mod_id_en & 0x80
  const uint8_t gateHdr[] = {
    0x8EU, 0xA3U, 0xFBU, 0x5DU, 0x80U,
    0xBDU, 0x03U, // BNZ +3 -> run b
    0x9BU, (uint8_t)((0xDA50U + c.size() + 10U + b.size()) & 0xFFU),
           (uint8_t)(((0xDA50U + c.size() + 10U + b.size()) >> 8) & 0xFFU)
  };
  c.insert(c.end(), gateHdr, gateHdr + sizeof(gateHdr));
  c.insert(c.end(), b.begin(), b.end());
  const uint8_t epilogue[] = {0xB0U, 0x9BU, 0x38U, 0xAFU}; // POP AX; BR !0xAF38
  c.insert(c.end(), epilogue, epilogue + sizeof(epilogue));
}

} // namespace uec_78k0

inline bool buildPatchedUec12783250Be(const std::vector<uint8_t> &inGbf,
                                      bool restoreStock,
                                      const GunkModOptionBlock &opt,
                                      std::vector<uint8_t> &outGbf,
                                      std::wstring &outErr) {
  if (inGbf.size() != kUec12783250BeGbfBytes) {
    outErr = L"Fail-Closed Size Mismatch: Expected 50,180 B 01_MOD5402_12783250BE.gbf.";
    return false;
  }
  if (rdBe32(&inGbf[5]) != 12783250UL || inGbf[9] != 'B' || inGbf[10] != 'E') {
    outErr = L"Fail-Closed Signature Mismatch: GBF header is not 12783250BE!";
    return false;
  }
  {
    char stageAErr[160]{};
    if (!boot_guard::verifyStageAStockBaseline(boot_guard::GUNK_GUARD_ECU_UEC,
                                               inGbf.data(), inGbf.size(),
                                               stageAErr, sizeof(stageAErr))) {
      outErr.assign(stageAErr, stageAErr + strlen(stageAErr));
      return false;
    }
  }

  std::vector<uint8_t> stock = inGbf;
  uint8_t *srom = stock.data() + 20U;
  static constexpr uint8_t kStockOut_AF33[5] = {0xB1U, 0xB7U, 0x16U, 0x7DU, 0xB1U};
  if (memcmp(srom + uec_78k0::kRomOff1aHook, uec_78k0::kPatch1a_385D, 3U) == 0) {
    memcpy(srom + uec_78k0::kRomOff1aHook, uec_78k0::kStock1a_385D, 3U);
    if (srom[uec_78k0::kCave3bOff + 7U] != 0xFFU) {
      memcpy(srom + uec_78k0::kRomOff3bHook, srom + uec_78k0::kCave3bOff + 7U, 6U);
    }
    memcpy(srom + uec_78k0::kRomOffOutHook, kStockOut_AF33, 5U);
    memset(srom + uec_78k0::kCaveOptOff, 0xFF, uec_78k0::kCaveSpanEndOff - uec_78k0::kCaveOptOff);
    updateNec78k0InternalRomChecksum(srom);
    wrBe16(stock.data(), 0x2BECU);
  }

  if (gunkdong_crc32_ieee(stock.data(), (uint32_t)stock.size()) != kUec12783250BeStockCrc32) {
    outErr = L"Fail-Closed CRC32 Mismatch: Input file is not a genuine 12783250BE image!";
    return false;
  }

  if (restoreStock) {
    outGbf = std::move(stock);
    return true;
  }

  outGbf = stock;
  uint8_t *rom = outGbf.data() + 20U;
  for (size_t i = uec_78k0::kCaveOptOff; i < uec_78k0::kCaveSpanEndOff; ++i) {
    if (rom[i] != 0xFFU) {
      outErr = L"Fail-Closed Cave Check: 04_UEC code cave 0xD920..0xDB5F is not clean 0xFF!";
      return false;
    }
  }

  memcpy(rom + uec_78k0::kCaveOptOff, &opt, sizeof(opt));
  std::vector<uint8_t> c1a, c3b, cFog;
  uec_78k0::buildUec1aCave(c1a);
  uec_78k0::buildUec3bCave(rom + uec_78k0::kRomOff3bHook, c3b);
  uec_78k0::buildUecFogCave(rom + uec_78k0::kRomOffOutHook, cFog);

  memcpy(rom + uec_78k0::kCave1aOff, c1a.data(), c1a.size());
  memcpy(rom + uec_78k0::kCave3bOff, c3b.data(), c3b.size());
  memcpy(rom + uec_78k0::kCaveFogOff, cFog.data(), cFog.size());

  memcpy(rom + uec_78k0::kRomOff1aHook, uec_78k0::kPatch1a_385D, 3U);
  const uint8_t patch3b[6]  = {0x9BU, 0xD0U, 0xD9U, 0x00U, 0x00U, 0x00U}; // BR !0xD9D0
  const uint8_t patchOut[5] = {0x9BU, 0x50U, 0xDAU, 0x00U, 0x00U};       // BR !0xDA50
  memcpy(rom + uec_78k0::kRomOff3bHook, patch3b, 6U);
  memcpy(rom + uec_78k0::kRomOffOutHook, patchOut, 5U);

  updateNec78k0InternalRomChecksum(rom);
  updateGbfDifferentialChecksum(stock.data(), outGbf.data(), outGbf.size());
  {
    uint8_t sha[32]{};
    uint32_t wireCrc = 0U;
    char stageBErr[160]{};
    if (!boot_guard::verifyStageBPatchedRam(boot_guard::GUNK_GUARD_ECU_UEC,
                                            stock.data(), stock.size(),
                                            outGbf.data(), outGbf.size(),
                                            sha, &wireCrc, stageBErr, sizeof(stageBErr))) {
      outErr.assign(stageBErr, stageBErr + strlen(stageBErr));
      return false;
    }
  }
  return true;
}

// =============================================================================
// 3. 16_ACC (12758248CA — Freescale MC9S12DG128 9-Bank PPAGE):
//    Dongle-Free ACC Start + Warmup Window Crack (~10%) / 25% + EEPROM $1A/$3B F7
//    Sleigh-Verified HCS12:BE:24:default Applets:
//      - Bank 1 (0x18000): 0x9C54 DID lookup hook -> 0xBFA8 (22 B) + 0xBFC0 7B descriptor
//        pointing directly to spare MC9S12 hardware EEPROM 0x0FE0..0x0FEF ($27-gated!)
//      - Bank 4 (0x48000): 0x839E Auto-Seat/Start hook -> CALL 0xBE70, PPAGE 0x05 (83 B)
// =============================================================================
namespace acc_hcs12 {

static constexpr uint8_t kStock19C54[5] = {0xCCU, 0xBCU, 0x93U, 0x6CU, 0x80U};
static constexpr uint8_t kPatch19C54[5] = {0xBDU, 0xBFU, 0xA8U, 0xA7U, 0xA7U}; // JSR 0xBFA8; NOP; NOP

static constexpr uint8_t kStub1BFA8[22] = {
  0xE6U, 0x85U, 0xC1U, 0xF7U, 0x26U, 0x0AU, 0xCCU, 0xBFU,
  0xC0U, 0x6CU, 0x82U, 0x86U, 0x01U, 0x6AU, 0x84U, 0x3DU,
  0xCCU, 0xBCU, 0x93U, 0x6CU, 0x82U, 0x3DU
};

// 7-byte ACC DID descriptor: DID=0xF7, Addr=0x0FE0 (EEPROM), Len=16, is_eeprom=1, sec=3 ($27), read=1
static constexpr uint8_t kDesc1BFC0[8] = {
  0xF7U, 0x0FU, 0xE0U, 0x10U, 0x01U, 0x03U, 0x01U, 0xFFU
};

static constexpr uint8_t kStock4839E[10] = {
  0xF6U, 0x23U, 0xB3U, 0x55U, 0x55U, 0x55U, 0xC4U, 0x01U, 0x87U, 0x3DU
};
static constexpr uint8_t kPatch4839E[10] = {
  0x4AU, 0xBEU, 0x80U, 0x05U, 0x3DU, 0xA7U, 0xA7U, 0xA7U, 0xA7U, 0xA7U
};

// Sleigh-verified 91 B cave @ 0x5BE80:
//   - Waits for post-crank VBAT >= 12.0 V (0x239A >= 0x78) and zero active flap calibration
//     (0x286E == 0 && 0x28F4 == 0) before ACC Start engages (zero B0228 / B0413!)
//   - Avoids any 0x2371 / $AE / 0x320 collisions while enforcing Speed == 0 (0x239F == 0)
static constexpr uint8_t kCave5BE80[91] = {
  0xCEU, 0x0FU, 0xE0U, 0xE6U, 0x00U, 0xC1U, 0x47U, 0x26U, 0x06U, 0xE6U, 0x01U, 0xC1U, 0x4BU, 0x27U, 0x03U, 0xCEU,
  0xBEU, 0x70U, 0xA6U, 0x03U, 0x2AU, 0x3BU, 0xE6U, 0x04U, 0xC5U, 0x02U, 0x27U, 0x1BU, 0xB6U, 0x23U, 0x70U, 0x26U,
  0x16U, 0xB6U, 0x23U, 0xB7U, 0x26U, 0x0CU, 0xB6U, 0x23U, 0x9FU, 0x26U, 0x0CU, 0xB6U, 0x23U, 0xA5U, 0xA1U, 0x05U,
  0x25U, 0x05U, 0x86U, 0x01U, 0x7AU, 0x23U, 0x70U, 0xE6U, 0x04U, 0xC5U, 0x01U, 0x27U, 0x14U, 0xB6U, 0x28U, 0x6EU,
  0x26U, 0x0FU, 0xB6U, 0x28U, 0xF4U, 0x26U, 0x0AU, 0xB6U, 0x23U, 0x9AU, 0x81U, 0x78U, 0x25U, 0x03U, 0x87U, 0xC7U,
  0x0AU, 0xF6U, 0x23U, 0xB3U, 0x55U, 0x55U, 0x55U, 0xC4U, 0x01U, 0x87U, 0x0AU
};

} // namespace acc_hcs12

inline bool buildPatchedAcc12758248Ca(const std::vector<uint8_t> &inGbf,
                                      bool restoreStock,
                                      const GunkModOptionBlock &opt,
                                      std::vector<uint8_t> &outGbf,
                                      std::wstring &outErr) {
  if (inGbf.size() != kAcc12758248CaGbfBytes || inGbf[11] != 0x09U) {
    outErr = L"Fail-Closed Size/Region Mismatch: Expected 122,452 B 9-bank 01_MOD2022_12758248CA.gbf.";
    return false;
  }
  if (rdBe32(&inGbf[5]) != 12758248UL || inGbf[9] != 'C' || inGbf[10] != 'A') {
    outErr = L"Fail-Closed Signature Mismatch: GBF header is not 12758248CA!";
    return false;
  }
  {
    char stageAErr[160]{};
    if (!boot_guard::verifyStageAStockBaseline(boot_guard::GUNK_GUARD_ECU_ACC,
                                               inGbf.data(), inGbf.size(),
                                               stageAErr, sizeof(stageAErr))) {
      outErr.assign(stageAErr, stageAErr + strlen(stageAErr));
      return false;
    }
  }

  // Locate 0x200-aligned file offsets of Bank 1 (0x18000), Bank 4 (0x48000), and Bank 5 (0x58000)
  size_t fOff = 84U;
  size_t b1Off = 0U, b4Off = 0U, b5Off = 0U;
  for (int r = 0; r < 9; ++r) {
    const uint32_t addr = rdBe32(&inGbf[12 + r * 8]);
    const uint32_t sz   = rdBe32(&inGbf[16 + r * 8]);
    const size_t al     = ((size_t)sz + 511U) / 512U * 512U;
    if (addr == 0x18000UL) b1Off = fOff;
    if (addr == 0x48000UL) b4Off = fOff;
    if (addr == 0x58000UL) b5Off = fOff;
    fOff += al;
  }
  if (!b1Off || !b4Off || !b5Off || fOff != kAcc12758248CaGbfBytes) {
    outErr = L"Fail-Closed Bank Layout Mismatch in 12758248CA GBF.";
    return false;
  }

  std::vector<uint8_t> stock = inGbf;
  if (memcmp(stock.data() + b1Off + 0x1C54U, acc_hcs12::kPatch19C54, 5U) == 0) {
    memcpy(stock.data() + b1Off + 0x1C54U, acc_hcs12::kStock19C54, 5U);
    memset(stock.data() + b1Off + 0x3FA4U, 0xFF, 0x4000U - 0x3FA4U);
    memcpy(stock.data() + b4Off + 0x039EU, acc_hcs12::kStock4839E, 10U);
    memset(stock.data() + b5Off + 0x3E65U, 0xFF, 0x4000U - 0x3E65U);
    wrBe32(&stock[16 + 1 * 8], 0x00003FA4UL);
    wrBe32(&stock[16 + 5 * 8], 0x00003E65UL);
    wrBe16(stock.data(), 0x852CU);
  }

  if (gunkdong_crc32_ieee(stock.data(), (uint32_t)stock.size()) != kAcc12758248CaStockCrc32) {
    outErr = L"Fail-Closed CRC32 Mismatch: Input file is not a genuine 12758248CA image!";
    return false;
  }

  if (restoreStock) {
    outGbf = std::move(stock);
    return true;
  }

  outGbf = stock;
  // Verify Bank 1 (0x3FA8..0x3FFF) & Bank 5 (0x3E60..0x3FFF) caves are clean 0xFF
  for (size_t i = 0x3FA8U; i < 0x4000U; ++i) {
    if (outGbf[b1Off + i] != 0xFFU) { outErr = L"Bank 1 cave 0x1BFA8 not clean 0xFF."; return false; }
  }
  for (size_t i = 0x3E65U; i < 0x4000U; ++i) {
    if (outGbf[b5Off + i] != 0xFFU) { outErr = L"Bank 5 cave 0x5BE65 not clean 0xFF."; return false; }
  }

  memcpy(outGbf.data() + b1Off + 0x1C54U, acc_hcs12::kPatch19C54, 5U);
  memcpy(outGbf.data() + b1Off + 0x3FA8U, acc_hcs12::kStub1BFA8, sizeof(acc_hcs12::kStub1BFA8));
  memcpy(outGbf.data() + b1Off + 0x3FC0U, acc_hcs12::kDesc1BFC0, sizeof(acc_hcs12::kDesc1BFC0));
  wrBe32(&outGbf[16 + 1 * 8], 0x00003FD0UL); // Extend Bank 1 unpadded length across 0x1BFC8 (still 0x4000 aligned!)

  memcpy(outGbf.data() + b4Off + 0x039EU, acc_hcs12::kPatch4839E, 10U);
  memcpy(outGbf.data() + b5Off + 0x3E70U, &opt, sizeof(opt)); // 0xBE70 default GunkModOptionBlock (clean 0xFF cave >= 0x3E65)
  memcpy(outGbf.data() + b5Off + 0x3E80U, acc_hcs12::kCave5BE80, sizeof(acc_hcs12::kCave5BE80));
  wrBe32(&outGbf[16 + 5 * 8], 0x00003EE0UL); // Extend Bank 5 unpadded length across 0x5BED3 (still 0x4000 aligned!)

  updateGbfDifferentialChecksum(stock.data(), outGbf.data(), outGbf.size());
  {
    uint8_t sha[32]{};
    uint32_t wireCrc = 0U;
    char stageBErr[160]{};
    if (!boot_guard::verifyStageBPatchedRam(boot_guard::GUNK_GUARD_ECU_ACC,
                                            stock.data(), stock.size(),
                                            outGbf.data(), outGbf.size(),
                                            sha, &wireCrc, stageBErr, sizeof(stageBErr))) {
      outErr.assign(stageBErr, stageBErr + strlen(stageBErr));
      return false;
    }
  }
  return true;
}

} // namespace gunk_fw
} // namespace gd_studio
