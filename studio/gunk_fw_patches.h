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
static constexpr uint32_t kBlsRec12764433AdStockCrc32 = 0xFDF00548UL; // 2006-2010 Cadillac BLS 9460 ECU3554 REC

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
                                             uint8_t vregMode         = GUNK_VREG_BULB_SAVER_12V6,
                                             bool enableR5RemoteStart = false) { // MUST DEFAULT OFF (false)!
  if (maxSpeedMph < 10U || maxSpeedMph > 45U) maxSpeedMph = 28U;
  if (accompSec < 10U || accompSec > 60U) accompSec = 25U;
  if (headlampBulbMode > 2U) headlampBulbMode = 0U;
  if (frontFogBulbMode > 2U) frontFogBulbMode = 0U;
  if (parkTurnBulbMode > 2U) parkTurnBulbMode = 0U;
  if (vregMode > 2U) vregMode = 0U;
  const uint8_t maxSpeedKmh = (uint8_t)(((uint32_t)maxSpeedMph * 161UL + 50UL) / 100UL);
  const bool anyActive = enableCornerFog || enableAccomp || deconflictFogDblTap || enableR5RemoteStart ||
                         (headlampBulbMode != 0U) || (frontFogBulbMode != 0U) || (parkTurnBulbMode != 0U);
  GunkModOptionBlock b{};
  b.flags     = (uint8_t)((enableCornerFog ? kUecOptFlagCornerFog : 0x00U) |
                          (enableAccomp ? kUecOptFlagAccomp : 0x00U) |
                          (deconflictFogDblTap ? kUecOptFlagDeconflictFogTap : 0x00U) |
                          (enableR5RemoteStart ? kUecOptFlagR5RemoteStartEn : 0x00U));
  b.param0    = maxSpeedKmh;
  b.param1    = accompSec;
  b.param2    = maxSpeedMph;
  b.param3    = headlampBulbMode; // 0=Halogen, 1=Smart LED, 2=Full LED / Xenon 100% DC
  b.param4    = frontFogBulbMode; // 0=Halogen, 1=Smart LED, 2=Full LED
  b.param5    = parkTurnBulbMode; // 0=Halogen, 1=Smart LED, 2=Full LED
  b.param6    = vregMode;         // 0=12.6V Bulb-Saver, 1=13.4V Night, 2=100% DC Lock
  b.param7    = enableR5RemoteStart ? kUecOptP7R5ArmMagic : 0x00U; // Double-keyed R5 guard (0x00 default OFF)
  b.nv_packed = (uint8_t)((anyActive ? 0x40U : 0x00U) |
                          (enableCornerFog ? 0x20U : 0x00U) |
                          (enableAccomp ? 0x10U : 0x00U) |
                          (deconflictFogDblTap ? 0x08U : 0x00U) |
                          (enableR5RemoteStart ? 0x04U : 0x00U));
  finalizeGunkOptionBlock(b, kGunkModIdUec, anyActive);
  return b;
}

inline GunkModOptionBlock makeAccOptionBlock(const Acc2StageConfig &cfg) {
  return encodeAcc2StageOptionBlock(cfg);
}

inline GunkModOptionBlock makeAccOptionBlock(bool enableAccStart,
                                             uint8_t winOpenMode,    // 0=OFF, 1=10%, 2=25%, 3=50%, 4=100%
                                             uint8_t winMask,        // bit0=DDM..bit3=RRDM
                                             uint8_t coolantTargetC, // 20..95 C (default 55 C)
                                             bool parkedOnlySpeed0) {
  Acc2StageConfig c{};
  c.masterEnable      = enableAccStart || (winOpenMode != 0U);
  c.enableStage1Cold  = enableAccStart;
  c.enableStage2Warm  = enableAccStart || (winOpenMode != 0U);
  c.parkedOnlyWindows = parkedOnlySpeed0;
  c.winMode           = (winOpenMode <= 4U) ? winOpenMode : 1U;
  c.winDoorMask       = (winMask & 0x0FU) ? static_cast<uint8_t>(winMask & 0x0FU) : 0x03U;
  c.coolantTargetC    = (coolantTargetC >= 20U && coolantTargetC <= 95U) ? coolantTargetC : 55U;
  return encodeAcc2StageOptionBlock(c);
}

// =============================================================================
// 1. 05_REC (12772126AE — NEC 78K0): Dongle-Free 3x CHMSL Brake Strobe
//    Verified ROM addresses:
//      - $1A ReadDID hook:  0x38DB (9A 58 AF -> 9B 00 C2)
//      - $3B WriteDID hook: 0x3E65 (5B exact boundary after 31 63 26 03 9B 59 41: 9A 58 AF 5D 0C -> 9B 90 C2 00 00)
//      - Output muxer hook: 0xB4D2 (B1 B3 B5 4B 27 -> 9B 10 C3 00 00)
//      - Clean 0xFF Flash Cave: 0xC160..0xC47F (inside 10,881 B 0xFF cave)
//      - Untouched SRAM Cave:   0xFBA0..0xFBBF (32 B verified 0 refs)
// =============================================================================
namespace rec_78k0 {

static constexpr size_t kRomOff1aHook     = 0x38DBU - 0x2900U;
static constexpr size_t kRomOff3bPre62    = 0x3E62U - 0x2900U; // 9B 59 41 (BR !0x4159) + 5B hook @ 0x3E65 + AD 03 @ 0x3E6A
static constexpr size_t kRomOff3bHook     = 0x3E65U - 0x2900U; // Exact 5-byte instruction boundary (CALL !0xAF58; AND A,#0x0C)
static constexpr size_t kRomOffOutHook    = 0xB4D2U - 0x2900U;
static constexpr size_t kCaveOptOff       = 0xC160U - 0x2900U; // 0xC160..0xC16F (16 B)
static constexpr size_t kCave1aOff        = 0xC200U - 0x2900U; // 0xC200..0xC246 (71 B)
static constexpr size_t kCave3bOff        = 0xC290U - 0x2900U; // 0xC290..0xC2BF (48 B)
static constexpr size_t kCaveChmslOff     = 0xC310U - 0x2900U; // 0xC310..0xC37D (110 B)
static constexpr size_t kCaveSpanEndOff   = 0xC480U - 0x2900U; // Verified pure 0xFF through 0xC4FF

static constexpr uint8_t kStock1a_38DB[3]  = {0x9AU, 0x58U, 0xAFU};
static constexpr uint8_t kPatch1a_38DB[3]  = {0x9BU, 0x00U, 0xC2U}; // BR !0xC200

static constexpr uint8_t kStock3bRegion_3E62[10] = {
  0x9BU, 0x59U, 0x41U,             // 0x3E62: BR !0x4159 (untouched by 5B hook @ 0x3E65)
  0x9AU, 0x58U, 0xAFU, 0x5DU, 0x0CU, // 0x3E65: CALL !0xAF58; AND A, #0x0C (5B hook site)
  0xADU, 0x03U                     // 0x3E6A: BZ +3
};

static constexpr uint8_t kStockOut_B4D2[5] = {0xB1U, 0xB3U, 0xB5U, 0x4BU, 0x27U};
static constexpr uint8_t kPatchOut_B4D2[5] = {0x9BU, 0x10U, 0xC3U, 0x00U, 0x00U}; // BR !0xC310; NOP; NOP (5B exact boundary before 0xB4D7 8E FB FC!)

// Compact 20-byte NEC 78K0 16-byte memory copy loop (preserves BC, DE, HL; clobbers only A):
//   B3                   PUSH BC
//   B5                   PUSH DE
//   B7                   PUSH HL
//   16 <src_lo> <src_hi> MOVW HL, #src
//   14 <dst_lo> <dst_hi> MOVW DE, #dst
//   A3 10                MOV  B, #0x10
//   87 95 86 84 8B FA    loop: MOV A,[HL]; MOV [DE],A; INCW HL; INCW DE; DBNZ B, $-6
//   B6 B4 B2             POP  HL; POP DE; POP BC
inline void appendCopy16Loop78k0(std::vector<uint8_t> &c, uint16_t src, uint16_t dst) {
  const uint8_t seq[20] = {
    0xB3U, 0xB5U, 0xB7U,
    0x16U, static_cast<uint8_t>(src & 0xFFU), static_cast<uint8_t>(src >> 8U),
    0x14U, static_cast<uint8_t>(dst & 0xFFU), static_cast<uint8_t>(dst >> 8U),
    0xA3U, 0x10U,
    0x87U, 0x95U, 0x86U, 0x84U, 0x8BU, 0xFAU,
    0xB6U, 0xB4U, 0xB2U
  };
  c.insert(c.end(), seq, seq + sizeof(seq));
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
    0xADU, 0x19U               // BZ  +25 -> copy_out (20B copy loop + 5B mark = 25)
  };
  c.insert(c.end(), hdr, hdr + sizeof(hdr));
  appendCopy16Loop78k0(c, 0xC160U, 0xFBA0U);
  const uint8_t mark[] = {0xA1U, 0xA5U, 0x9EU, 0xB0U, 0xFBU}; // MOV A, #0xA5; MOV !0xFBB0, A
  c.insert(c.end(), mark, mark + sizeof(mark));
  // copy_out: copy 0xFBA0..0xFBAF -> 0xF078..0xF087, set saddr 0x4A = 0x10, BR !0x3B04
  appendCopy16Loop78k0(c, 0xFBA0U, 0xF078U);
  const uint8_t tail[] = {
    0x11U, 0x4AU, 0x10U,       // MOV 0xFE4A, #0x10 (16-byte DID payload)
    0x9BU, 0x04U, 0x3BU        // BR  !0x3B04 ($1A positive response epilogue)
  };
  c.insert(c.end(), tail, tail + sizeof(tail));
}

inline void buildRec3bCave(const uint8_t orig5[5], std::vector<uint8_t> &c) {
  c.clear();
  // Check !0xF077 == 0xF7; if not, execute replaced 5 bytes (CALL !0xAF58; AND A,#0x0C, preserving Z!) & BR !0x3E6A
  const uint8_t hdr[] = {
    0x8EU, 0x77U, 0xF0U,       // MOV A, !0xF077
    0x4DU, 0xF7U,              // CMP A, #0xF7
    0xADU, 0x08U               // BZ  +8 -> is_f7 (5B orig5 + 3B BR !0x3E6A = 8)
  };
  c.insert(c.end(), hdr, hdr + sizeof(hdr));
  c.insert(c.end(), orig5, orig5 + 5U);
  c.push_back(0x9BU); c.push_back(0x6AU); c.push_back(0x3EU); // BR !0x3E6A (AD 03 = BZ +3)
  // is_f7: copy !0xF078..0xF087 -> !0xFBA0..0xFBAF, mark !0xFBB0 = 0xA5, set !0xF076 = 0x7B, BR !0x4147
  // (0x4147: CALL !0x598E sets 2B resp len !0xFB0E=2, then falls into 0x414A: MOV A,!0xF076; CMP A,#0x7B)
  appendCopy16Loop78k0(c, 0xF078U, 0xFBA0U);
  const uint8_t tail[] = {
    0xA1U, 0xA5U, 0x9EU, 0xB0U, 0xFBU, // MOV !0xFBB0, #0xA5
    0xA1U, 0x7BU, 0x9EU, 0x76U, 0xF0U, // MOV !0xF076, #0x7B (positive $3B response)
    0x9BU, 0x47U, 0x41U                // BR  !0x4147 (exact $3B positive response epilogue boundary!)
  };
  c.insert(c.end(), tail, tail + sizeof(tail));
}

