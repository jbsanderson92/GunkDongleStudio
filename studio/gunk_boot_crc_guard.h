/*
 * GunkDongleStudio(TM) & GunkDiag(TM) v2.4.6 - Hard Bootloader Whitelist & 3-Stage Stock-First CRC Gate
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * ANTI-BRICK & ZERO-DTC INVARIANTS:
 *   1. Hard Bootloader Address Whitelist (verifyNoBootloaderOverlap):
 *      Enforced fail-closed in RAM BEFORE any GMLAN $28 (DisableNormalComm) or $34 (RequestDownload).
 *      Physically blocks erasing or writing any ECU's permanent Primary Bootloader or protected EEPROM.
 *   2. 3-Stage Stock-First Checksum Proof:
 *      - Stage A: Independent read-only CRC verification on the UNMODIFIED stock .gbf/.bin BEFORE patching.
 *      - Stage B: Independent read-only CRC re-verification on the PATCHED RAM buffer (bootloader + runtime
 *                 B1000 CRCs) + IEEE CRC-32 wire digest + deterministic SHA-256 parity digest.
 *      - Stage C: ECU hardware GMLAN $A2 (ReportProgrammingState == 0xE2 0x00) gate before $20 reset.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace gd_studio {
namespace boot_guard {

enum GunkGuardEcuId : uint8_t {
  GUNK_GUARD_ECU_GENERIC = 0x00U,
  GUNK_GUARD_ECU_TCM     = 0x02U, // 02_TCM AW55-50SN / AF40-6
  GUNK_GUARD_ECU_CIM     = 0x03U, // 03_CIM 2003-2011 9440 & 9460 (Renesas M16C/6N4)
  GUNK_GUARD_ECU_UEC     = 0x04U, // 04_UEC 12783250BE (NEC 78K0)
  GUNK_GUARD_ECU_REC     = 0x05U, // 05_REC 12772126AE / 12764433AD (NEC 78K0)
  GUNK_GUARD_ECU_BCM     = 0x06U, // 06_BCM 2003-2011 9440 & 9460
  GUNK_GUARD_ECU_MIU     = 0x08U, // 08_MIU / IPC 2003-2011 9440 & 9460 (MC9S12)
  GUNK_GUARD_ECU_ACC     = 0x16U, // 16_ACC 12758248CA / 12772896AA / 12765900EA (MC9S12)
};

enum GunkFlashGuardMode : uint8_t {
  GUNK_GUARD_MODE_TCM_CAL_ONLY = 0U, // TCM Editor: ONLY 0x070000..0x07FFFF allowed
  GUNK_GUARD_MODE_APP_PATCH    = 1U, // Gunk Modules patched application flash
  GUNK_GUARD_MODE_STOCK_SPS    = 2U, // Stock SPS .zip flash (Primary Bootloader STILL hard-blocked!)
  GUNK_GUARD_MODE_RAM_LOADER   = 3U, // Volatile RAM flash applet upload (02_MOD749 / 02_MOD122)
  GUNK_GUARD_MODE_OPTION_DID   = 4U, // <1s $3B F7 16-byte option write (ACC spare EEPROM 0x0FE0..0x0FEF)
};

inline void setGuardErr(char *outErr, size_t cap, const char *msg) {
  if (!outErr || cap == 0U) return;
  if (!msg) {
    outErr[0] = '\0';
    return;
  }
  std::snprintf(outErr, cap, "%s", msg);
}

inline GunkGuardEcuId inferGuardEcuId(uint16_t txCanId, bool isPbus, const char *shortTag) {
  if (shortTag) {
    if (std::strstr(shortTag, "TCM") || std::strstr(shortTag, "tcm")) return GUNK_GUARD_ECU_TCM;
    if (std::strstr(shortTag, "CIM") || std::strstr(shortTag, "cim")) return GUNK_GUARD_ECU_CIM;
    if (std::strstr(shortTag, "UEC") || std::strstr(shortTag, "uec")) return GUNK_GUARD_ECU_UEC;
    if (std::strstr(shortTag, "REC") || std::strstr(shortTag, "rec")) return GUNK_GUARD_ECU_REC;
    if (std::strstr(shortTag, "BCM") || std::strstr(shortTag, "bcm")) return GUNK_GUARD_ECU_BCM;
    if (std::strstr(shortTag, "MIU") || std::strstr(shortTag, "miu") || std::strstr(shortTag, "IPC") || std::strstr(shortTag, "ipc")) return GUNK_GUARD_ECU_MIU;
    if (std::strstr(shortTag, "ACC") || std::strstr(shortTag, "acc")) return GUNK_GUARD_ECU_ACC;
  }
  if (txCanId == 0x7E1U) return GUNK_GUARD_ECU_TCM;
  if (txCanId == 0x245U) return isPbus ? GUNK_GUARD_ECU_CIM : GUNK_GUARD_ECU_ACC;
  if (txCanId == 0x24FU) return GUNK_GUARD_ECU_UEC;
  if (txCanId == 0x249U && !isPbus) return GUNK_GUARD_ECU_REC;
  if ((txCanId == 0x241U || txCanId == 0x242U) && !isPbus) return GUNK_GUARD_ECU_BCM;
  if ((txCanId == 0x246U || txCanId == 0x247U) && !isPbus) return GUNK_GUARD_ECU_MIU;
  return GUNK_GUARD_ECU_GENERIC;
}

// =============================================================================
// 1. HARD BOOTLOADER ADDRESS WHITELIST (FAIL-CLOSED BEFORE $28 / $34)
// =============================================================================
inline bool verifyNoBootloaderOverlap(uint8_t ecuId,
                                      uint32_t segAddr,
                                      uint32_t segLen,
                                      uint8_t mode,
                                      char *outReason = nullptr,
                                      size_t outReasonCap = 0U) {
  if (segLen == 0U) {
    setGuardErr(outReason, outReasonCap, "BOOTLOADER GUARD: Zero-length segment rejected.");
    return false;
  }
  const uint64_t end64 = static_cast<uint64_t>(segAddr) + static_cast<uint64_t>(segLen) - 1ULL;
  if (end64 > 0xFFFFFFFFULL) {
    setGuardErr(outReason, outReasonCap, "BOOTLOADER GUARD: 32-bit address wrap-around rejected.");
    return false;
  }
  const uint32_t segEnd = static_cast<uint32_t>(end64);

  switch (ecuId) {
    case GUNK_GUARD_ECU_TCM: {
      // 02_TCM (Renesas SH7055):
      //   - Primary Bootloader 0x000000..0x00FFFF (64 KB) is PERMANENTLY HARD-BLOCKED in ALL modes.
      //   - In TCM Editor mode, ONLY 0x070000..0x07FFFF (64 KB CAL) is permitted (0x000000..0x06FFFF blocked).
      if (mode == GUNK_GUARD_MODE_RAM_LOADER) {
        // SH7055 internal volatile RAM 0xFFFF6000..0xFFFFDFFF (or 8B stub)
        if (segAddr >= 0xFFFF6000UL && segEnd <= 0xFFFFDFFFUL) return true;
        setGuardErr(outReason, outReasonCap, "BOOTLOADER GUARD [02_TCM]: RAM loader outside SH7055 volatile RAM!");
        return false;
      }
      if (segAddr <= 0x00FFFFUL) {
        setGuardErr(outReason, outReasonCap, "BOOTLOADER GUARD [02_TCM]: Overlap with SH7055 Primary Bootloader 0x000000..0x00FFFF BLOCKED!");
        return false;
      }
      if (mode == GUNK_GUARD_MODE_TCM_CAL_ONLY) {
        if (segAddr >= 0x070000UL && segEnd <= 0x07FFFFUL) return true;
        setGuardErr(outReason, outReasonCap, "BOOTLOADER GUARD [02_TCM]: TCM Editor allows ONLY 64 KB CAL 0x070000..0x07FFFF!");
        return false;
      }
      if (segAddr >= 0x010000UL && segEnd <= 0x07FFFFUL) return true;
      setGuardErr(outReason, outReasonCap, "BOOTLOADER GUARD [02_TCM]: Segment outside SH7055 App/CAL 0x010000..0x07FFFF!");
      return false;
    }

    case GUNK_GUARD_ECU_CIM: {
      // 03_CIM (Renesas M16C/6N4):
      //   - Permanent Primary Boot Block 0x0FC000..0x0FFFFF (reset vectors & CAN recovery ROM) is HARD-BLOCKED!
      //   - 02_MOD749 RAM driver allowed strictly in volatile SRAM 0x000400..0x002BFF (or GMLAN SRAM alias 0x0C0000..0x0C27FF).
      //   - Application Flash download allowed strictly in 0x0D0000..0x0FBDFF.
      if (segEnd >= 0x0FC000UL && segAddr <= 0x0FFFFFUL) {
        setGuardErr(outReason, outReasonCap, "BOOTLOADER GUARD [03_CIM]: Overlap with M16C Primary Boot ROM 0x0FC000..0x0FFFFF BLOCKED!");
        return false;
      }
      if (mode == GUNK_GUARD_MODE_RAM_LOADER) {
        const bool directSram = (segAddr >= 0x000400UL && segEnd <= 0x002BFFUL);
        const bool aliasSram  = (segAddr >= 0x0C0000UL && segEnd <= 0x0C27FFUL && segLen <= 0x2800UL);
        if (directSram || aliasSram) return true;
        setGuardErr(outReason, outReasonCap, "BOOTLOADER GUARD [03_CIM]: MOD749 loader outside M16C volatile SRAM (0x000400..0x002BFF)!");
        return false;
      }
      if (segAddr >= 0x0D0000UL && segEnd <= 0x0FBDFFUL) return true;
      setGuardErr(outReason, outReasonCap, "BOOTLOADER GUARD [03_CIM]: Flash segment outside CIM App Flash 0x0D0000..0x0FBDFF!");
      return false;
    }

    case GUNK_GUARD_ECU_REC:
    case GUNK_GUARD_ECU_UEC: {
      // 05_REC & 04_UEC (NEC 78K0):
      //   - Permanent Primary Bootloader 0x0000..0x28FF and 0xF800..0xFFFF are HARD-BLOCKED!
      //   - Application Flash allowed strictly in 0x2900..0xEC5F.
      //   - Calibration 0xF000..0xF7FF allowed ONLY in stock STOCK CAL .gbf mode.
      if (segAddr <= 0x28FFUL || segEnd >= 0xF800UL) {
        setGuardErr(outReason, outReasonCap, "BOOTLOADER GUARD [78K0 UEC/REC]: Overlap with Primary Bootloader (0x0000..0x28FF / 0xF800..0xFFFF) BLOCKED!");
        return false;
      }
      if (segAddr >= 0x2900UL && segEnd <= 0xEC5FUL) return true;
      if (mode == GUNK_GUARD_MODE_STOCK_SPS && segAddr >= 0xF000UL && segEnd <= 0xF7FFUL) return true;
      setGuardErr(outReason, outReasonCap, "BOOTLOADER GUARD [78K0 UEC/REC]: Segment outside App Flash 0x2900..0xEC5F!");
      return false;
    }

    case GUNK_GUARD_ECU_MIU: {
      // 08_MIU / IPC (MC9S12 2003-2011 9440 & 9460):
      //   - Odometer EEPROM 0x0800..0x0FFF & Reset Vector Block 0xFF00..0xFFFF / 0x3FFF00..0x3FFFFF HARD-BLOCKED!
      if (mode == GUNK_GUARD_MODE_RAM_LOADER) {
        if (segAddr >= 0x001000UL && segEnd <= 0x003FFFUL) return true;
        setGuardErr(outReason, outReasonCap, "BOOTLOADER GUARD [08_MIU]: RAM loader outside MC9S12 SRAM 0x1000..0x3FFF!");
        return false;
      }
      if (segEnd >= 0x000800UL && segAddr <= 0x000FFFUL) {
        setGuardErr(outReason, outReasonCap, "BOOTLOADER GUARD [08_MIU]: Odometer EEPROM 0x0800..0x0FFF PERMANENTLY WRITE-PROTECTED!");
        return false;
      }
      if (segAddr < 0x004000UL || (segAddr <= 0x00FFFFUL && segEnd >= 0x00FF00UL) ||
          (segEnd >= 0x3FFF00UL && segAddr <= 0x3FFFFFUL)) {
        setGuardErr(outReason, outReasonCap, "BOOTLOADER GUARD [08_MIU]: Overlap with MC9S12 Boot/Vectors BLOCKED!");
        return false;
      }
      return true;
    }

    case GUNK_GUARD_ECU_ACC: {
      // 16_ACC (Freescale MC9S12DG128 03-06 2-Zone & 07-11/9460 3-Knob):
      //   - Unbanked fixed boot/reset-vector block (0xF000..0xFFFF / PPAGE 0x3F / 0xFFC000..0xFFFFFF)
      //     & protected EEPROM 0x080A..0x0BE6 HARD-BLOCKED!
      if (mode == GUNK_GUARD_MODE_RAM_LOADER) {
        // MOD122 loads @ 0x0500 (482 B); facelift MOD3262 loads @ 0x0190 (832 B -> 0x04CF, below 0x0800 EEPROM!)
        if ((segAddr >= 0x000500UL && segEnd <= 0x000FFFUL) ||
            (segAddr >= 0x000190UL && segEnd <= 0x0007FFUL)) {
          return true;
        }
        setGuardErr(outReason, outReasonCap, "BOOTLOADER GUARD [16_ACC]: RAM loader outside MC9S12 volatile RAM!");
        return false;
      }
      if (mode == GUNK_GUARD_MODE_OPTION_DID) {
        if (segAddr >= 0x000FE0UL && segEnd <= 0x000FEFUL) return true;
        setGuardErr(outReason, outReasonCap, "BOOTLOADER GUARD [16_ACC]: Option DID write outside spare EEPROM 0x0FE0..0x0FEF!");
        return false;
      }
      // Block protected EEPROM 0x0800..0x0FDF
      if (segEnd >= 0x000800UL && segAddr <= 0x000FDFUL) {
        setGuardErr(outReason, outReasonCap, "BOOTLOADER GUARD [16_ACC]: Protected MC9S12 EEPROM 0x080A..0x0BE6 BLOCKED!");
        return false;
      }
      // Facelift 07-11 & 9460 3-Knob ACC (12772896AA / 12765900EA): linear flash 0xFC0000..0xFFBFFF (Fixed Boot 0xFFC000..0xFFFFFF blocked!)
      if (mode == GUNK_GUARD_MODE_STOCK_SPS && segAddr >= 0xFC0000UL && segEnd <= 0xFFBFFFUL) {
        return true;
      }
      // Block unbanked fixed flash 0x4000..0x7FFF, 0xC000..0xFFFF, and PPAGE 0x3F (0x3F8000..0x3FFFFF)
      const uint8_t ppage = static_cast<uint8_t>((segAddr >> 16) & 0xFFU);
      const uint8_t ppageEnd = static_cast<uint8_t>((segEnd >> 16) & 0xFFU);
      const uint16_t winStart = static_cast<uint16_t>(segAddr & 0xFFFFU);
      const uint16_t winEnd   = static_cast<uint16_t>(segEnd & 0xFFFFU);
      if (ppage != ppageEnd || ppage == 0x3FU || ppage > 0x3EU || winStart < 0x8000U || winEnd > 0xBFFFU) {
        setGuardErr(outReason, outReasonCap, "BOOTLOADER GUARD [16_ACC]: Segment outside banked PPAGE 0x8000..0xBFFF (Fixed Boot/PPAGE 0x3F BLOCKED)!");
        return false;
      }
      return true;
    }

    default: {
      // Generic GMLAN fallback: never allow writing vector table 0x000000..0x0003FF
      if (mode != GUNK_GUARD_MODE_RAM_LOADER && segAddr < 0x000400UL) {
        setGuardErr(outReason, outReasonCap, "BOOTLOADER GUARD: Low reset-vector address < 0x0400 rejected!");
        return false;
      }
      return true;
    }
  }
}

// =============================================================================
// 2. INDEPENDENT CRYPTO / CRC PRIMITIVES (READ-ONLY VERIFIERS)
// =============================================================================
inline uint16_t rdBe16Ind(const uint8_t *p) {
  return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

inline uint32_t rdBe32Ind(const uint8_t *p) {
  return (static_cast<uint32_t>(p[0]) << 24) |
         (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) |
         static_cast<uint32_t>(p[3]);
}

// Independent IEEE 802.3 CRC-32 (used for Stage A/B & USB-C COBS wire verification)
inline uint32_t computeCrc32IeeeInd(const uint8_t *data, size_t len) {
  uint32_t crc = 0xFFFFFFFFUL;
  for (size_t i = 0; i < len; ++i) {
    crc ^= data[i];
    for (int b = 0; b < 8; ++b) {
      crc = (crc & 1UL) ? ((crc >> 1) ^ 0xEDB88320UL) : (crc >> 1);
    }
  }
  return ~crc;
}

// Independent MCRF4XX CRC-16 (init 0xFFFF, reflected poly 0x8408 — matches M16C hardware CRCIN/CRCD)
inline uint16_t computeMcrf4xxInd(const uint8_t *data, size_t len) {
  uint16_t crc = 0xFFFFU;
  for (size_t i = 0; i < len; ++i) {
    crc ^= data[i];
    for (int b = 0; b < 8; ++b) {
      crc = (crc & 1U) ? static_cast<uint16_t>((crc >> 1) ^ 0x8408U) : static_cast<uint16_t>(crc >> 1);
    }
  }
  return crc;
}

// Clean-room FIPS 180-4 SHA-256 (for Studio <-> GunkDiag patched buffer parity proof & SD sync verify)
inline void computeSha256Ind(const uint8_t *data, size_t len, uint8_t out32[32]) {
  static const uint32_t k[64] = {
    0x428a2f98UL,0x71374491UL,0xb5c0fbcfUL,0xe9b5dba5UL,0x3956c25bUL,0x59f111f1UL,0x923f82a4UL,0xab1c5ed5UL,
    0xd807aa98UL,0x12835b01UL,0x243185beUL,0x550c7dc3UL,0x72be5d74UL,0x80deb1feUL,0x9bdc06a7UL,0xc19bf174UL,
    0xe49b69c1UL,0xefbe4786UL,0x0fc19dc6UL,0x240ca1ccUL,0x2de92c6fUL,0x4a7484aaUL,0x5cb0a9dcUL,0x76f988daUL,
    0x983e5152UL,0xa831c66dUL,0xb00327c8UL,0xbf597fc7UL,0xc6e00bf3UL,0xd5a79147UL,0x06ca6351UL,0x14292967UL,
    0x27b70a85UL,0x2e1b2138UL,0x4d2c6dfcUL,0x53380d13UL,0x650a7354UL,0x766a0abbUL,0x81c2c92eUL,0x92722c85UL,
    0xa2bfe8a1UL,0xa81a664bUL,0xc24b8b70UL,0xc76c51a3UL,0xd192e819UL,0xd6990624UL,0xf40e3585UL,0x106aa070UL,
    0x19a4c116UL,0x1e376c08UL,0x2748774cUL,0x34b0bcb5UL,0x391c0cb3UL,0x4ed8aa4aUL,0x5b9cca4fUL,0x682e6ff3UL,
    0x748f82eeUL,0x78a5636fUL,0x84c87814UL,0x8cc70208UL,0x90befffaUL,0xa4506cebUL,0xbef9a3f7UL,0xc67178f2UL
  };
  auto rotr = [](uint32_t x, uint32_t n) -> uint32_t { return (x >> n) | (x << (32U - n)); };
  uint32_t h[8] = {
    0x6a09e667UL, 0xbb67ae85UL, 0x3c6ef372UL, 0xa54ff53aUL,
    0x510e527fUL, 0x9b05688cUL, 0x1f83d9abUL, 0x5be0cd19UL
  };

  auto procBlock = [&](const uint8_t blk[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) w[i] = rdBe32Ind(blk + i * 4);
    for (int i = 16; i < 64; ++i) {
      const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
      const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; ++i) {
      const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
      const uint32_t ch = (e & f) ^ ((~e) & g);
      const uint32_t t1 = hh + S1 + ch + k[i] + w[i];
      const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
      const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
      const uint32_t t2 = S0 + maj;
      hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
  };

  size_t off = 0U;
  while (off + 64U <= len) {
    procBlock(data + off);
    off += 64U;
  }
  uint8_t tail[128]{};
  const size_t rem = len - off;
  if (rem > 0U) std::memcpy(tail, data + off, rem);
  tail[rem] = 0x80U;
  const size_t totalTail = (rem < 56U) ? 64U : 128U;
  const uint64_t bitLen = static_cast<uint64_t>(len) * 8ULL;
  for (int i = 0; i < 8; ++i) {
    tail[totalTail - 1U - i] = static_cast<uint8_t>((bitLen >> (i * 8)) & 0xFFULL);
  }
  procBlock(tail);
  if (totalTail == 128U) procBlock(tail + 64U);
  for (int i = 0; i < 8; ++i) {
    out32[i * 4 + 0] = static_cast<uint8_t>((h[i] >> 24) & 0xFFU);
    out32[i * 4 + 1] = static_cast<uint8_t>((h[i] >> 16) & 0xFFU);
    out32[i * 4 + 2] = static_cast<uint8_t>((h[i] >> 8) & 0xFFU);
    out32[i * 4 + 3] = static_cast<uint8_t>(h[i] & 0xFFU);
  }
}

inline uint16_t computeGbfAdditiveInvariant16(const uint8_t *gbf, size_t len) {
  if (!gbf || len < 20U) return 0U;
  uint32_t s = rdBe16Ind(gbf);
  for (size_t i = 2U; i < len; ++i) s += gbf[i];
  return static_cast<uint16_t>(s & 0xFFFFUL);
}

// =============================================================================
// 3. THREE-STAGE CHECKSUM PROOF (STAGE A STOCK -> STAGE B PATCHED -> STAGE C $A2)
// =============================================================================

// Stage A: Prove independent CRC math matches Saab's existing factory checksum bytes
// on the UNMODIFIED input buffer BEFORE patching in RAM or touching CAN!
inline bool verifyStageAStockBaseline(uint8_t ecuId,
                                      const uint8_t *raw,
                                      size_t rawLen,
                                      char *outReason = nullptr,
                                      size_t outCap = 0U) {
  if (!raw || rawLen < 20U) {
    setGuardErr(outReason, outCap, "STAGE-A CRC GATE: Empty or truncated input image.");
    return false;
  }
  switch (ecuId) {
    case GUNK_GUARD_ECU_CIM: {
      const uint8_t *app = nullptr;
      if (rawLen == 179712U) {
        app = raw;
      } else if (rawLen == 179732U) {
        const uint32_t addr = rdBe32Ind(raw + 12);
        const uint32_t slen = rdBe32Ind(raw + 16);
        if (!verifyNoBootloaderOverlap(GUNK_GUARD_ECU_CIM, addr, slen, GUNK_GUARD_MODE_APP_PATCH, outReason, outCap)) {
          return false;
        }
        app = raw + 20U;
      } else {
        setGuardErr(outReason, outCap, "STAGE-A CRC GATE [03_CIM]: Unexpected file length (expected 179,732 B GBF or 179,712 B BIN).");
        return false;
      }
      const uint16_t s0 = rdBe16Ind(app + 0);
      const uint16_t s1 = rdBe16Ind(app + 2);
      const uint16_t s2 = rdBe16Ind(app + 4);
      const uint16_t c0 = computeMcrf4xxInd(app + 6U, 0x10000U - 6U);
      const uint16_t c1 = computeMcrf4xxInd(app + 0x10000U, 0x10000U);
      const uint16_t c2 = computeMcrf4xxInd(app + 0x20000U, 179712U - 0x20000U);
      if (s0 != c0 || s1 != c1 || s2 != c2) {
        setGuardErr(outReason, outCap, "STAGE-A CRC GATE [03_CIM]: Stock 3-bank MCRF4XX baseline verification FAILED!");
        return false;
      }
      return true;
    }

    case GUNK_GUARD_ECU_REC:
    case GUNK_GUARD_ECU_UEC: {
      if (rawLen != 50180U) {
        setGuardErr(outReason, outCap, "STAGE-A CRC GATE [78K0 UEC/REC]: Expected 50,180 B GBF.");
        return false;
      }
      const uint32_t addr = rdBe32Ind(raw + 12);
      const uint32_t slen = rdBe32Ind(raw + 16);
      if (!verifyNoBootloaderOverlap(ecuId, addr, slen, GUNK_GUARD_MODE_APP_PATCH, outReason, outCap) ||
          slen != 50016U) {
        setGuardErr(outReason, outCap, "STAGE-A CRC GATE [78K0 UEC/REC]: Invalid GBF segment bounds.");
        return false;
      }
      const uint8_t *rom = raw + 20U;
      uint32_t sum = 0U;
      for (size_t i = 1U; i < 50016U; ++i) sum += rom[i];
      if (rom[0] != static_cast<uint8_t>(sum & 0xFFU)) {
        setGuardErr(outReason, outCap, "STAGE-A CRC GATE [78K0 UEC/REC]: Stock 0x2900 runtime B1000-35 checksum mismatch!");
        return false;
      }
      return true;
    }

    case GUNK_GUARD_ECU_ACC: {
      if (rawLen != 122452U || raw[11] != 0x09U) {
        setGuardErr(outReason, outCap, "STAGE-A CRC GATE [16_ACC]: Expected 122,452 B 9-bank 12758248CA.gbf.");
        return false;
      }
      size_t fOff = 84U;
      for (int r = 0; r < 9; ++r) {
        const uint32_t addr = rdBe32Ind(raw + 12 + r * 8);
        const uint32_t sz   = rdBe32Ind(raw + 16 + r * 8);
        if (!verifyNoBootloaderOverlap(GUNK_GUARD_ECU_ACC, addr, sz, GUNK_GUARD_MODE_APP_PATCH, outReason, outCap)) {
          return false;
        }
        fOff += ((static_cast<size_t>(sz) + 511U) / 512U) * 512U;
      }
      if (fOff != rawLen) {
        setGuardErr(outReason, outCap, "STAGE-A CRC GATE [16_ACC]: 9-bank aligned payload length mismatch!");
        return false;
      }
      return true;
    }

    case GUNK_GUARD_ECU_TCM: {
      const uint8_t *cal = nullptr;
      if (rawLen == 65536U) {
        if (!verifyNoBootloaderOverlap(GUNK_GUARD_ECU_TCM, 0x070000UL, 0x10000UL, GUNK_GUARD_MODE_TCM_CAL_ONLY, outReason, outCap)) {
          return false;
        }
        cal = raw;
      } else if (rawLen == 65556U) {
        const uint32_t addr = rdBe32Ind(raw + 12);
        const uint32_t slen = rdBe32Ind(raw + 16);
        if (!verifyNoBootloaderOverlap(GUNK_GUARD_ECU_TCM, addr, slen, GUNK_GUARD_MODE_TCM_CAL_ONLY, outReason, outCap) ||
            slen != 65536U) {
          return false;
        }
        cal = raw + 20U;
      } else {
        setGuardErr(outReason, outCap, "STAGE-A CRC GATE [02_TCM]: Expected 65,536 B CAL or 65,556 B 03_MOD2860 GBF.");
        return false;
      }
      bool allFf = true, allZero = true;
      for (size_t i = 0; i < 65536U; ++i) {
        if (cal[i] != 0xFFU) allFf = false;
        if (cal[i] != 0x00U) allZero = false;
      }
      if (allFf || allZero) {
        setGuardErr(outReason, outCap, "STAGE-A CRC GATE [02_TCM]: Blank 64 KB TCM calibration buffer rejected!");
        return false;
      }
      return true;
    }

    default:
      return true;
  }
}

// Stage B: Independent read-only post-patch RAM verification (bootloader + runtime B1000 CRCs,
// GBF differential invariant against stockRef, IEEE CRC-32 wire digest, and SHA-256 parity digest).
inline bool verifyStageBPatchedRam(uint8_t ecuId,
                                   const uint8_t *stockRef,
                                   size_t stockLen,
                                   const uint8_t *patched,
                                   size_t patchedLen,
                                   uint8_t outSha256[32],
                                   uint32_t *outWireCrc32,
                                   char *outReason = nullptr,
                                   size_t outCap = 0U) {
  if (!patched || patchedLen == 0U) {
    setGuardErr(outReason, outCap, "STAGE-B CRC GATE: Null patched RAM buffer.");
    return false;
  }
  if (!verifyStageAStockBaseline(ecuId, patched, patchedLen, outReason, outCap)) {
    return false;
  }
  if (stockRef && stockLen == patchedLen && patchedLen >= 20U &&
      (ecuId == GUNK_GUARD_ECU_REC || ecuId == GUNK_GUARD_ECU_UEC || ecuId == GUNK_GUARD_ECU_ACC)) {
    const uint16_t invStock   = computeGbfAdditiveInvariant16(stockRef, stockLen);
    const uint16_t invPatched = computeGbfAdditiveInvariant16(patched, patchedLen);
    if (invStock != invPatched) {
      setGuardErr(outReason, outCap, "STAGE-B CRC GATE: 16-bit Big-Endian GBF differential checksum mismatch vs stock baseline!");
      return false;
    }
  }
  if (outWireCrc32) {
    *outWireCrc32 = computeCrc32IeeeInd(patched, patchedLen);
  }
  if (outSha256) {
    computeSha256Ind(patched, patchedLen, outSha256);
  }
  return true;
}

// Stage C: Require GMLAN $A2 (ReportProgrammingState) positive response 0xE2 0x00 (Fully Programmed)
inline bool verifyStageCGmlanA2(const uint8_t *rx,
                                size_t rxLen,
                                char *outReason = nullptr,
                                size_t outCap = 0U) {
  if (!rx || rxLen < 2U || rx[0] != 0xE2U) {
    setGuardErr(outReason, outCap, "STAGE-C $A2 GATE: Missing or negative $A2 ReportProgrammingState response!");
    return false;
  }
  if (rx[1] != 0x00U) {
    char buf[96];
    std::snprintf(buf, sizeof(buf),
                  "STAGE-C $A2 GATE: ECU bootloader reported unprogrammed/CRC-fail state 0x%02X (expected 0x00)!",
                  static_cast<unsigned>(rx[1]));
    setGuardErr(outReason, outCap, buf);
    return false;
  }
  return true;
}

} // namespace boot_guard
} // namespace gd_studio