inline void buildRecChmslCave(const uint8_t orig5[5], std::vector<uint8_t> &c) {
  c.clear();
  // Preserve original 5-byte 0xB4D2..0xB4D6 prologue (B1 B3 B5 4B 27; 0xB4D7 begins 8E FB FC MOV A,!0xFCFB),
  // lazy-init SRAM 0xFBA0..0xFBAF from Flash 0xC160, apply 3-mode rear bulb type, and modulate ONLY
  // physical CHMSL PWM (!0xFEBD) + blank !0xFE54 (B3883) during 3x/ESS strobe OFF-gaps.
  c.insert(c.end(), orig5, orig5 + 5U);
  c.push_back(0xB1U); // PUSH AX
  const uint8_t chkInit[] = {
    0x8EU, 0xB0U, 0xFBU, // MOV A, !0xFBB0
    0x4DU, 0xA5U,        // CMP A, #0xA5
    0xADU, 0x19U         // BZ  +25 -> after_init (20B copy loop + 5B mark = 25)
  };
  c.insert(c.end(), chkInit, chkInit + sizeof(chkInit));
  appendCopy16Loop78k0(c, 0xC160U, 0xFBA0U);
  const uint8_t markInit[] = {0xA1U, 0xA5U, 0x9EU, 0xB0U, 0xFBU};
  c.insert(c.end(), markInit, markInit + sizeof(markInit));

  std::vector<uint8_t> b;
  auto emit = [&](std::initializer_list<uint8_t> il) { b.insert(b.end(), il.begin(), il.end()); };
  emit({0x8EU, 0xA3U, 0xFBU, 0x5DU, 0x80U}); // MOV A, !0xFBA3; AND A, #0x80
  const size_t bzDis = b.size(); emit({0xADU, 0x00U}); // BZ -> done
  // Full LED Mode (param4 == 2 or param5 == 2): clear 0x380 (!0xFBF8) bulb-out status bits
  emit({0x8EU, 0xA9U, 0xFBU, 0x4DU, 0x02U, 0xBDU, 0x05U, 0xA1U, 0x00U, 0x9EU, 0xF8U, 0xFBU});
  emit({0x8EU, 0xAAU, 0xFBU, 0x4DU, 0x02U, 0xBDU, 0x05U, 0xA1U, 0x00U, 0x9EU, 0xF8U, 0xFBU});
  // Check 3x CHMSL strobe enable (flags bit 0x01)
  emit({0x8EU, 0xA4U, 0xFBU, 0x5DU, 0x01U});
  const size_t bzNoStrobe = b.size(); emit({0xADU, 0x00U}); // BZ -> done
  emit({0x8EU, 0xF2U, 0xFBU, 0x5DU, 0x20U});                // MOV A, !0xFBF2 (0x380 b0 brake active 0x20)
  const size_t bnzBrakeOn = b.size(); emit({0xBDU, 0x00U}); // BNZ -> brake_on
  emit({0xA1U, 0x00U, 0x9EU, 0xB1U, 0xFBU});                // brake_off: !0xFBB1 = 0
  const size_t brBrakeOffDone = b.size(); emit({0xFAU, 0x00U}); // BR -> done
  const size_t lblBrakeOn = b.size();
  emit({0x8EU, 0xB1U, 0xFBU, 0x4DU, 0x1EU, 0x8DU, 0x02U});  // CMP A, #30; BC +2
  const size_t brBurstDone = b.size(); emit({0xFAU, 0x00U}); // BR -> done
  emit({0x0DU, 0x01U, 0x9EU, 0xB1U, 0xFBU, 0x5DU, 0x04U});  // ADD A,#1; MOV !0xFBB1,A; AND A,#4
  const size_t bzOnHalf = b.size(); emit({0xADU, 0x00U});   // BZ -> done
  emit({0xA1U, 0x00U, 0x9EU, 0xBDU, 0xFEU, 0x9EU, 0x54U, 0xFEU}); // blank !0xFEBD & !0xFE54
  const size_t lblDone = b.size();
  b[bzDis + 1U]          = static_cast<uint8_t>(lblDone - (bzDis + 2U));
  b[bzNoStrobe + 1U]     = static_cast<uint8_t>(lblDone - (bzNoStrobe + 2U));
  b[bnzBrakeOn + 1U]     = static_cast<uint8_t>(lblBrakeOn - (bnzBrakeOn + 2U));
  b[brBrakeOffDone + 1U] = static_cast<uint8_t>(lblDone - (brBrakeOffDone + 2U));
  b[brBurstDone + 1U]    = static_cast<uint8_t>(lblDone - (brBurstDone + 2U));
  b[bzOnHalf + 1U]       = static_cast<uint8_t>(lblDone - (bzOnHalf + 2U));
  emit({0xB0U, 0x9BU, 0xD7U, 0xB4U}); // done: POP AX; BR !0xB4D7 (exact 3-byte MOV A,!0xFCFB boundary!)
  c.insert(c.end(), b.begin(), b.end());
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
  // (handles both new 5-byte 0x3E65 hook and any prior 6-byte 0x3E64 / 0xB4D2 hooks!)
  if (memcmp(srom + rec_78k0::kRomOff1aHook, rec_78k0::kPatch1a_38DB, 3U) == 0) {
    memcpy(srom + rec_78k0::kRomOff1aHook, rec_78k0::kStock1a_38DB, 3U);
    memcpy(srom + rec_78k0::kRomOff3bPre62, rec_78k0::kStock3bRegion_3E62, sizeof(rec_78k0::kStock3bRegion_3E62));
    memcpy(srom + rec_78k0::kRomOffOutHook, rec_78k0::kStockOut_B4D2, 5U);
    if (srom[rec_78k0::kRomOffOutHook + 5U] != 0x8EU) {
      srom[rec_78k0::kRomOffOutHook + 5U] = 0x8EU; // Restore 0xB4D7 MOV A,!0xFCFB opcode if normalizing prior 6-byte buffer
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
      outErr = L"Fail-Closed Cave Check: 05_REC code cave 0xC160..0xC47F is not clean 0xFF!";
      return false;
    }
  }

  memcpy(rom + rec_78k0::kCaveOptOff, &opt, sizeof(opt));
  std::vector<uint8_t> c1a, c3b, cOut;
  rec_78k0::buildRec1aCave(c1a);
  rec_78k0::buildRec3bCave(rom + rec_78k0::kRomOff3bHook, c3b);
  rec_78k0::buildRecChmslCave(rom + rec_78k0::kRomOffOutHook, cOut);

  if ((rec_78k0::kCaveOptOff + sizeof(opt) > rec_78k0::kCave1aOff) ||
      (rec_78k0::kCave1aOff + c1a.size() > rec_78k0::kCave3bOff) ||
      (rec_78k0::kCave3bOff + c3b.size() > rec_78k0::kCaveChmslOff) ||
      (rec_78k0::kCaveChmslOff + cOut.size() > rec_78k0::kCaveSpanEndOff)) {
    outErr = L"Fail-Closed Cave Layout Guard: 05_REC code caves overlap!";
    return false;
  }

  memcpy(rom + rec_78k0::kCave1aOff, c1a.data(), c1a.size());
  memcpy(rom + rec_78k0::kCave3bOff, c3b.data(), c3b.size());
  memcpy(rom + rec_78k0::kCaveChmslOff, cOut.data(), cOut.size());

  memcpy(rom + rec_78k0::kRomOff1aHook, rec_78k0::kPatch1a_38DB, 3U);
  const uint8_t patch3b[5] = {0x9BU, 0x90U, 0xC2U, 0x00U, 0x00U}; // BR !0xC290; NOPx2 (exact 5B @ 0x3E65..0x3E69)
  memcpy(rom + rec_78k0::kRomOff3bHook, patch3b, 5U);
  memcpy(rom + rec_78k0::kRomOffOutHook, rec_78k0::kPatchOut_B4D2, 5U);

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
// 1b. Cadillac BLS (9460) 05_REC (12764433AD — NEC 78K0 ECU3554):
//     Verified via disassembly:
//       - $1A ReadDID hook : 0x38DB (9A AC AE -> 9B 00 C2; DID @ !0xF073, out @ !0xF074..0xF083, epilogue !0x3B04)
//       - $3B WriteDID hook: 0x3E64 (after 31 63 26 03 9B 59 41; DID @ !0xF073, in @ !0xF074..0xF083, !0xF072=0x7B, !0x414B)
//       - CHMSL muxer hook : 0xB426 (B1 B3 B5 4B 27 -> 9B 10 C3 00 00, returns !0xB42B)
//       - Clean 0xFF Cave  : 0xC160..0xC3FF, Stock GBF CRC32 == 0xFDF00548, hdr CS == 0xC50A
// =============================================================================
inline bool buildPatchedBlsRec12764433Ad(const std::vector<uint8_t> &inGbf,
                                         bool restoreStock,
                                         const GunkModOptionBlock &opt,
                                         std::vector<uint8_t> &outGbf,
                                         std::wstring &outErr) {
  if (inGbf.size() != kRec12772126AeGbfBytes) {
    outErr = L"Fail-Closed Size Mismatch: Expected 50,180 B ECU3554_01_MOD3553_12764433AD.gbf.";
    return false;
  }
  if (rdBe32(&inGbf[5]) != 12764433UL || inGbf[9] != 'A' || inGbf[10] != 'D') {
    outErr = L"Fail-Closed Signature Mismatch: GBF header is not 12764433AD!";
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

  static constexpr size_t  kBlsOff1aHook    = 0x38DBU - 0x2900U;
  static constexpr size_t  kBlsOff3bPre62   = 0x3E62U - 0x2900U;
  static constexpr size_t  kBlsOff3bHook    = 0x3E65U - 0x2900U; // Exact 5B boundary (CALL !0xAEAC; AND A,#0x0C)
  static constexpr size_t  kBlsOffOutHook   = 0xB426U - 0x2900U;
  static constexpr uint8_t kBlsStock1a[3]   = {0x9AU, 0xACU, 0xAEU};
  static constexpr uint8_t kBlsStock3bRegion_3E62[10] = {
    0x9BU, 0x59U, 0x41U,             // 0x3E62: BR !0x4159 (untouched)
    0x9AU, 0xACU, 0xAEU, 0x5DU, 0x0CU, // 0x3E65: CALL !0xAEAC; AND A, #0x0C (5B hook site)
    0xADU, 0x03U                     // 0x3E6A: BZ +3
  };

  std::vector<uint8_t> stock = inGbf;
  uint8_t *srom = stock.data() + 20U;
  if (memcmp(srom + kBlsOff1aHook, rec_78k0::kPatch1a_38DB, 3U) == 0) {
    memcpy(srom + kBlsOff1aHook, kBlsStock1a, 3U);
    memcpy(srom + kBlsOff3bPre62, kBlsStock3bRegion_3E62, sizeof(kBlsStock3bRegion_3E62));
    memcpy(srom + kBlsOffOutHook, rec_78k0::kStockOut_B4D2, 5U);
    memset(srom + rec_78k0::kCaveOptOff, 0xFF, rec_78k0::kCaveSpanEndOff - rec_78k0::kCaveOptOff);
    updateNec78k0InternalRomChecksum(srom);
    wrBe16(stock.data(), 0xC50AU);
  }

  if (gunkdong_crc32_ieee(stock.data(), (uint32_t)stock.size()) != kBlsRec12764433AdStockCrc32) {
    outErr = L"Fail-Closed CRC32 Mismatch: Input file is not a genuine 12764433AD BLS REC image!";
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
      outErr = L"Fail-Closed Cave Check: BLS 05_REC code cave 0xC160..0xC47F is not clean 0xFF!";
      return false;
    }
  }

  std::vector<uint8_t> c1a;
  {
    const uint8_t hdr[] = {
      0x8EU, 0x73U, 0xF0U, 0x4DU, 0xF7U, 0xADU, 0x06U,
      0x9AU, 0xACU, 0xAEU, 0x9BU, 0xDEU, 0x38U,
      0x8EU, 0xB0U, 0xFBU, 0x4DU, 0xA5U, 0xADU, 0x19U
    };
    c1a.insert(c1a.end(), hdr, hdr + sizeof(hdr));
    rec_78k0::appendCopy16Loop78k0(c1a, 0xC160U, 0xFBA0U);
    const uint8_t mark[] = {0xA1U, 0xA5U, 0x9EU, 0xB0U, 0xFBU};
    c1a.insert(c1a.end(), mark, mark + sizeof(mark));
    rec_78k0::appendCopy16Loop78k0(c1a, 0xFBA0U, 0xF074U);
    const uint8_t tail[] = {0x11U, 0x4AU, 0x10U, 0x9BU, 0x04U, 0x3BU};
    c1a.insert(c1a.end(), tail, tail + sizeof(tail));
  }

  std::vector<uint8_t> c3b;
  {
    const uint8_t hdr[] = {0x8EU, 0x73U, 0xF0U, 0x4DU, 0xF7U, 0xADU, 0x08U}; // BZ +8 (5B orig5 + 3B BR !0x3E6A)
    c3b.insert(c3b.end(), hdr, hdr + sizeof(hdr));
    c3b.insert(c3b.end(), rom + kBlsOff3bHook, rom + kBlsOff3bHook + 5U);
    c3b.push_back(0x9BU); c3b.push_back(0x6AU); c3b.push_back(0x3EU); // BR !0x3E6A
    rec_78k0::appendCopy16Loop78k0(c3b, 0xF074U, 0xFBA0U);
    const uint8_t tail[] = {0xA1U, 0xA5U, 0x9EU, 0xB0U, 0xFBU, 0xA1U, 0x7BU, 0x9EU, 0x72U, 0xF0U, 0x9BU, 0x47U, 0x41U};
    c3b.insert(c3b.end(), tail, tail + sizeof(tail));
  }

  std::vector<uint8_t> cOut;
  rec_78k0::buildRecChmslCave(rom + kBlsOffOutHook, cOut);
  if (cOut.size() >= 4U) {
    cOut[cOut.size() - 2U] = 0x2BU;
    cOut[cOut.size() - 1U] = 0xB4U;
  }

  if ((rec_78k0::kCaveOptOff + sizeof(opt) > rec_78k0::kCave1aOff) ||
      (rec_78k0::kCave1aOff + c1a.size() > rec_78k0::kCave3bOff) ||
      (rec_78k0::kCave3bOff + c3b.size() > rec_78k0::kCaveChmslOff) ||
      (rec_78k0::kCaveChmslOff + cOut.size() > rec_78k0::kCaveSpanEndOff)) {
    outErr = L"Fail-Closed Cave Layout Guard: BLS 05_REC code caves overlap!";
    return false;
  }

  memcpy(rom + rec_78k0::kCaveOptOff, &opt, sizeof(opt));
  memcpy(rom + rec_78k0::kCave1aOff, c1a.data(), c1a.size());
  memcpy(rom + rec_78k0::kCave3bOff, c3b.data(), c3b.size());
  memcpy(rom + rec_78k0::kCaveChmslOff, cOut.data(), cOut.size());

  memcpy(rom + kBlsOff1aHook, rec_78k0::kPatch1a_38DB, 3U);
  const uint8_t patch3b[5] = {0x9BU, 0x90U, 0xC2U, 0x00U, 0x00U}; // BR !0xC290; NOPx2 (exact 5B @ 0x3E65..0x3E69)
  memcpy(rom + kBlsOff3bHook, patch3b, 5U);
  memcpy(rom + kBlsOffOutHook, rec_78k0::kPatchOut_B4D2, 5U);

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

inline bool buildPatchedAnyRecGbf(const std::vector<uint8_t> &inGbf,
                                  bool restoreStock,
                                  const GunkModOptionBlock &opt,
                                  std::vector<uint8_t> &outGbf,
                                  std::wstring &outErr) {
  if (inGbf.size() >= 12U && rdBe32(&inGbf[5]) == 12764433UL) {
    return buildPatchedBlsRec12764433Ad(inGbf, restoreStock, opt, outGbf, outErr);
  }
  return buildPatchedRec12772126Ae(inGbf, restoreStock, opt, outGbf, outErr);
}

// =============================================================================
// 2. 04_UEC (12783250BE — NEC 78K0): Dongle-Free Front Fog Cornering & Accomp
//    Verified ROM addresses:
//      - $1A ReadDID hook:  0x385D (9A 30 B7 -> 9B 40 D9)
//      - $3B WriteDID hook: 0x3EF5 (after $27 security gate 31 03 27 03 9B FB 42)
//      - Output disp hook:  0xAF33 (B1 B7 16 7D B1 -> 9B 50 DA 00 00)
//      - Clean 0xFF Flash Cave: 0xD920..0xE17F (inside 4,811 B pure-0xFF cave through 0xEBCF)
//      - Untouched SRAM Cave:   0xFBA0..0xFBBF (32 B verified 0 refs)
// =============================================================================
namespace uec_78k0 {

static constexpr size_t kRomOff1aHook        = 0x385DU - 0x2900U;
static constexpr size_t kRomOff3bHook        = 0x3EF5U - 0x2900U;
static constexpr size_t kRomOffRx24fHook     = 0x8F6AU - 0x2900U; // 3B: 9B 11 90 (BR !0x9011) -> 9B 06 DC (CaveUecR5Rx24F)
static constexpr size_t kRomOffOutHook       = 0xAF33U - 0x2900U;
static constexpr size_t kRomOffRelay10msHook = 0xB2EDU - 0x2900U; // 3B: 9A 20 BC (CALL !0xBC20) -> 9A 09 DC (CaveUecR5Tick10ms)
static constexpr size_t kCaveOptOff          = 0xD920U - 0x2900U;
static constexpr size_t kCave1aOff           = 0xD940U - 0x2900U;
static constexpr size_t kCave3bOff           = 0xD9D0U - 0x2900U;
static constexpr size_t kCaveFogOff          = 0xDA50U - 0x2900U;
static constexpr size_t kCaveR5Off           = 0xDC00U - 0x2900U; // 0xDC00..0xE0B1 (1202 B <= 0xE180: 750ms Watchdog + 32m Hard Cap)
static constexpr size_t kCaveSpanEndOff      = 0xE180U - 0x2900U; // Verified pure 0xFF through 0xEBCF

static constexpr uint8_t kStock1a_385D[3]        = {0x9AU, 0x30U, 0xB7U};
static constexpr uint8_t kPatch1a_385D[3]        = {0x9BU, 0x40U, 0xD9U}; // BR !0xD940
static constexpr uint8_t kStockRx24f_8F6A[3]     = {0x9BU, 0x11U, 0x90U}; // BR !0x9011
static constexpr uint8_t kPatchRx24f_8F6A[3]     = {0x9BU, 0x06U, 0xDCU}; // BR !0xDC06 (CaveUecR5Rx24F)
static constexpr uint8_t kStockRelay10ms_B2ED[3] = {0x9AU, 0x20U, 0xBCU}; // CALL !0xBC20
static constexpr uint8_t kPatchRelay10ms_B2ED[3] = {0x9AU, 0x09U, 0xDCU}; // CALL !0xDC09 (CaveUecR5Tick10ms)
static constexpr uint8_t kStock3bRegion_3EF5[7] = {
  0x9AU, 0x30U, 0xB7U, 0x5DU, 0x0CU, // 0x3EF5..0x3EF9: CALL !0xB730; AND A, #0x0C (exact 5B hook site)
  0xADU, 0x03U                       // 0x3EFA..0x3EFB: BZ +3 (preserved intact in ROM!)
};

// @ 0xDC00..0xE0B1 (1202 B <= 0xE180): NEC 78K0 Fail-Safe Relay R5 (0xFEC6.2) 750ms Hardware Watchdog + 32-Min Hard Ceiling + 2.0s Test
//   +0 (0xDC00): $1A 0xFC 8-byte GunkRemoteStartDiagStatus reader
//   +3 (0xDC03): $27-gated $3B 0xFC 8-byte GunkRemoteStartDiagCmd (2.0s Engine-Off R5 Test / STOP / NOP)
//   +6 (0xDC06): SW-CAN 0x24F [0xFC ...] rolling-seq + CRC-16 cooperative heartbeat receiver (exits to 0x9011 non-FC / 0x92BF FC)
//   +9 (0xDC09): 10 ms (100 Hz) periodic watchdog + 32-min (19,200 x 100ms = 0x4B00) ceiling + atomic SET1/CLR1 0xFEC6.2 clamp
//   Uses verified zero-reference non-stack RAM 0xFE14..0xFE1F (above SP=0xFBEC & .bss=0xFE0A).
static constexpr uint8_t kCaveUecR5Watchdog[1202] = {
  0x9BU, 0x2FU, 0xDDU, 0x9BU, 0xD4U, 0xDDU, 0x9BU, 0x84U, 0xDEU, 0x9BU, 0x82U, 0xDFU, 0xB7U, 0x8EU, 0xB0U, 0xFBU,
  0x4DU, 0xA5U, 0xADU, 0x13U, 0x16U, 0x20U, 0xD9U, 0x14U, 0xA0U, 0xFBU, 0xA3U, 0x10U, 0x87U, 0x95U, 0x86U, 0x84U,
  0x8BU, 0xFAU, 0xA1U, 0xA5U, 0x9EU, 0xB0U, 0xFBU, 0x8EU, 0x1CU, 0xFEU, 0x4DU, 0xA5U, 0xBDU, 0x07U, 0x8EU, 0x1FU,
  0xFEU, 0x4DU, 0x5AU, 0xADU, 0x17U, 0x16U, 0x14U, 0xFEU, 0xA3U, 0x0BU, 0xA1U, 0x00U, 0x97U, 0x86U, 0x8BU, 0xFCU,
  0x2BU, 0xC6U, 0xA1U, 0xA5U, 0x9EU, 0x1CU, 0xFEU, 0xA1U, 0x5AU, 0x9EU, 0x1FU, 0xFEU, 0xB6U, 0xAFU, 0x8EU, 0xA4U,
  0xFBU, 0x5DU, 0x08U, 0xADU, 0x0CU, 0x8EU, 0xACU, 0xFBU, 0x4DU, 0xA5U, 0xBDU, 0x05U, 0xA1U, 0x01U, 0x6DU, 0x01U,
  0xAFU, 0xA1U, 0x00U, 0x5DU, 0x00U, 0xAFU, 0xF0U, 0xC0U, 0x5DU, 0x40U, 0xADU, 0x0BU, 0xF0U, 0x20U, 0x5DU, 0x01U,
  0xBDU, 0x05U, 0xA1U, 0x01U, 0x6DU, 0x01U, 0xAFU, 0xA1U, 0x00U, 0x5DU, 0x00U, 0xAFU, 0x8EU, 0xEEU, 0xFCU, 0x4DU,
  0x00U, 0xADU, 0x05U, 0xA1U, 0x07U, 0x6DU, 0x07U, 0xAFU, 0x8EU, 0xD0U, 0xFCU, 0x5DU, 0x1FU, 0xBDU, 0x0CU, 0x8EU,
  0xD1U, 0xFCU, 0x4DU, 0x00U, 0xBDU, 0x05U, 0xA1U, 0x00U, 0x5DU, 0x00U, 0xAFU, 0xA1U, 0x08U, 0x6DU, 0x08U, 0xAFU,
  0x9AU, 0x7CU, 0xDCU, 0xBDU, 0x05U, 0xA1U, 0x01U, 0x6DU, 0x01U, 0xAFU, 0xA1U, 0x00U, 0x5DU, 0x00U, 0xAFU, 0xB7U,
  0x14U, 0xFFU, 0xFFU, 0xA3U, 0x06U, 0x87U, 0x72U, 0x61U, 0x7DU, 0x75U, 0xA2U, 0x08U, 0x64U, 0x61U, 0x09U, 0x74U,
  0x65U, 0x61U, 0x19U, 0x75U, 0x9DU, 0x08U, 0x64U, 0x7DU, 0x21U, 0x74U, 0x65U, 0x7DU, 0x10U, 0x75U, 0x52U, 0xBDU,
  0xEBU, 0x86U, 0x8BU, 0xE1U, 0xB6U, 0xAEU, 0x06U, 0x61U, 0x4CU, 0xBDU, 0x04U, 0xAEU, 0x07U, 0x61U, 0x4DU, 0xAFU,
  0x2BU, 0xC6U, 0xA1U, 0x00U, 0x9EU, 0x14U, 0xFEU, 0xA1U, 0x00U, 0x9EU, 0x16U, 0xFEU, 0xA1U, 0x00U, 0x9EU, 0x17U,
  0xFEU, 0xA1U, 0x00U, 0x9EU, 0x19U, 0xFEU, 0xA1U, 0x00U, 0x9EU, 0x1AU, 0xFEU, 0xA1U, 0x00U, 0x9EU, 0x1BU, 0xFEU,
  0xA1U, 0x00U, 0x9EU, 0x1EU, 0xFEU, 0xAFU, 0x2BU, 0xC6U, 0x9EU, 0x18U, 0xFEU, 0xA1U, 0x00U, 0x9EU, 0x16U, 0xFEU,
  0xA1U, 0x00U, 0x9EU, 0x17U, 0xFEU, 0xA1U, 0x00U, 0x9EU, 0x1AU, 0xFEU, 0xA1U, 0x00U, 0x9EU, 0x1BU, 0xFEU, 0xA1U,
  0x00U, 0x9EU, 0x1EU, 0xFEU, 0x8EU, 0x14U, 0xFEU, 0x5DU, 0x80U, 0x6DU, 0x03U, 0x9EU, 0x14U, 0xFEU, 0xAFU, 0xB3U,
  0xB5U, 0xB7U, 0x9AU, 0x0CU, 0xDCU, 0x8EU, 0x14U, 0xFEU, 0x5DU, 0x03U, 0x9EU, 0x72U, 0xF0U, 0xA2U, 0x00U, 0x9AU,
  0x4EU, 0xDCU, 0xADU, 0x04U, 0x62U, 0x6DU, 0x01U, 0x72U, 0xF0U, 0xC6U, 0x5DU, 0x04U, 0xADU, 0x04U, 0x62U, 0x6DU,
  0x02U, 0x72U, 0x9AU, 0x66U, 0xDCU, 0xADU, 0x04U, 0x62U, 0x6DU, 0x04U, 0x72U, 0x8EU, 0x1DU, 0xFBU, 0x4DU, 0x70U,
  0x8DU, 0x04U, 0x62U, 0x6DU, 0x08U, 0x72U, 0x9AU, 0xA0U, 0xDCU, 0xADU, 0x04U, 0x62U, 0x6DU, 0x10U, 0x72U, 0x8EU,
  0x16U, 0xFEU, 0x4DU, 0x00U, 0xADU, 0x04U, 0x62U, 0x6DU, 0x20U, 0x72U, 0x8EU, 0x17U, 0xFEU, 0x4DU, 0x00U, 0xADU,
  0x04U, 0x62U, 0x6DU, 0x40U, 0x72U, 0x8EU, 0x14U, 0xFEU, 0x5DU, 0x80U, 0xADU, 0x04U, 0x62U, 0x6DU, 0x80U, 0x72U,
  0x62U, 0x9EU, 0x73U, 0xF0U, 0x8EU, 0x18U, 0xFEU, 0x9EU, 0x74U, 0xF0U, 0x8EU, 0x17U, 0xFEU, 0x4DU, 0x00U, 0xBDU,
  0x03U, 0x8EU, 0x16U, 0xFEU, 0x9EU, 0x75U, 0xF0U, 0x8EU, 0x1AU, 0xFEU, 0x9EU, 0x76U, 0xF0U, 0x8EU, 0x1BU, 0xFEU,
  0x9EU, 0x77U, 0xF0U, 0x8EU, 0x1DU, 0xFBU, 0x9EU, 0x78U, 0xF0U, 0x16U, 0x72U, 0xF0U, 0xA3U, 0x07U, 0xA2U, 0x5AU,
  0x87U, 0x61U, 0x0AU, 0x72U, 0x86U, 0x8BU, 0xF9U, 0x62U, 0x9EU, 0x79U, 0xF0U, 0xB6U, 0xB4U, 0xB2U, 0x11U, 0x4AU,
  0x08U, 0x9BU, 0x70U, 0x3BU, 0xB3U, 0xB5U, 0xB7U, 0x9AU, 0x0CU, 0xDCU, 0x16U, 0x72U, 0xF0U, 0x87U, 0x4DU, 0x47U,
  0xADU, 0x03U, 0x9BU, 0x79U, 0xDEU, 0xAEU, 0x01U, 0x4DU, 0x52U, 0xADU, 0x03U, 0x9BU, 0x79U, 0xDEU, 0x9AU, 0xAFU,
  0xDCU, 0xADU, 0x03U, 0x9BU, 0x79U, 0xDEU, 0xAEU, 0x02U, 0x4DU, 0x00U, 0xADU, 0x67U, 0x4DU, 0x02U, 0xBDU, 0x0AU,
  0x9AU, 0xE0U, 0xDCU, 0xA1U, 0x0DU, 0x9EU, 0x18U, 0xFEU, 0xFAU, 0x59U, 0x4DU, 0x03U, 0xBDU, 0x60U, 0x8EU, 0x14U,
  0xFEU, 0x5DU, 0x83U, 0xBDU, 0x64U, 0x9AU, 0x66U, 0xDCU, 0xBDU, 0x07U, 0xA1U, 0x05U, 0x9EU, 0x18U, 0xFEU, 0xFAU,
  0x58U, 0x9AU, 0x7CU, 0xDCU, 0xADU, 0x05U, 0x9EU, 0x18U, 0xFEU, 0xFAU, 0x4EU, 0x8EU, 0x1DU, 0xFBU, 0x4DU, 0x70U,
  0x9DU, 0x07U, 0xA1U, 0x09U, 0x9EU, 0x18U, 0xFEU, 0xFAU, 0x40U, 0xA1U, 0x00U, 0x9EU, 0x16U, 0xFEU, 0xA1U, 0xC8U,
  0x9EU, 0x17U, 0xFEU, 0xA1U, 0x00U, 0x9EU, 0x18U, 0xFEU, 0xA1U, 0x00U, 0x9EU, 0x19U, 0xFEU, 0xA1U, 0x00U, 0x9EU,
  0x1AU, 0xFEU, 0xA1U, 0x00U, 0x9EU, 0x1BU, 0xFEU, 0xA1U, 0x00U, 0x9EU, 0x1EU, 0xFEU, 0xA1U, 0x06U, 0x9EU, 0x14U,
  0xFEU, 0x2AU, 0xC6U, 0xB6U, 0xB4U, 0xB2U, 0xA1U, 0x7BU, 0x9EU, 0x70U, 0xF0U, 0x9BU, 0xECU, 0x42U, 0xB6U, 0xB4U,
  0xB2U, 0xA1U, 0x31U, 0x9AU, 0x7AU, 0x61U, 0x9BU, 0xECU, 0x42U, 0xB6U, 0xB4U, 0xB2U, 0xA1U, 0x22U, 0x9AU, 0x7AU,
  0x61U, 0x9BU, 0xECU, 0x42U, 0x87U, 0x4DU, 0xFCU, 0xADU, 0x05U, 0x5DU, 0xF0U, 0x9BU, 0x11U, 0x90U, 0xB3U, 0xB5U,
  0x9AU, 0x0CU, 0xDCU, 0xAEU, 0x02U, 0x4DU, 0x00U, 0xBDU, 0x03U, 0x9BU, 0x7DU, 0xDFU, 0x9AU, 0xAFU, 0xDCU, 0xADU,
  0x03U, 0x9BU, 0x7DU, 0xDFU, 0xAEU, 0x01U, 0x4DU, 0x03U, 0xADU, 0x14U, 0x4DU, 0x04U, 0xBDU, 0x20U, 0x9AU, 0xE0U,
  0xDCU, 0xAEU, 0x02U, 0x9EU, 0x15U, 0xFEU, 0xA1U, 0x00U, 0x9EU, 0x18U, 0xFEU, 0x9BU, 0x7DU, 0xDFU, 0x9AU, 0xE0U,
  0xDCU, 0xAEU, 0x02U, 0x9EU, 0x15U, 0xFEU, 0xA1U, 0x0DU, 0x9EU, 0x18U, 0xFEU, 0x9BU, 0x7DU, 0xDFU, 0x9AU, 0x4EU,
  0xDCU, 0xBDU, 0x0BU, 0x9AU, 0xE0U, 0xDCU, 0xA1U, 0x01U, 0x9EU, 0x18U, 0xFEU, 0x9BU, 0x7DU, 0xDFU, 0x8EU, 0x14U,
  0xFEU, 0x5DU, 0x80U, 0xADU, 0x08U, 0xA1U, 0x0FU, 0x9AU, 0x06U, 0xDDU, 0x9BU, 0x7DU, 0xDFU, 0x9AU, 0x66U, 0xDCU,
  0xBDU, 0x08U, 0xA1U, 0x05U, 0x9AU, 0x06U, 0xDDU, 0x9BU, 0x7DU, 0xDFU, 0xAEU, 0x01U, 0x4DU, 0x01U, 0xBDU, 0x55U,
  0x9AU, 0x7CU, 0xDCU, 0xADU, 0x06U, 0x9AU, 0x06U, 0xDDU, 0x9BU, 0x7DU, 0xDFU, 0x8EU, 0x1DU, 0xFBU, 0x4DU, 0x70U,
  0x9DU, 0x08U, 0xA1U, 0x09U, 0x9AU, 0x06U, 0xDDU, 0x9BU, 0x7DU, 0xDFU, 0x8EU, 0x14U, 0xFEU, 0x5DU, 0x03U, 0x4DU,
  0x01U, 0xADU, 0x0FU, 0xA1U, 0x00U, 0x9EU, 0x19U, 0xFEU, 0xA1U, 0x00U, 0x9EU, 0x1AU, 0xFEU, 0xA1U, 0x00U, 0x9EU,
  0x1BU, 0xFEU, 0xAEU, 0x02U, 0x9EU, 0x15U, 0xFEU, 0xA1U, 0x00U, 0x9EU, 0x17U, 0xFEU, 0xA1U, 0x00U, 0x9EU, 0x1EU,
  0xFEU, 0xA1U, 0x4BU, 0x9EU, 0x16U, 0xFEU, 0xA1U, 0x05U, 0x9EU, 0x14U, 0xFEU, 0xA1U, 0x00U, 0x9EU, 0x18U, 0xFEU,
  0x2AU, 0xC6U, 0x9BU, 0x7DU, 0xDFU, 0x4DU, 0x02U, 0xBDU, 0x24U, 0x8EU, 0x14U, 0xFEU, 0x5DU, 0x03U, 0x4DU, 0x01U,
  0xBDU, 0x1BU, 0xAEU, 0x02U, 0x28U, 0x15U, 0xFEU, 0x51U, 0x4DU, 0x08U, 0x9DU, 0x11U, 0xAEU, 0x02U, 0x9EU, 0x15U,
  0xFEU, 0xA1U, 0x4BU, 0x9EU, 0x16U, 0xFEU, 0xA1U, 0x05U, 0x9EU, 0x14U, 0xFEU, 0x2AU, 0xC6U, 0xB4U, 0xB2U, 0x9BU,
  0xBFU, 0x92U, 0xB1U, 0xB3U, 0xB5U, 0xB7U, 0x9AU, 0x0CU, 0xDCU, 0x8EU, 0x14U, 0xFEU, 0x5DU, 0x03U, 0x4DU, 0x02U,
  0xBDU, 0x57U, 0x9AU, 0x66U, 0xDCU, 0xADU, 0x36U, 0x9AU, 0x7CU, 0xDCU, 0xBDU, 0x38U, 0x8EU, 0x1DU, 0xFBU, 0x4DU,
  0x5AU, 0x9DU, 0x12U, 0x8EU, 0x1EU, 0xFEU, 0x41U, 0x9EU, 0x1EU, 0xFEU, 0x4DU, 0x19U, 0x8DU, 0x0CU, 0xA1U, 0x09U,
  0x9EU, 0x18U, 0xFEU, 0xFAU, 0x22U, 0xA1U, 0x00U, 0x9EU, 0x1EU, 0xFEU, 0x8EU, 0x17U, 0xFEU, 0x4DU, 0x02U, 0x8DU,
  0x16U, 0x51U, 0x9EU, 0x17U, 0xFEU, 0xA1U, 0x06U, 0x9EU, 0x14U, 0xFEU, 0x9BU, 0xA1U, 0xE0U, 0xA1U, 0x05U, 0x9EU,
  0x18U, 0xFEU, 0xFAU, 0x03U, 0x9EU, 0x18U, 0xFEU, 0xA1U, 0x00U, 0x9EU, 0x17U, 0xFEU, 0xA1U, 0x00U, 0x9EU, 0x1EU,
  0xFEU, 0xA1U, 0x00U, 0x9EU, 0x14U, 0xFEU, 0x9BU, 0x95U, 0xE0U, 0x4DU, 0x01U, 0xADU, 0x1DU, 0x8EU, 0x14U, 0xFEU,
  0x5DU, 0x04U, 0xADU, 0x0BU, 0x8EU, 0x14U, 0xFEU, 0x5DU, 0x83U, 0x9EU, 0x14U, 0xFEU, 0x9BU, 0x95U, 0xE0U, 0x9AU,
  0x4EU, 0xDCU, 0xADU, 0x03U, 0x9BU, 0x95U, 0xE0U, 0x9BU, 0xABU, 0xE0U, 0x9AU, 0x4EU, 0xDCU, 0xBDU, 0x0BU, 0x9AU,
  0xE0U, 0xDCU, 0xA1U, 0x01U, 0x9EU, 0x18U, 0xFEU, 0x9BU, 0x95U, 0xE0U, 0x9AU, 0x66U, 0xDCU, 0xBDU, 0x08U, 0xA1U,
  0x05U, 0x9AU, 0x06U, 0xDDU, 0x9BU, 0x95U, 0xE0U, 0x8EU, 0x1DU, 0xFBU, 0x4DU, 0x5AU, 0x9DU, 0x13U, 0x8EU, 0x1EU,
  0xFEU, 0x41U, 0x9EU, 0x1EU, 0xFEU, 0x4DU, 0x19U, 0x8DU, 0x0DU, 0xA1U, 0x09U, 0x9AU, 0x06U, 0xDDU, 0x9BU, 0x95U,
  0xE0U, 0xA1U, 0x00U, 0x9EU, 0x1EU, 0xFEU, 0x8EU, 0x16U, 0xFEU, 0x4DU, 0x02U, 0x9DU, 0x08U, 0xA1U, 0x0EU, 0x9AU,
  0x06U, 0xDDU, 0x9BU, 0x95U, 0xE0U, 0x51U, 0x9EU, 0x16U, 0xFEU, 0x8EU, 0x19U, 0xFEU, 0x41U, 0x4DU, 0x0AU, 0x8DU,
  0x17U, 0xA1U, 0x00U, 0x9EU, 0x19U, 0xFEU, 0x8EU, 0x1AU, 0xFEU, 0x0DU, 0x01U, 0x9EU, 0x1AU, 0xFEU, 0x8EU, 0x1BU,
  0xFEU, 0x1DU, 0x00U, 0x9EU, 0x1BU, 0xFEU, 0xFAU, 0x03U, 0x9EU, 0x19U, 0xFEU, 0x8EU, 0x1BU, 0xFEU, 0x4DU, 0x4BU,
  0x8DU, 0x0CU, 0xA1U, 0x83U, 0x9EU, 0x14U, 0xFEU, 0xA1U, 0x0FU, 0x9AU, 0x06U, 0xDDU, 0xFAU, 0x07U, 0xA1U, 0x05U,
  0x9EU, 0x14U, 0xFEU, 0xFAU, 0x0CU, 0x8EU, 0x57U, 0xFDU, 0x5DU, 0xFBU, 0x9EU, 0x57U, 0xFDU, 0x2BU, 0xC6U, 0xFAU,
  0x0AU, 0x8EU, 0x57U, 0xFDU, 0x5DU, 0xFBU, 0x9EU, 0x57U, 0xFDU, 0x2AU, 0xC6U, 0xB6U, 0xB4U, 0xB2U, 0xB0U, 0x9BU,
  0x20U, 0xBCU
};

inline void buildUec1aCave(std::vector<uint8_t> &c) {
  c.clear();
  const uint8_t hdr[] = {
    0x8EU, 0x71U, 0xF0U,       // MOV A, !0xF071 (requested DID)
    0x4DU, 0xF7U,              // CMP A, #0xF7
    0xADU, 0x0DU,              // BZ  +13 -> is_f7 (7B FC check + 6B stock fallback = 13)
    0x4DU, 0xFCU,              // CMP A, #0xFC ([EXPERIMENTAL] R5 Watchdog Status)
    0xBDU, 0x03U,              // BNZ +3 -> stock_1a
    0x9BU, 0x00U, 0xDCU,       // BR  !0xDC00 (CaveUecR5Read1aFc)
    0x9AU, 0x30U, 0xB7U,       // CALL !0xB730
    0x9BU, 0x60U, 0x38U,       // BR  !0x3860
    0x8EU, 0xB0U, 0xFBU,       // is_f7: MOV A, !0xFBB0
    0x4DU, 0xA5U,              // CMP A, #0xA5
    0xADU, 0x19U               // BZ  +25 -> copy_out (20B copy loop + 5B mark = 25)
  };
  c.insert(c.end(), hdr, hdr + sizeof(hdr));
  rec_78k0::appendCopy16Loop78k0(c, 0xD920U, 0xFBA0U);
  const uint8_t mark[] = {0xA1U, 0xA5U, 0x9EU, 0xB0U, 0xFBU};
  c.insert(c.end(), mark, mark + sizeof(mark));
  rec_78k0::appendCopy16Loop78k0(c, 0xFBA0U, 0xF072U);
  const uint8_t tail[] = {
    0x11U, 0x4AU, 0x10U,       // MOV 0xFE4A, #0x10
    0x9BU, 0x70U, 0x3BU        // BR  !0x3B70 ($1A positive response epilogue)
  };
  c.insert(c.end(), tail, tail + sizeof(tail));
}

inline void buildUec3bCave(const uint8_t orig5[5], std::vector<uint8_t> &c) {
  c.clear();
  const uint8_t hdr[] = {
    0x8EU, 0x71U, 0xF0U,
    0x4DU, 0xF7U,
    0xADU, 0x0FU,              // BZ  +15 -> is_f7 (7B FC check + 5B orig5 + 3B BR !0x3EFA = 15)
    0x4DU, 0xFCU,              // CMP A, #0xFC ($27-gated R5 Test Pulse / STOP)
    0xBDU, 0x03U,              // BNZ +3 -> stock_3b
    0x9BU, 0x03U, 0xDCU        // BR  !0xDC03 (CaveUecR5Write3bFc)
  };
  c.insert(c.end(), hdr, hdr + sizeof(hdr));
  c.insert(c.end(), orig5, orig5 + 5U);
  c.push_back(0x9BU); c.push_back(0xFAU); c.push_back(0x3EU); // BR !0x3EFA (AD 03 = BZ +3)
  rec_78k0::appendCopy16Loop78k0(c, 0xF072U, 0xFBA0U);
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
    0xADU, 0x19U // BZ +25 -> after_init (20B copy loop + 5B mark = 25)
  };
  c.insert(c.end(), chkInit, chkInit + sizeof(chkInit));
  rec_78k0::appendCopy16Loop78k0(c, 0xD920U, 0xFBA0U);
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
        0x8EU, 0xC3U, 0xFEU, 0x6DU, 0x08U, 0x9EU, 0xC3U, 0xFEU, 0xFAU, 0x0CU,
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
    memcpy(srom + uec_78k0::kRomOff3bHook, uec_78k0::kStock3bRegion_3EF5, sizeof(uec_78k0::kStock3bRegion_3EF5));
    memcpy(srom + uec_78k0::kRomOffOutHook, kStockOut_AF33, 5U);
    memcpy(srom + uec_78k0::kRomOffRx24fHook, uec_78k0::kStockRx24f_8F6A, 3U);
    memcpy(srom + uec_78k0::kRomOffRelay10msHook, uec_78k0::kStockRelay10ms_B2ED, 3U);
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
      outErr = L"Fail-Closed Cave Check: 04_UEC code cave 0xD920..0xE17F is not clean 0xFF!";
      return false;
    }
  }
  if (memcmp(rom + uec_78k0::kRomOffRx24fHook, uec_78k0::kStockRx24f_8F6A, 3U) != 0 ||
      memcmp(rom + uec_78k0::kRomOffRelay10msHook, uec_78k0::kStockRelay10ms_B2ED, 3U) != 0) {
    outErr = L"Fail-Closed Hunk Check: Unexpected bytes at 04_UEC R5 hook sites (0x8F6A / 0xB2ED)!";
    return false;
  }

  memcpy(rom + uec_78k0::kCaveOptOff, &opt, sizeof(opt));
  std::vector<uint8_t> c1a, c3b, cFog;
  uec_78k0::buildUec1aCave(c1a);
  uec_78k0::buildUec3bCave(rom + uec_78k0::kRomOff3bHook, c3b);
  uec_78k0::buildUecFogCave(rom + uec_78k0::kRomOffOutHook, cFog);

  if ((uec_78k0::kCaveOptOff + sizeof(opt) > uec_78k0::kCave1aOff) ||
      (uec_78k0::kCave1aOff + c1a.size() > uec_78k0::kCave3bOff) ||
      (uec_78k0::kCave3bOff + c3b.size() > uec_78k0::kCaveFogOff) ||
      (uec_78k0::kCaveFogOff + cFog.size() > uec_78k0::kCaveR5Off) ||
      (uec_78k0::kCaveR5Off + sizeof(uec_78k0::kCaveUecR5Watchdog) > uec_78k0::kCaveSpanEndOff)) {
    outErr = L"Fail-Closed Cave Layout Guard: 04_UEC code caves overlap!";
    return false;
  }

  memcpy(rom + uec_78k0::kCave1aOff, c1a.data(), c1a.size());
  memcpy(rom + uec_78k0::kCave3bOff, c3b.data(), c3b.size());
  memcpy(rom + uec_78k0::kCaveFogOff, cFog.data(), cFog.size());
  memcpy(rom + uec_78k0::kCaveR5Off, uec_78k0::kCaveUecR5Watchdog, sizeof(uec_78k0::kCaveUecR5Watchdog));

  memcpy(rom + uec_78k0::kRomOff1aHook, uec_78k0::kPatch1a_385D, 3U);
  const uint8_t patch3b[5]  = {0x9BU, 0xD0U, 0xD9U, 0x00U, 0x00U}; // BR !0xD9D0; NOPx2 (exact 5B @ 0x3EF5..0x3EF9)
  const uint8_t patchOut[5] = {0x9BU, 0x50U, 0xDAU, 0x00U, 0x00U}; // BR !0xDA50
  memcpy(rom + uec_78k0::kRomOff3bHook, patch3b, 5U);
  memcpy(rom + uec_78k0::kRomOffOutHook, patchOut, 5U);
  memcpy(rom + uec_78k0::kRomOffRx24fHook, uec_78k0::kPatchRx24f_8F6A, 3U);
  memcpy(rom + uec_78k0::kRomOffRelay10msHook, uec_78k0::kPatchRelay10ms_B2ED, 3U);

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
//    Full 2-Stage Coolant-Driven ACC Start + MSCAN0 Window Roll-Down + EEPROM $1A/$3B F7
//    Verified HCS12 CPU12 Applets (ZERO 0xBD / 0x39 68HC11 opcodes; reads $23A3 for 0x170 coolant):
//      - Bank 1 (0x18000): 0x9C54 DID lookup hook -> JSR 0xBFA8 (0x16 BF A8) + 0xBFC0 7B descriptor
//        pointing directly to spare MC9S12 hardware EEPROM 0x0FE0..0x0FEF ($27-gated!)
//      - Bank 2 (0x28000): 0xA1DE 10 Hz periodic climate hook -> JSR 0xBFD0 -> CALL 0xBEA8, PPAGE 0x05
//      - Bank 4 (0x48000): 0x839E 0x310 Auto-Seat getter -> CALL 0xBE80, PPAGE 0x05
//      - Bank 5 (0x58000): 0xBE70 default GunkModOptionBlock + 0xBE80 gate + 0xBEA8 2-stage state machine
//      - Bank 6 (0x68000): 0xBEC0 Stage-1 / Stage-2 direct ACC climate RAM writer ($32B4..$32D8, zero $AE lockout)
//      - Bank 8 (0x79E00): 0x9E80 MSCAN0 hardware TX (0x0140..0x017F) CPID 0x01 / 0x3E / dual 02 AE 00 door driver
// =============================================================================
namespace acc_hcs12 {

static constexpr uint8_t kStock19C54[5]      = {0xCCU, 0xBCU, 0x93U, 0x6CU, 0x80U};
static constexpr uint8_t kPatch19C54[5]      = {0x16U, 0xBFU, 0xA8U, 0xA7U, 0xA7U}; // HCS12 JSR $BFA8; NOP; NOP
static constexpr uint8_t kLegacyBd19C54[5]   = {0xBDU, 0xBFU, 0xA8U, 0xA7U, 0xA7U};

static constexpr uint8_t kStub1BFA8[22] = {
  0xE6U, 0x85U, 0xC1U, 0xF7U, 0x26U, 0x0AU, 0xCCU, 0xBFU,
  0xC0U, 0x6CU, 0x82U, 0x86U, 0x01U, 0x6AU, 0x84U, 0x3DU,
  0xCCU, 0xBCU, 0x93U, 0x6CU, 0x82U, 0x3DU
};

// 7-byte ACC DID descriptor: DID=0xF7, Addr=0x0FE0 (EEPROM), Len=16, is_eeprom=1, sec=3 ($27), read=1
static constexpr uint8_t kDesc1BFC0[8] = {
  0xF7U, 0x0FU, 0xE0U, 0x10U, 0x01U, 0x03U, 0x01U, 0xFFU
};

static constexpr uint8_t kStock2A1DE[3] = {0xF6U, 0x32U, 0xB4U}; // LDAB $32B4 @ Bank 2 0x2A1DD..0x2A1DF
static constexpr uint8_t kPatch2A1DE[3] = {0x16U, 0xBFU, 0xD0U}; // JSR  $BFD0 (HCS12 0x16 JSR)
static constexpr uint8_t kStub2BFD0[8]  = {
  0x4AU, 0xBEU, 0xA0U, 0x05U, // CALL $BEA0, $05 (10 Hz 2-Stage ACC Start Engine in Bank 5)
  0xF6U, 0x32U, 0xB4U,        // LDAB $32B4      (sets Z flag identically to stock 0x2A1DE)
  0x3DU                       // RTS
};
// Bank 2 @ 0x2BFD8..0x2BFF5 (30 B, PPAGE 0x02): computes 8-bit signature of ACC front-panel state in B
static constexpr uint8_t kSubPanelSig2BFD8[30] = {
  0xF6U, 0x32U, 0xB4U, 0xFBU, 0x32U, 0xB6U, 0x58U, 0xFBU, 0x32U, 0xB8U,
  0xFBU, 0x32U, 0xBEU, 0x58U, 0xFBU, 0x32U, 0xCDU, 0xFBU, 0x32U, 0xCFU,
  0xFBU, 0x32U, 0xD0U, 0xFBU, 0x32U, 0xD3U, 0xFBU, 0x32U, 0xD4U, 0x0AU
};

static constexpr uint8_t kStock4839E[10] = {
  0xF6U, 0x23U, 0xB3U, 0x55U, 0x55U, 0x55U, 0xC4U, 0x01U, 0x87U, 0x3DU
};
static constexpr uint8_t kPatch4839E[10] = {
  0x4AU, 0xBEU, 0x78U, 0x05U, 0x3DU, 0xA7U, 0xA7U, 0xA7U, 0xA7U, 0xA7U
};

// Bank 5 @ 0x5BE78..0x5BE9F (40 B): suppresses stock 0x310 auto-heated-seat when Gunk ACC Start is enabled
inline void buildAccGate5BE80(std::vector<uint8_t> &c) {
  c.clear();
  auto emit = [&](std::initializer_list<uint8_t> il) { c.insert(c.end(), il.begin(), il.end()); };
  emit({0x34U});                                     // PSHX
  emit({0xCEU, 0x0FU, 0xE0U});                       // LDX  #$0FE0
  emit({0xECU, 0x00U, 0x8CU, 0x47U, 0x4BU, 0x27U, 0x03U}); // LDD 0,X; CPD #$474B ('GK'); BEQ chk_en (7B, fits 39B <= 40B 0x5BE78..0x5BE9F!)
  emit({0xCEU, 0xBEU, 0x68U});                       // use_be68: LDX #$BE68
  emit({0xA6U, 0x03U});                              // chk_en: LDAA 3,X
  const size_t bplStock = c.size(); emit({0x2AU, 0x00U});
  emit({0xE6U, 0x04U, 0xC5U, 0x03U});                // LDAB 4,X; BITB #$03
  const size_t beqStock = c.size(); emit({0x27U, 0x00U});
  emit({0x30U, 0x87U, 0xC7U, 0x0AU});                // PULX; CLRA; CLRB; RTC
  const size_t lblStock = c.size();
  c[bplStock + 1U] = static_cast<uint8_t>(lblStock - (bplStock + 2U));
  c[beqStock + 1U] = static_cast<uint8_t>(lblStock - (beqStock + 2U));
  emit({0x30U, 0xF6U, 0x23U, 0xB3U, 0x55U, 0x55U, 0x55U, 0xC4U, 0x01U, 0x87U, 0x0AU}); // stock 0x4839E + RTC
  while (c.size() < 0x28U) c.push_back(0xA7U);       // pad cleanly to 0x5BEA0 (40 B)
}

// Bank 6 @ 0x6BEC0 (PPAGE 0x06): applies Stage 1 or Stage 2 climate state from unbanked SRAM $3A58..$3A5C
inline bool buildAccStageApplier6BEC0(std::vector<uint8_t> &c) {
  c.clear();
  bool ok = true;
  auto emit = [&](std::initializer_list<uint8_t> il) { c.insert(c.end(), il.begin(), il.end()); };
  auto patchRel = [&](size_t relBytePos, size_t targetPos) {
    const int d = static_cast<int>(targetPos) - static_cast<int>(relBytePos + 1U);
    if (d < -128 || d > 127) ok = false;
    c[relBytePos] = static_cast<uint8_t>(d & 0xFF);
  };

  // Fixed lookup tables at 0x6BEC0..0x6BED5 (22 bytes), entry point at 0x6BED6:
  //   0x6BEC0: kFanBars[8] = {0, 1, 2, 3, 4, 5, 6, 8}
  //   0x6BEC8: kAirCd[7]   = {0, 1, 5, 4, 6, 2, 0}
  //   0x6BECF: kAirLed[7]  = {0x00, 0x04, 0x14, 0x10, 0x18, 0x08, 0x00}
  emit({0x00U, 0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x08U});
  emit({0x00U, 0x01U, 0x05U, 0x04U, 0x06U, 0x02U, 0x00U});
  emit({0x00U, 0x04U, 0x14U, 0x10U, 0x18U, 0x08U, 0x00U});

  // Entry @ 0x6BED6 (A = isStage2; $3A58=flags, $3A59=tempCode, $3A5A=fanAir, $3A5B=switches, preserves X)
  emit({0x34U});                           // PSHX
  emit({0x7AU, 0x3AU, 0x5CU});             // STAA $3A5C (isStage2)
  emit({0xC6U, 0x01U, 0x7BU, 0x32U, 0xB4U}); // LDAB #1; STAB $32B4 (wake ACC climate loop)

  // 1) Cabin Temp ($3A59: 0=Keep, 1=LO, 2..28=15.0..28.0C, 29=HI)
  emit({0xF6U, 0x3AU, 0x59U});
  const size_t beqSkipTemp = c.size() + 1U; emit({0x27U, 0x00U});
  emit({0x79U, 0x3AU, 0x5DU});             // CLR $3A5D (half-deg = 0)
  emit({0xC1U, 0x01U});
  const size_t bneNotLo = c.size() + 1U; emit({0x26U, 0x00U});
  emit({0xCCU, 0xFFU, 0xF9U});             // LDD #$FFF9 (-7 = LO)
  const size_t braStoreTemp1 = c.size() + 1U; emit({0x20U, 0x00U});

  patchRel(bneNotLo, c.size());
  emit({0xC1U, 0x1DU});                    // CMPB #29 (HI?)
  const size_t bhsIsHi = c.size() + 1U; emit({0x24U, 0x00U});
  emit({0xB7U, 0x10U, 0x84U, 0x01U, 0x7AU, 0x3AU, 0x5DU}); // TFR B,A; ANDA #1; STAA $3A5D
  emit({0xC0U, 0x02U, 0x54U});             // SUBB #2; LSRB (0..13)
  emit({0xC1U, 0x0CU, 0x23U, 0x02U, 0xC6U, 0x0CU}); // clamp <= 12 (+6 max numeric before HI)
  emit({0xC0U, 0x06U, 0xB7U, 0x14U});      // SUBB #6; SEX B,D (-6..+6)
  const size_t braStoreTemp2 = c.size() + 1U; emit({0x20U, 0x00U});

  patchRel(bhsIsHi, c.size());
  emit({0xCCU, 0x00U, 0x07U});             // LDD #$0007 (+7 = HI)

  const size_t lblStoreTemp = c.size();
  patchRel(braStoreTemp1, lblStoreTemp);
  patchRel(braStoreTemp2, lblStoreTemp);
  emit({0x7CU, 0x32U, 0xB5U, 0x7CU, 0x32U, 0xB7U});
  emit({0xF6U, 0x3AU, 0x5DU, 0x87U, 0x7CU, 0x32U, 0xC5U, 0x7CU, 0x32U, 0xC7U});
  emit({0xCCU, 0x00U, 0xFFU, 0x7CU, 0x32U, 0xB9U, 0x7CU, 0x32U, 0xBBU}); // auto-sync °F table 0xBCD9
  patchRel(beqSkipTemp, c.size());

  // 2) Fan Speed ($3A5A & 0x0F: 0..7=manual bars, 8=Auto, >=9=Keep)
  emit({0xF6U, 0x3AU, 0x5AU, 0xC4U, 0x0FU, 0xC1U, 0x09U});
  const size_t bhsSkipFan = c.size() + 1U; emit({0x24U, 0x00U});
  emit({0xC1U, 0x08U});
  const size_t bneManFan = c.size() + 1U; emit({0x26U, 0x00U});
  emit({0xCCU, 0x00U, 0xFFU, 0x7CU, 0x32U, 0xBDU, 0x1DU, 0x32U, 0xB2U, 0x20U});
  const size_t braDoneFan = c.size() + 1U; emit({0x20U, 0x00U});

  patchRel(bneManFan, c.size());
  emit({0x87U, 0xB7U, 0x45U, 0xE6U, 0xE2U, 0xBEU, 0xC0U, 0x87U});
  emit({0x7CU, 0x32U, 0xBDU, 0x7CU, 0x32U, 0xC1U, 0x1CU, 0x32U, 0xB2U, 0x20U});

  patchRel(bhsSkipFan, c.size());
  patchRel(braDoneFan, c.size());

  // 3) Airflow Distribution (($3A5A >> 4) & 0x0F: 0=Keep, 1..6 -> kAirCd/kAirLed)
  emit({0xF6U, 0x3AU, 0x5AU, 0x54U, 0x54U, 0x54U, 0x54U});
  const size_t beqSkipAir = c.size() + 1U; emit({0x27U, 0x00U});
  emit({0xC1U, 0x06U});
  const size_t bhiSkipAir = c.size() + 1U; emit({0x22U, 0x00U});
  emit({0x87U, 0xB7U, 0x45U});
  emit({0xE6U, 0xE2U, 0xBEU, 0xC8U, 0x7BU, 0x32U, 0xCDU, 0x7BU, 0x32U, 0xCEU});
  emit({0x1DU, 0x32U, 0xB1U, 0x1CU, 0xE6U, 0xE2U, 0xBEU, 0xCFU, 0xFAU, 0x32U, 0xB1U, 0x7BU, 0x32U, 0xB1U});
  patchRel(beqSkipAir, c.size());
  patchRel(bhiSkipAir, c.size());

  // 4) A/C ($3A5B & 0x03: 0=OFF/ECON[$32D0=2], 1=ON[$32D0=0], 2=Keep)
  emit({0xF6U, 0x3AU, 0x5BU, 0xC4U, 0x03U, 0xC1U, 0x02U});
  const size_t bhsSkipAc = c.size() + 1U; emit({0x24U, 0x00U});
  emit({0xC1U, 0x00U});
  const size_t bneAcOn = c.size() + 1U; emit({0x26U, 0x00U});
  emit({0xC6U, 0x02U, 0x7BU, 0x32U, 0xD0U, 0x7BU, 0x32U, 0xD1U, 0x20U, 0x06U});
  patchRel(bneAcOn, c.size());
  emit({0x79U, 0x32U, 0xD0U, 0x79U, 0x32U, 0xD1U});
  patchRel(bhsSkipAc, c.size());

  // 5) Recirc (($3A5B >> 2) & 0x03: 0=Fresh[$32CF=1], 1=Recirc[$32CF=2], 2=Keep)
  emit({0xF6U, 0x3AU, 0x5BU, 0x54U, 0x54U, 0xC4U, 0x03U, 0xC1U, 0x02U});
  const size_t bhsSkipRec = c.size() + 1U; emit({0x24U, 0x00U});
  emit({0xC1U, 0x00U});
  const size_t bneRecOn = c.size() + 1U; emit({0x26U, 0x00U});
  emit({0xC6U, 0x01U, 0x7BU, 0x32U, 0xCFU, 0x1DU, 0x32U, 0xB1U, 0x20U, 0x20U, 0x09U});
  patchRel(bneRecOn, c.size());
  emit({0xC6U, 0x02U, 0x7BU, 0x32U, 0xCFU, 0x1CU, 0x32U, 0xB1U, 0x20U});
  patchRel(bhsSkipRec, c.size());

  // 6) Rear Defrost (Stage 1: bit4 OFF/ON; Stage 2: bits5..4 OFF/ON/Keep)
  emit({0xF6U, 0x3AU, 0x5BU, 0x54U, 0x54U, 0x54U, 0x54U, 0xF7U, 0x3AU, 0x5CU});
  const size_t bneRdefStg2 = c.size() + 1U; emit({0x26U, 0x00U});
  emit({0xC4U, 0x01U, 0x20U, 0x06U});
  patchRel(bneRdefStg2, c.size());
  emit({0xC4U, 0x03U, 0xC1U, 0x02U});
  const size_t bhsSkipRdef = c.size() + 1U; emit({0x24U, 0x00U});
  emit({0xC1U, 0x00U});
  const size_t bneRdefOn = c.size() + 1U; emit({0x26U, 0x00U});
  emit({0x1DU, 0x32U, 0xD5U, 0x01U, 0x79U, 0x32U, 0xD8U, 0x20U, 0x09U});
  patchRel(bneRdefOn, c.size());
  emit({0x1CU, 0x32U, 0xD5U, 0x01U, 0xC6U, 0x01U, 0x7BU, 0x32U, 0xD8U});
  patchRel(bhsSkipRdef, c.size());

  emit({0x30U, 0x0AU}); // PULX; RTC (294 B total <= 320 B Bank 6 cave!)
  return ok;
}

// Bank 3 @ 0x3BFA0..0x3BFFF (PPAGE 0x03, 96 B capacity):
//   Entry @ 0x3BFA0 (CALL $BFA0, $03, A = isStage2): LHD/RHD ($23A9) + SRS 0x070 ($2393) Heated Seats
inline bool buildAccSeats3BFA0(std::vector<uint8_t> &c) {
  c.clear();
  bool ok = true;
  auto emit = [&](std::initializer_list<uint8_t> il) { c.insert(c.end(), il.begin(), il.end()); };
  auto patchRel = [&](size_t relBytePos, size_t targetPos) {
    const int d = static_cast<int>(targetPos) - static_cast<int>(relBytePos + 1U);
    if (d < -128 || d > 127) ok = false;
    c[relBytePos] = static_cast<uint8_t>(d & 0xFF);
  };

  emit({0x7AU, 0x3AU, 0x5CU}); // STAA $3A5C (isStage2)
  emit({0xF6U, 0x3AU, 0x5BU, 0xF7U, 0x3AU, 0x5CU});
  const size_t bneSeatStg2 = c.size() + 1U; emit({0x26U, 0x00U});
  emit({0x54U, 0x54U, 0x54U, 0x54U, 0x54U, 0xC4U, 0x03U});
  const size_t braApplySeat = c.size() + 1U; emit({0x20U, 0x00U});

  patchRel(bneSeatStg2, c.size());
  emit({0x54U, 0x54U, 0x54U, 0x54U, 0x54U, 0x54U, 0xC4U, 0x03U});
  const size_t beqSkipSeat = c.size() + 1U; emit({0x27U, 0x00U});
  emit({0x53U});

  patchRel(braApplySeat, c.size());
  emit({0x1DU, 0x32U, 0xD5U, 0x06U});
  const size_t brsetRhdSeat = c.size() + 4U; emit({0x1EU, 0x23U, 0xA9U, 0x80U, 0x00U});
  emit({0x7BU, 0x32U, 0xD3U});
  const size_t brclrPassEn1  = c.size() + 4U; emit({0x1FU, 0x3AU, 0x58U, 0x20U, 0x00U});
  const size_t brclrPassOcc1 = c.size() + 4U; emit({0x1FU, 0x23U, 0x93U, 0x20U, 0x00U});
  emit({0x7BU, 0x32U, 0xD4U});
  const size_t braSeatDone = c.size() + 1U; emit({0x20U, 0x00U});

  patchRel(brsetRhdSeat, c.size());
  emit({0x7BU, 0x32U, 0xD4U});
  const size_t brclrPassEn2  = c.size() + 4U; emit({0x1FU, 0x3AU, 0x58U, 0x20U, 0x00U});
  const size_t brclrPassOcc2 = c.size() + 4U; emit({0x1FU, 0x23U, 0x93U, 0x20U, 0x00U});
  emit({0x7BU, 0x32U, 0xD3U});

  const size_t lblSeatDone = c.size();
  patchRel(beqSkipSeat, lblSeatDone);
  patchRel(brclrPassEn1, lblSeatDone);
  patchRel(brclrPassOcc1, lblSeatDone);
  patchRel(braSeatDone, lblSeatDone);
  patchRel(brclrPassEn2, lblSeatDone);
  patchRel(brclrPassOcc2, lblSeatDone);
  emit({0x0AU}); // RTC (76 B total <= 96 B Bank 3 cave!)
  return ok;
}

// Bank 8 @ 0x79E70..0x79FFF (PPAGE 0x07, win 0x9E70, 400 B capacity):
//   - 0x9E70..0x9E93: 9440 door CAN IDs (0x243, 0x248, 0x24A, 0x24B << 5) & CPID 0x01 / 0x3E / 02 AE 00 tables
//   - 0x9E94..0x9EFE: local JSR $9E94 atomic MSCAN0 TX driver (0x0140..0x017F)
//   - 0x9EFF..0x9F03: tblWinTicks[5] = {0, 3, 8, 15, 34}
//   - Entry 1 @ 0x9F08 (CALL $9F08, $07): 10 Hz Window Roll-Down tick, speed abort & mandatory dual 02 AE 00 release
//   - Entry 2 @ 0x9F60 (CALL $9F60, $07): Stage 2 Climate + Seats + MSCAN0 Window Roll-Down Arming
inline bool buildAccWinTx79E70(std::vector<uint8_t> &c) {
  c.clear();
  bool ok = true;
  static constexpr uint16_t kBase = 0x9E70U;
  auto emit = [&](std::initializer_list<uint8_t> il) { c.insert(c.end(), il.begin(), il.end()); };
  auto patchRel = [&](size_t relBytePos, size_t targetPos) {
    const int d = static_cast<int>(targetPos) - static_cast<int>(relBytePos + 1U);
    if (d < -128 || d > 127) ok = false;
    c[relBytePos] = static_cast<uint8_t>(d & 0xFF);
  };

  // Fixed tables at 0x9E70..0x9E93 (36 bytes):
  emit({0x01U, 0x02U, 0x04U, 0x08U});
  emit({0x48U, 0x60U, 0x49U, 0x00U, 0x49U, 0x40U, 0x49U, 0x60U});
  emit({0x02U, 0xAEU, 0x00U, 0x00U, 0x00U, 0x00U});
  emit({0x01U, 0x3EU, 0x00U, 0x00U, 0x00U, 0x00U});
  emit({0x06U, 0xAEU, 0x01U, 0x20U, 0x00U, 0x60U});
  emit({0x06U, 0xAEU, 0x01U, 0x08U, 0x00U, 0x18U});

  // Local subroutine subTxDoors @ 0x9E94 (JSR $9E94 within Bank 8; A = cmd 0..3, $3A57 = doorMask; ends in RTS 0x3D)
  const uint16_t subTxAddr = static_cast<uint16_t>(kBase + c.size());
  const size_t brsetCanSleep = c.size() + 4U; emit({0x1EU, 0x01U, 0x41U, 0x03U, 0x00U});
  emit({0x34U, 0x35U});
  emit({0xC6U, 0x06U, 0x12U});
  const uint16_t payAddr = static_cast<uint16_t>(kBase + 0x0CU);
  emit({0xC3U, static_cast<uint8_t>(payAddr >> 8U), static_cast<uint8_t>(payAddr & 0xFFU), 0xB7U, 0x46U});
  emit({0x79U, 0x3AU, 0x5DU});

  const size_t lblDoorLoop = c.size();
  emit({0xF6U, 0x3AU, 0x5DU, 0x87U, 0xB7U, 0x45U});
  emit({0xE6U, 0xE2U, 0x9EU, 0x70U, 0xF5U, 0x3AU, 0x57U}); // LDAB $9E70,X; BITB $3A57
  const size_t beqNextDoor = c.size() + 1U; emit({0x27U, 0x00U});

  emit({0xCEU, 0x10U, 0x00U});
  const size_t lblWaitTx = c.size();
  const size_t brsetGotTx = c.size() + 4U; emit({0x1EU, 0x01U, 0x46U, 0x07U, 0x00U});
  emit({0x09U});
  const size_t bneWaitTx = c.size() + 1U; emit({0x26U, 0x00U});
  patchRel(bneWaitTx, lblWaitTx);
  const size_t braTxTimeout = c.size() + 1U; emit({0x20U, 0x00U});

  patchRel(brsetGotTx, c.size());
  emit({0xB7U, 0x20U, 0x36U, 0x14U, 0x10U}); // TFR CCR,A; PSHA; ORCC #$10 (zero 0x39!)
  emit({0xB6U, 0x01U, 0x46U, 0x84U, 0x07U});
  const size_t beqAbortCcr = c.size() + 1U; emit({0x27U, 0x00U});
  emit({0x7AU, 0x01U, 0x4AU, 0xB6U, 0x01U, 0x4AU, 0x36U});
  emit({0xF6U, 0x3AU, 0x5DU, 0x58U, 0x87U, 0xB7U, 0x45U});
  emit({0xECU, 0xE2U, 0x9EU, 0x74U, 0x7CU, 0x01U, 0x70U}); // IDR0:IDR1 = kDoorSh5Be[doorIdx]
  emit({0x87U, 0xC7U, 0x7CU, 0x01U, 0x72U, 0x7CU, 0x01U, 0x7AU});
  emit({0xECU, 0x40U, 0x7CU, 0x01U, 0x74U, 0xECU, 0x42U, 0x7CU, 0x01U, 0x76U, 0xECU, 0x44U, 0x7CU, 0x01U, 0x78U});
  emit({0xCCU, 0x08U, 0x80U, 0x7CU, 0x01U, 0x7CU});
  emit({0x32U, 0x7AU, 0x01U, 0x46U});

  patchRel(beqAbortCcr, c.size());
  emit({0x32U, 0xB7U, 0x02U});

  const size_t lblNextDoor = c.size();
  patchRel(beqNextDoor, lblNextDoor);
  patchRel(braTxTimeout, lblNextDoor);
  emit({0x72U, 0x3AU, 0x5DU, 0xF6U, 0x3AU, 0x5DU, 0xC1U, 0x04U});
  const size_t bloDoorLoop = c.size() + 1U; emit({0x25U, 0x00U});
  patchRel(bloDoorLoop, lblDoorLoop);
  emit({0x31U, 0x30U});
  patchRel(brsetCanSleep, c.size());
  emit({0x3DU}); // RTS

  const uint16_t wtAddr = static_cast<uint16_t>(kBase + c.size());
  emit({0x00U, 0x03U, 0x08U, 0x0FU, 0x22U}); // tblWinTicks[5] (offset 164..168)
  if (c.size() > 0xB0U) ok = false;
  while (c.size() < 0xB0U) c.push_back(0xA7U); // pad to fixed 0x9F20!

  // Entry 1 @ 0x9F20 (CALL $9F20, $07): 10 Hz Window Roll-Down tick & dual 02 AE 00 release
  emit({0xF6U, 0x3AU, 0x54U});
  const size_t beqWinIdle = c.size() + 1U; emit({0x27U, 0x00U});
  emit({0xC1U, 0x02U});
  const size_t bneWinRoll = c.size() + 1U; emit({0x26U, 0x00U});
  emit({0x87U, 0x16U, static_cast<uint8_t>(subTxAddr >> 8U), static_cast<uint8_t>(subTxAddr & 0xFFU)}); // 2nd 02 AE 00!
  emit({0x79U, 0x3AU, 0x54U, 0x0AU});

  patchRel(bneWinRoll, c.size());
  emit({0xFCU, 0x23U, 0x9DU, 0x26U, 0x05U});
  const size_t brclrIgnOffAbort = c.size() + 4U; emit({0x1FU, 0x23U, 0x91U, 0x0CU, 0x00U});
  emit({0xF6U, 0x3AU, 0x58U, 0xC5U, 0x04U});
  const size_t beqUnder15 = c.size() + 1U; emit({0x27U, 0x00U});
  emit({0xFCU, 0x23U, 0x9FU});
  const size_t bneAbortWin1 = c.size() + 1U; emit({0x26U, 0x00U});
  const size_t braChkWinTick = c.size() + 1U; emit({0x20U, 0x00U});
  patchRel(beqUnder15, c.size());
  emit({0xFCU, 0x23U, 0x9FU, 0x8CU, 0x00U, 0xF1U});
  const size_t bhsAbortWin2 = c.size() + 1U; emit({0x24U, 0x00U});

  patchRel(braChkWinTick, c.size());
  emit({0x73U, 0x3AU, 0x55U});
  const size_t beqRelWin = c.size() + 1U; emit({0x27U, 0x00U});
  emit({0x72U, 0x3AU, 0x56U, 0xF6U, 0x3AU, 0x56U, 0xC4U, 0x03U});
  const size_t bneWinDone2 = c.size() + 1U; emit({0x26U, 0x00U});
  emit({0x86U, 0x01U, 0x16U, static_cast<uint8_t>(subTxAddr >> 8U), static_cast<uint8_t>(subTxAddr & 0xFFU)}); // 01 3E 00
  emit({0x0AU});

  const size_t lblAbortOrRelWin = c.size();
  patchRel(brclrIgnOffAbort, lblAbortOrRelWin);
  patchRel(bneAbortWin1, lblAbortOrRelWin);
  patchRel(bhsAbortWin2, lblAbortOrRelWin);
  patchRel(beqRelWin, lblAbortOrRelWin);
  emit({0x87U, 0x16U, static_cast<uint8_t>(subTxAddr >> 8U), static_cast<uint8_t>(subTxAddr & 0xFFU)}); // 1st 02 AE 00!
  emit({0xC6U, 0x02U, 0x7BU, 0x3AU, 0x54U});

  const size_t lblWinTickRet = c.size();
  patchRel(beqWinIdle, lblWinTickRet);
  patchRel(bneWinDone2, lblWinTickRet);
  emit({0x0AU});

  if (c.size() > 0x108U) ok = false;
  while (c.size() < 0x108U) c.push_back(0xA7U); // pad to fixed 0x9F78!

  // Entry 2 @ 0x9F78 (CALL $9F78, $07): Apply Stage 2 ($3A59..$3A5B) + Arm MSCAN0 Window Roll-Down ($3A5E)
  emit({0x34U});                                     // PSHX
  emit({0x86U, 0x01U, 0x4AU, 0xBEU, 0xD6U, 0x06U});   // LDAA #1; CALL $BED6, $06 (Temp/Fan/Air/AC/Recirc/RDef)
  emit({0x86U, 0x01U, 0x4AU, 0xBFU, 0xA0U, 0x03U});   // LDAA #1; CALL $BFA0, $03 (Stage 2 Heated Seats)

  emit({0xF6U, 0x3AU, 0x5EU, 0x54U, 0x54U, 0x54U, 0xC4U, 0x0FU}); // doorMask
  const size_t beqNoWin = c.size() + 1U; emit({0x27U, 0x00U});
  emit({0x7BU, 0x3AU, 0x5DU});
  emit({0xF6U, 0x3AU, 0x5EU, 0xC4U, 0x07U});                      // winMode
  const size_t beqWinMode0 = c.size() + 1U; emit({0x27U, 0x00U});
  emit({0xC1U, 0x04U});
  const size_t bhiWinModeBad = c.size() + 1U; emit({0x22U, 0x00U});
  emit({0xB6U, 0x3AU, 0x58U, 0x85U, 0x04U});                      // parkedOnlyWindows?
  const size_t beqStartUnder15 = c.size() + 1U; emit({0x27U, 0x00U});
  emit({0x37U, 0xFCU, 0x23U, 0x9FU, 0x33U});
  const size_t bneSkipWinSpd1 = c.size() + 1U; emit({0x26U, 0x00U});
  const size_t braSpdOkWin = c.size() + 1U; emit({0x20U, 0x00U});
  patchRel(beqStartUnder15, c.size());
  emit({0x37U, 0xFCU, 0x23U, 0x9FU, 0x8CU, 0x00U, 0xF1U, 0x33U});
  const size_t bhsSkipWinSpd2 = c.size() + 1U; emit({0x24U, 0x00U});

  patchRel(braSpdOkWin, c.size());
  emit({0x87U, 0xB7U, 0x45U});
  emit({0xE6U, 0xE2U, static_cast<uint8_t>(wtAddr >> 8U), static_cast<uint8_t>(wtAddr & 0xFFU), 0x7BU, 0x3AU, 0x55U});
  emit({0x18U, 0x0CU, 0x3AU, 0x5DU, 0x3AU, 0x57U});
  emit({0x79U, 0x3AU, 0x56U, 0xC6U, 0x01U, 0x7BU, 0x3AU, 0x54U});
  emit({0x86U, 0x02U});
  const size_t brclrLhdWin = c.size() + 4U; emit({0x1FU, 0x23U, 0xA9U, 0x80U, 0x00U});
  emit({0x86U, 0x03U});
  patchRel(brclrLhdWin, c.size());
  emit({0x16U, static_cast<uint8_t>(subTxAddr >> 8U), static_cast<uint8_t>(subTxAddr & 0xFFU)});

  const size_t lblStg2Done = c.size();
  patchRel(beqNoWin, lblStg2Done);
  patchRel(beqWinMode0, lblStg2Done);
  patchRel(bhiWinModeBad, lblStg2Done);
  patchRel(bneSkipWinSpd1, lblStg2Done);
  patchRel(bhsSkipWinSpd2, lblStg2Done);
  emit({0x4AU, 0xBFU, 0xD8U, 0x02U, 0x7BU, 0x3AU, 0x53U}); // snapshot panelSig
  emit({0x79U, 0x3AU, 0x52U, 0xC6U, 0x03U, 0x7BU, 0x3AU, 0x51U});
  emit({0x30U, 0x0AU}); // PULX; RTC (~332 B total <= 400 B Bank 8 cave!)
  return ok;
}

// Bank 5 @ 0x5BEA0..0x5BFFF (PPAGE 0x05, 352 B capacity):
//   10 Hz 2-Stage Coolant-Driven ($23A3) ACC Start State Machine (343 B <= 352 B!)
inline bool buildAccEngine5BEA8(std::vector<uint8_t> &c) {
  c.clear();
  bool ok = true;
  auto emit = [&](std::initializer_list<uint8_t> il) { c.insert(c.end(), il.begin(), il.end()); };
  auto patchRel = [&](size_t relBytePos, size_t targetPos) {
    const int d = static_cast<int>(targetPos) - static_cast<int>(relBytePos + 1U);
    if (d < -128 || d > 127) ok = false;
    c[relBytePos] = static_cast<uint8_t>(d & 0xFF);
  };
  auto patchRel16 = [&](size_t hiPos, size_t targetPos) {
    const int16_t d = static_cast<int16_t>(static_cast<int>(targetPos) - static_cast<int>(hiPos + 2U));
    c[hiPos]     = static_cast<uint8_t>((static_cast<uint16_t>(d) >> 8U) & 0xFFU);
    c[hiPos + 1] = static_cast<uint8_t>(static_cast<uint16_t>(d) & 0xFFU);
  };

  emit({0x34U, 0x35U}); // PSHX; PSHY

  // 1) Lazy-init zero-ref SRAM $3A50..$3A56
  emit({0xF6U, 0x3AU, 0x50U, 0xC1U, 0xA6U});
  const size_t beqInited = c.size() + 1U; emit({0x27U, 0x00U});
  emit({0x87U, 0xC7U, 0x7CU, 0x3AU, 0x51U, 0x7CU, 0x3AU, 0x53U, 0x7CU, 0x3AU, 0x55U});
  emit({0xC6U, 0xA6U, 0x7BU, 0x3AU, 0x50U});
  patchRel(beqInited, c.size());

  // 2) Point X to EEPROM $0FE0 if valid 'GK', else Bank 5 Flash $BE68
  emit({0xCEU, 0x0FU, 0xE0U, 0xE6U, 0x00U, 0xC1U, 0x47U, 0x26U, 0x06U, 0xE6U, 0x01U, 0xC1U, 0x4BU, 0x27U, 0x03U,
        0xCEU, 0xBEU, 0x68U});

  // 3) Mirror flags (4,X -> $3A58) & param7 (12,X -> $3A5E) and service active Window Roll-Down
  emit({0x18U, 0x0DU, 0x04U, 0x3AU, 0x58U,
        0x18U, 0x0DU, 0x0CU, 0x3AU, 0x5EU,
        0x4AU, 0x9FU, 0x20U, 0x07U}); // CALL $9F20, $07

  // 4) Master Enable & RPM==0 / Key-OFF Reset
  emit({0xA6U, 0x03U});
  const size_t bplResetExit = c.size() + 1U; emit({0x2AU, 0x00U});
  emit({0xE6U, 0x04U, 0xC5U, 0x03U});
  const size_t beqResetExit = c.size() + 1U; emit({0x27U, 0x00U});

  emit({0xFCU, 0x23U, 0x9DU});
  const size_t bneRpmRunning = c.size() + 1U; emit({0x26U, 0x00U});
  const size_t brclrIgnReset = c.size() + 4U; emit({0x1FU, 0x23U, 0x91U, 0x0CU, 0x00U});
  emit({0xF6U, 0x3AU, 0x51U, 0xC1U, 0x01U});
  const size_t blsResetNow = c.size() + 1U; emit({0x23U, 0x00U});
  emit({0x72U, 0x3AU, 0x52U, 0xF6U, 0x3AU, 0x52U, 0xC1U, 0x0AU});
  const size_t bloWaitTen = c.size() + 1U; emit({0x25U, 0x00U});

  const size_t lblResetState = c.size();
  patchRel(bplResetExit, lblResetState);
  patchRel(beqResetExit, lblResetState);
  patchRel(brclrIgnReset, lblResetState);
  patchRel(blsResetNow, lblResetState);
  emit({0x87U, 0xC7U, 0x7CU, 0x3AU, 0x51U});

  const size_t lblRetTop = c.size();
  patchRel(bloWaitTen, lblRetTop);
  emit({0x31U, 0x30U, 0x0AU}); // shared early return: PULY; PULX; RTC

  // 5) Engine Running
  patchRel(bneRpmRunning, c.size());
  emit({0xF6U, 0x3AU, 0x51U});
  const size_t bneNotPhase0 = c.size() + 1U; emit({0x26U, 0x00U});
  emit({0xFCU, 0x23U, 0x9DU, 0x8CU, 0x03U, 0x84U}); // RPM > 900?
  emit({0x23U, 0x00U}); patchRel(c.size() - 1U, lblRetTop); // BLS -> lblRetTop
  emit({0x4AU, 0xBFU, 0xD8U, 0x02U, 0x7BU, 0x3AU, 0x53U});
  emit({0x79U, 0x3AU, 0x52U, 0xC6U, 0x01U, 0x7BU, 0x3AU, 0x51U});
  emit({0x20U, 0x00U}); patchRel(c.size() - 1U, lblRetTop); // BRA -> lblRetTop

  patchRel(bneNotPhase0, c.size());
  emit({0xC1U, 0x03U});
  const size_t bloNotPhase3 = c.size() + 1U; emit({0x25U, 0x00U});
  emit({0x79U, 0x3AU, 0x52U});
  emit({0x20U, 0x00U}); patchRel(c.size() - 1U, lblRetTop);
  patchRel(bloNotPhase3, c.size());

  // Front-panel Touch-to-Cancel (flags bit 0x08)
  emit({0xE6U, 0x04U, 0xC5U, 0x08U});
  const size_t beqNoTouchChk = c.size() + 1U; emit({0x27U, 0x00U});
  emit({0x4AU, 0xBFU, 0xD8U, 0x02U, 0xF1U, 0x3AU, 0x53U});
  const size_t beqNoTouch = c.size() + 1U; emit({0x27U, 0x00U});
  emit({0xC6U, 0x03U, 0x7BU, 0x3AU, 0x51U});
  emit({0x20U, 0x00U}); patchRel(c.size() - 1U, lblRetTop);

  patchRel(beqNoTouchChk, c.size());
  patchRel(beqNoTouch, c.size());

  emit({0xF6U, 0x3AU, 0x51U, 0xC1U, 0x01U});
  const size_t lbnePhase2 = c.size() + 2U; emit({0x18U, 0x26U, 0x00U, 0x00U});

  // Phase 1: RPM > 900 for param8 ticks + VBAT>=12.0V + Flaps Idle
  emit({0xFCU, 0x23U, 0x9DU, 0x8CU, 0x03U, 0x84U});
  const size_t bhiRpmOkP1 = c.size() + 1U; emit({0x22U, 0x00U});
  emit({0x79U, 0x3AU, 0x52U});
  emit({0x20U, 0x00U}); patchRel(c.size() - 1U, lblRetTop);

  patchRel(bhiRpmOkP1, c.size());
  emit({0xE6U, 0x0DU, 0x26U, 0x02U, 0xC6U, 0x1EU});
  emit({0xB6U, 0x3AU, 0x52U, 0x18U, 0x11U});
  const size_t bhsDelayDone = c.size() + 1U; emit({0x24U, 0x00U});
  emit({0x72U, 0x3AU, 0x52U});
  emit({0x20U, 0x00U}); patchRel(c.size() - 1U, lblRetTop);

  patchRel(bhsDelayDone, c.size());
  emit({0xF6U, 0x23U, 0x9AU, 0xC1U, 0x78U});
  emit({0x25U, 0x00U}); patchRel(c.size() - 1U, lblRetTop); // BLO -> lblRetTop
  emit({0xF6U, 0x28U, 0x6EU, 0xFAU, 0x28U, 0xF4U});
  emit({0x26U, 0x00U}); patchRel(c.size() - 1U, lblRetTop); // BNE -> lblRetTop

  // Skip Stage 1 if coolant ($23A3) is already >= param0
  emit({0xE6U, 0x04U, 0xC4U, 0x12U, 0xC1U, 0x12U});
  const size_t bneDoStage1 = c.size() + 1U; emit({0x26U, 0x00U});
  const size_t brsetCltInv1 = c.size() + 4U; emit({0x1EU, 0x23U, 0xA2U, 0x04U, 0x00U});
  emit({0xF6U, 0x23U, 0xA3U});
  const size_t beqCltZero1 = c.size() + 1U; emit({0x27U, 0x00U});
  emit({0xC1U, 0xFFU});
  const size_t beqCltFf1 = c.size() + 1U; emit({0x27U, 0x00U});
  emit({0xE1U, 0x05U});
  const size_t lbhsJumpStage2 = c.size() + 2U; emit({0x18U, 0x24U, 0x00U, 0x00U});

  const size_t lblDoStage1 = c.size();
  patchRel(bneDoStage1, lblDoStage1);
  patchRel(brsetCltInv1, lblDoStage1);
  patchRel(beqCltZero1, lblDoStage1);
  patchRel(beqCltFf1, lblDoStage1);
  emit({0xE6U, 0x04U, 0xC5U, 0x01U});
  const size_t beqSkipStg1Call = c.size() + 1U; emit({0x27U, 0x00U});
  emit({0xECU, 0x06U, 0x7CU, 0x3AU, 0x59U, 0xE6U, 0x08U, 0x7BU, 0x3AU, 0x5BU});
  emit({0x87U, 0x4AU, 0xBEU, 0xD6U, 0x06U});
  emit({0x87U, 0x4AU, 0xBFU, 0xA0U, 0x03U});
  patchRel(beqSkipStg1Call, c.size());
  emit({0x4AU, 0xBFU, 0xD8U, 0x02U, 0x7BU, 0x3AU, 0x53U});
  emit({0x79U, 0x3AU, 0x52U});
  emit({0xC6U, 0x02U, 0xA6U, 0x04U, 0x85U, 0x02U, 0x26U, 0x02U, 0xC6U, 0x03U, 0x7BU, 0x3AU, 0x51U});
  const size_t lblMidRet = c.size();
  emit({0x31U, 0x30U, 0x0AU});

  // Phase 2: Wait for $23A3 (0x170 Coolant_C + 40) >= param0 (5,X)
  patchRel16(lbnePhase2, c.size());
  emit({0x79U, 0x3AU, 0x52U});
  emit({0xF6U, 0x23U, 0x9AU, 0xC1U, 0x78U});
  emit({0x25U, 0x00U}); patchRel(c.size() - 1U, lblMidRet);
  emit({0xF6U, 0x28U, 0x6EU, 0xFAU, 0x28U, 0xF4U});
  emit({0x26U, 0x00U}); patchRel(c.size() - 1U, lblMidRet);
  emit({0x1EU, 0x23U, 0xA2U, 0x04U, 0x00U}); patchRel(c.size() - 1U, lblMidRet);
  emit({0xF6U, 0x23U, 0xA3U});
  emit({0x27U, 0x00U}); patchRel(c.size() - 1U, lblMidRet);
  emit({0xC1U, 0xFFU});
  emit({0x27U, 0x00U}); patchRel(c.size() - 1U, lblMidRet);
  emit({0xE1U, 0x05U});
  emit({0x25U, 0x00U}); patchRel(c.size() - 1U, lblMidRet);

  // Trigger Stage 2 + Optional MSCAN0 Window Roll-Down via Bank 8 $9F78!
  patchRel16(lbhsJumpStage2, c.size());
  emit({0xECU, 0x09U, 0x7CU, 0x3AU, 0x59U, 0xE6U, 0x0BU, 0x7BU, 0x3AU, 0x5BU});
  emit({0x4AU, 0x9FU, 0x78U, 0x07U}); // CALL $9F78, $07
  emit({0x31U, 0x30U, 0x0AU});
  return ok;
}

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

  // Locate 0x200-aligned file offsets of Bank 1, Bank 2, Bank 3, Bank 4, Bank 5, Bank 6, and Bank 8
  size_t fOff = 84U;
  size_t b1Off = 0U, b2Off = 0U, b3Off = 0U, b4Off = 0U, b5Off = 0U, b6Off = 0U, b8Off = 0U;
  for (int r = 0; r < 9; ++r) {
    const uint32_t addr = rdBe32(&inGbf[12 + r * 8]);
    const uint32_t sz   = rdBe32(&inGbf[16 + r * 8]);
    const size_t al     = ((size_t)sz + 511U) / 512U * 512U;
    if (addr == 0x18000UL) b1Off = fOff;
    if (addr == 0x28000UL) b2Off = fOff;
    if (addr == 0x38000UL) b3Off = fOff;
    if (addr == 0x48000UL) b4Off = fOff;
    if (addr == 0x58000UL) b5Off = fOff;
    if (addr == 0x68000UL) b6Off = fOff;
    if (addr == 0x79E00UL) b8Off = fOff;
    fOff += al;
  }
  if (!b1Off || !b2Off || !b3Off || !b4Off || !b5Off || !b6Off || !b8Off || fOff != kAcc12758248CaGbfBytes) {
    outErr = L"Fail-Closed Bank Layout Mismatch in 12758248CA GBF.";
    return false;
  }

  std::vector<uint8_t> stock = inGbf;
  if (memcmp(stock.data() + b1Off + 0x1C54U, acc_hcs12::kPatch19C54, 5U) == 0 ||
      memcmp(stock.data() + b1Off + 0x1C54U, acc_hcs12::kLegacyBd19C54, 5U) == 0) {
    memcpy(stock.data() + b1Off + 0x1C54U, acc_hcs12::kStock19C54, 5U);
    memset(stock.data() + b1Off + 0x3FA4U, 0xFF, 0x4000U - 0x3FA4U);
    memcpy(stock.data() + b2Off + 0x21DDU, acc_hcs12::kStock2A1DE, 3U);
    memset(stock.data() + b2Off + 0x3FC5U, 0xFF, 0x4000U - 0x3FC5U);
    memset(stock.data() + b3Off + 0x3F94U, 0xFF, 0x4000U - 0x3F94U);
    memcpy(stock.data() + b4Off + 0x039EU, acc_hcs12::kStock4839E, 10U);
    memset(stock.data() + b5Off + 0x3E65U, 0xFF, 0x4000U - 0x3E65U);
    memset(stock.data() + b6Off + 0x3EB8U, 0xFF, 0x4000U - 0x3EB8U);
    memset(stock.data() + b8Off + 0x006CU, 0xFF, 0x0200U - 0x006CU);
    wrBe32(&stock[16 + 1 * 8], 0x00003FA4UL);
    wrBe32(&stock[16 + 2 * 8], 0x00003FC5UL);
    wrBe32(&stock[16 + 3 * 8], 0x00003F94UL);
    wrBe32(&stock[16 + 5 * 8], 0x00003E65UL);
    wrBe32(&stock[16 + 6 * 8], 0x00003EB8UL);
    wrBe32(&stock[16 + 8 * 8], 0x0000006CUL);
    wrBe16(stock.data(), 0x852CU);
  }

  if (gunkdong_crc32_ieee(stock.data(), (uint32_t)stock.size()) != kAcc12758248CaStockCrc32 ||
      memcmp(stock.data() + b1Off + 0x1C54U, acc_hcs12::kStock19C54, 5U) != 0 ||
      memcmp(stock.data() + b2Off + 0x21DDU, acc_hcs12::kStock2A1DE, 3U) != 0 ||
      memcmp(stock.data() + b4Off + 0x039EU, acc_hcs12::kStock4839E, 10U) != 0) {
    outErr = L"Fail-Closed CRC32/Hook Mismatch: Input file is not a genuine 12758248CA image!";
    return false;
  }

  if (restoreStock) {
    outGbf = std::move(stock);
    return true;
  }

  outGbf = stock;
  for (size_t i = 0x3FA8U; i < 0x4000U; ++i) {
    if (outGbf[b1Off + i] != 0xFFU) { outErr = L"Bank 1 cave 0x1BFA8 not clean 0xFF."; return false; }
  }
  for (size_t i = 0x3FC5U; i < 0x4000U; ++i) {
    if (outGbf[b2Off + i] != 0xFFU) { outErr = L"Bank 2 cave 0x2BFC5 not clean 0xFF."; return false; }
  }
  for (size_t i = 0x3F94U; i < 0x4000U; ++i) {
    if (outGbf[b3Off + i] != 0xFFU) { outErr = L"Bank 3 cave 0x3BF94 not clean 0xFF."; return false; }
  }
  for (size_t i = 0x3E65U; i < 0x4000U; ++i) {
    if (outGbf[b5Off + i] != 0xFFU) { outErr = L"Bank 5 cave 0x5BE65 not clean 0xFF."; return false; }
  }
  for (size_t i = 0x3EB8U; i < 0x4000U; ++i) {
    if (outGbf[b6Off + i] != 0xFFU) { outErr = L"Bank 6 cave 0x6BEB8 not clean 0xFF."; return false; }
  }
  for (size_t i = 0x006CU; i < 0x0200U; ++i) {
    if (outGbf[b8Off + i] != 0xFFU) { outErr = L"Bank 8 cave 0x79E6C not clean 0xFF."; return false; }
  }

  std::vector<uint8_t> cSeats3, cGate5, cEng5, cStg6, cWin8;
  const bool okSeats3 = acc_hcs12::buildAccSeats3BFA0(cSeats3);
  acc_hcs12::buildAccGate5BE80(cGate5);
  const bool okEng5   = acc_hcs12::buildAccEngine5BEA8(cEng5);
  const bool okStg6   = acc_hcs12::buildAccStageApplier6BEC0(cStg6);
  const bool okWin8   = acc_hcs12::buildAccWinTx79E70(cWin8);
  if (!okSeats3 || !okEng5 || !okStg6 || !okWin8 ||
      cGate5.size() > 0x28U ||
      (0x3FA0U + cSeats3.size()) > 0x4000U ||
      (0x3EA0U + cEng5.size()) > 0x4000U ||
      (0x3EC0U + cStg6.size()) > 0x4000U ||
      (0x0070U + cWin8.size()) > 0x0200U) {
    outErr = L"Internal Cave Bounds / Branch Overflow in 16_ACC HCS12 builder!";
    return false;
  }

  memcpy(outGbf.data() + b1Off + 0x1C54U, acc_hcs12::kPatch19C54, 5U);
  memcpy(outGbf.data() + b1Off + 0x3FA8U, acc_hcs12::kStub1BFA8, sizeof(acc_hcs12::kStub1BFA8));
  memcpy(outGbf.data() + b1Off + 0x3FC0U, acc_hcs12::kDesc1BFC0, sizeof(acc_hcs12::kDesc1BFC0));
  wrBe32(&outGbf[16 + 1 * 8], 0x00003FD0UL);

  memcpy(outGbf.data() + b2Off + 0x21DDU, acc_hcs12::kPatch2A1DE, 3U);
  memcpy(outGbf.data() + b2Off + 0x3FD0U, acc_hcs12::kStub2BFD0, sizeof(acc_hcs12::kStub2BFD0));
  memcpy(outGbf.data() + b2Off + 0x3FD8U, acc_hcs12::kSubPanelSig2BFD8, sizeof(acc_hcs12::kSubPanelSig2BFD8));
  wrBe32(&outGbf[16 + 2 * 8], 0x00003FF6UL);

  memcpy(outGbf.data() + b3Off + 0x3FA0U, cSeats3.data(), cSeats3.size());
  wrBe32(&outGbf[16 + 3 * 8], static_cast<uint32_t>(0x3FA0U + cSeats3.size()));

  memcpy(outGbf.data() + b4Off + 0x039EU, acc_hcs12::kPatch4839E, 10U);

  memcpy(outGbf.data() + b5Off + 0x3E68U, &opt, sizeof(opt));
  memcpy(outGbf.data() + b5Off + 0x3E78U, cGate5.data(), cGate5.size());
  memcpy(outGbf.data() + b5Off + 0x3EA0U, cEng5.data(), cEng5.size());
  wrBe32(&outGbf[16 + 5 * 8], static_cast<uint32_t>(0x3EA0U + cEng5.size()));

  memcpy(outGbf.data() + b6Off + 0x3EC0U, cStg6.data(), cStg6.size());
  wrBe32(&outGbf[16 + 6 * 8], static_cast<uint32_t>(0x3EC0U + cStg6.size()));

  memcpy(outGbf.data() + b8Off + 0x0070U, cWin8.data(), cWin8.size());
  wrBe32(&outGbf[16 + 8 * 8], static_cast<uint32_t>(0x0070U + cWin8.size()));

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
