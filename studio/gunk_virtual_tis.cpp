/*
 * GunkSuite(TM) - Shared Portable Offline Security Engine, Auto-SAS & Standalone Programmer
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "gunk_virtual_tis.h"

#include "cim_12842079_cal_patch.h"
#include "cim_12842079_gunk_patches.h"
#include "cim_nvm_93lc66.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(_WIN32)
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
  #include <shlobj.h>
#endif

namespace gunk_vtis {

namespace {

inline uint16_t rdBe16(const uint8_t *p) {
  return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8U) | p[1]);
}

inline uint32_t rdBe32(const uint8_t *p) {
  return (static_cast<uint32_t>(p[0]) << 24U) |
         (static_cast<uint32_t>(p[1]) << 16U) |
         (static_cast<uint32_t>(p[2]) << 8U)  |
         static_cast<uint32_t>(p[3]);
}

inline void wrBe16(uint8_t *p, uint16_t v) {
  p[0] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
  p[1] = static_cast<uint8_t>(v & 0xFFU);
}

inline void wrBe32(uint8_t *p, uint32_t v) {
  p[0] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
  p[1] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
  p[2] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
  p[3] = static_cast<uint8_t>(v & 0xFFU);
}

inline uint32_t rdLe32(const uint8_t *p) {
  return static_cast<uint32_t>(p[0]) |
         (static_cast<uint32_t>(p[1]) << 8U) |
         (static_cast<uint32_t>(p[2]) << 16U) |
         (static_cast<uint32_t>(p[3]) << 24U);
}

inline void wrLe16(uint8_t *p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFFU);
  p[1] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
}

inline void wrLe32(uint8_t *p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFFU);
  p[1] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
  p[2] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
  p[3] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
}

FILE *openFileUtf8(const char *pathUtf8, const char *mode) {
  if (!pathUtf8 || !pathUtf8[0] || !mode) return nullptr;
#if defined(_WIN32)
  const std::wstring wp = utf8ToWideStr(pathUtf8);
  const std::wstring wm = utf8ToWideStr(mode);
  return _wfopen(wp.c_str(), wm.c_str());
#else
  return std::fopen(pathUtf8, mode);
#endif
}

bool readEntireFileUtf8(const char *pathUtf8, std::vector<uint8_t> &outBytes, size_t maxBytes = 16UL * 1024UL * 1024UL) {
  outBytes.clear();
  FILE *fp = openFileUtf8(pathUtf8, "rb");
  if (!fp) return false;
  if (std::fseek(fp, 0, SEEK_END) != 0) {
    std::fclose(fp);
    return false;
  }
  const long sz = std::ftell(fp);
  if (sz <= 0 || static_cast<size_t>(sz) > maxBytes || std::fseek(fp, 0, SEEK_SET) != 0) {
    std::fclose(fp);
    return false;
  }
  outBytes.resize(static_cast<size_t>(sz));
  const size_t got = std::fread(outBytes.data(), 1U, outBytes.size(), fp);
  std::fclose(fp);
  if (got != outBytes.size()) {
    outBytes.clear();
    return false;
  }
  return true;
}

bool isValidVin17Chars(const char *v) {
  if (!v) return false;
  for (int i = 0; i < 17; ++i) {
    const uint8_t c = static_cast<uint8_t>(v[i]);
    if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))) {
      return false;
    }
  }
  return true;
}

uint16_t decodeSaabVinModelYear(const char *vin17) {
  if (!isValidVin17Chars(vin17)) return 0U;
  char c = vin17[9];
  if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
  if (c >= '1' && c <= '9') return static_cast<uint16_t>(2000U + static_cast<uint16_t>(c - '0'));
  if (c == 'W') return 1998U;
  if (c == 'X') return 1999U;
  if (c == 'Y') return 2000U;
  if (c >= 'A' && c <= 'H') return static_cast<uint16_t>(2010U + static_cast<uint16_t>(c - 'A'));
  if (c >= 'J' && c <= 'N') return static_cast<uint16_t>(2018U + static_cast<uint16_t>(c - 'J'));
  return 0U;
}

bool isValidTisSerial10(const uint8_t s10[10]) {
  if (!s10 || s10[0] != 'S') return false;
  bool nonZero = false;
  for (int i = 1; i < 10; ++i) {
    if (s10[i] < '0' || s10[i] > '9') return false;
    if (s10[i] != '0') nonZero = true;
  }
  return nonZero;
}

bool isValidSeedTuple8(const uint8_t slot[8]) {
  if (!slot) return false;
  const uint32_t algo32 = rdBe32(slot);
  if (algo32 == 0xFFFFFFFFUL || algo32 == 0x00000000UL) return false;
  if ((algo32 >> 16U) == 0xFFFFU) return false;
  return true;
}

uint32_t parseDidPnPayload(const uint8_t *pay, size_t payLen) {
  if (!pay || payLen < 4U) return 0UL;
  bool printable = (payLen >= 6U);
  if (printable) {
    for (size_t i = 0; i < payLen; ++i) {
      if (pay[i] != 0x00U && (pay[i] < 0x20U || pay[i] > 0x7EU)) {
        printable = false;
        break;
      }
    }
  }
  if (printable) {
    for (size_t i = 0; i < payLen; ++i) {
      if (pay[i] >= '0' && pay[i] <= '9') {
        uint64_t v = 0ULL;
        uint8_t digits = 0U;
        while (i < payLen && pay[i] >= '0' && pay[i] <= '9') {
          v = v * 10ULL + static_cast<uint64_t>(pay[i] - '0');
          if (v > 0xFFFFFFFFULL) { digits = 0U; break; }
          ++digits;
          ++i;
        }
        if (digits >= 6U) return static_cast<uint32_t>(v);
      }
    }
  }
  const uint32_t be = rdBe32(pay);
  if (be >= 1000000UL && be <= 99999999UL) {
    return be;
  }
  return 0UL;
}

// Minimal GDJ2 script builder (portable, zero Arduino dependency)
class PortableGdj2Builder {
public:
  void begin(uint8_t bus, uint16_t txId, uint16_t rxId, uint16_t funcId,
             uint16_t tpMs, uint16_t abortSettleMs, uint8_t hdrFlags,
             uint16_t minVbatMv, uint8_t padByte = 0x00U) {
    m_hdr = {};
    m_hdr.magic           = GD_BLKX_JOB_MAGIC_V2;
    m_hdr.bus             = bus;
    m_hdr.flags           = hdrFlags;
    m_hdr.tx_id           = txId;
    m_hdr.rx_id           = rxId;
    m_hdr.func_id         = funcId;
    m_hdr.tp_interval_ms  = tpMs;
    m_hdr.abort_settle_ms = abortSettleMs;
    m_hdr.min_vbat_mv     = minVbatMv;
    m_hdr.pad_byte        = padByte;
    m_script.clear();
    m_blobs.clear();
  }

  uint32_t addBlob(const uint8_t *data, uint32_t len) {
    const uint32_t off = static_cast<uint32_t>(m_blobs.size());
    if (data && len > 0U) {
      m_blobs.insert(m_blobs.end(), data, data + len);
    }
    return off;
  }

  void opFuncSf(const uint8_t *data, uint8_t len) {
    appendOp(GDJ_OP_FUNC_SF, data, len);
  }

  void opDrain(uint16_t ms) {
    uint8_t a[2];
    wrLe16(a, ms);
    appendOp(GDJ_OP_DRAIN, a, 2U);
  }

  void opTp(bool on) {
    const uint8_t a[1] = { static_cast<uint8_t>(on ? 1U : 0U) };
    appendOp(GDJ_OP_TP, a, 1U);
  }

  void opSec27(uint8_t level, uint16_t algo, uint8_t sfFlags, uint16_t altAlgo = 0U) {
    if (altAlgo != 0U && altAlgo != algo) {
      uint8_t a[6];
      a[0] = level;
      wrLe16(&a[1], algo);
      a[3] = sfFlags;
      wrLe16(&a[4], altAlgo);
      appendOp(GDJ_OP_SEC27, a, 6U);
    } else {
      uint8_t a[4];
      a[0] = level;
      wrLe16(&a[1], algo);
      a[3] = sfFlags;
      appendOp(GDJ_OP_SEC27, a, 4U);
    }
  }

  void opHvwu(uint16_t pulseMs, uint16_t settleMs) {
    uint8_t a[4];
    wrLe16(&a[0], pulseMs);
    wrLe16(&a[2], settleMs);
    appendOp(GDJ_OP_HVWU, a, 4U);
  }

  void opA5Prog(uint16_t settleMs) {
    uint8_t a[2];
    wrLe16(a, settleMs);
    appendOp(GDJ_OP_A5_PROG, a, 2U);
  }

  void opIsotp(uint8_t ifFlags, uint8_t expectSid, uint16_t p2Ms, uint32_t p2StarMs,
               const uint8_t *pdu, uint16_t pduLen) {
    std::vector<uint8_t> a(8U + pduLen);
    a[0] = ifFlags;
    a[1] = expectSid;
    wrLe16(&a[2], p2Ms);
    wrLe32(&a[4], p2StarMs);
    if (pdu && pduLen > 0U) std::memcpy(&a[8], pdu, pduLen);
    appendOp(GDJ_OP_ISOTP, a.data(), static_cast<uint16_t>(a.size()));
  }

  void opUpload32(uint8_t sub, uint16_t chunk, uint32_t addr, uint32_t blobOff, uint32_t len,
                  uint8_t expectSid, uint16_t p2Ms, uint32_t p2StarMs) {
    uint8_t a[22];
    a[0] = sub;
    wrLe16(&a[1], chunk);
    wrLe32(&a[3], addr);
    wrLe32(&a[7], blobOff);
    wrLe32(&a[11], len);
    a[15] = expectSid;
    wrLe16(&a[16], p2Ms);
    wrLe32(&a[18], p2StarMs);
    appendOp(GDJ_OP_UPLOAD32, a, sizeof(a));
  }

  void opUpload32GbfStream(uint8_t subEvery, uint16_t chunk, uint32_t startWireOff,
                           uint32_t blobOff, uint32_t len,
                           uint8_t expectSid, uint16_t p2Ms, uint32_t p2StarMs) {
    uint8_t a[22];
    a[0] = subEvery;
    wrLe16(&a[1], chunk);
    wrLe32(&a[3], startWireOff);
    wrLe32(&a[7], blobOff);
    wrLe32(&a[11], len);
    a[15] = expectSid;
    wrLe16(&a[16], p2Ms);
    wrLe32(&a[18], p2StarMs);
    appendOp(GDJ_OP_UPLOAD32_GBF_STREAM, a, sizeof(a));
  }

  void opCommitPoint() {
    appendOp(GDJ_OP_COMMIT_POINT, nullptr, 0U);
  }

  void opVerifyA2(uint16_t p2Ms, uint32_t p2StarMs) {
    uint8_t a[6];
    wrLe16(&a[0], p2Ms);
    wrLe32(&a[2], p2StarMs);
    appendOp(GDJ_OP_VERIFY_A2, a, sizeof(a));
  }

  void opRestore(uint16_t settleMs) {
    uint8_t a[2];
    wrLe16(a, settleMs);
    appendOp(GDJ_OP_RESTORE, a, sizeof(a));
  }

  void finish(std::vector<uint8_t> &outImg) {
    appendOp(GDJ_OP_END, nullptr, 0U);
    m_hdr.script_len = static_cast<uint32_t>(m_script.size());
    m_hdr.blob_len   = static_cast<uint32_t>(m_blobs.size());
    outImg.resize(sizeof(GdBlkxJobImgHdrV2) + m_script.size() + m_blobs.size());
    std::memcpy(outImg.data(), &m_hdr, sizeof(GdBlkxJobImgHdrV2));
    if (!m_script.empty()) {
      std::memcpy(outImg.data() + sizeof(GdBlkxJobImgHdrV2), m_script.data(), m_script.size());
    }
    if (!m_blobs.empty()) {
      std::memcpy(outImg.data() + sizeof(GdBlkxJobImgHdrV2) + m_script.size(), m_blobs.data(), m_blobs.size());
    }
  }

private:
  void appendOp(uint8_t op, const uint8_t *args, uint16_t len) {
    const size_t pos = m_script.size();
    m_script.resize(pos + 3U + len);
    m_script[pos] = op;
    wrLe16(&m_script[pos + 1U], len);
    if (args && len > 0U) std::memcpy(&m_script[pos + 3U], args, len);
  }

  GdBlkxJobImgHdrV2    m_hdr{};
  std::vector<uint8_t> m_script;
  std::vector<uint8_t> m_blobs;
};

} // namespace

// ============================================================================
// Portable Cryptographic / Checksum Primitives
// ============================================================================
uint32_t crc32Ieee(const uint8_t *data, size_t len, uint32_t seed) {
  uint32_t crc = ~seed;
  if (data) {
    for (size_t i = 0; i < len; ++i) {
      crc ^= data[i];
      for (int b = 0; b < 8; ++b) {
        crc = (crc >> 1U) ^ (0xEDB88320UL & (0UL - (crc & 1UL)));
      }
    }
  }
  return ~crc;
}

uint16_t crc16CcittFalse(const uint8_t *data, size_t len) {
  uint16_t crc = 0xFFFFU;
  if (data) {
    for (size_t i = 0; i < len; ++i) {
      crc ^= static_cast<uint16_t>(static_cast<uint16_t>(data[i]) << 8U);
      for (int b = 0; b < 8; ++b) {
        crc = (crc & 0x8000U) ? static_cast<uint16_t>((crc << 1U) ^ 0x1021U)
                              : static_cast<uint16_t>(crc << 1U);
      }
    }
  }
  return crc;
}

uint16_t crc16Mcrf4xx(const uint8_t *data, size_t len, uint16_t init) {
  uint16_t crc = init;
  if (data) {
    for (size_t i = 0; i < len; ++i) {
      crc ^= data[i];
      for (int b = 0; b < 8; ++b) {
        crc = (crc & 1U) ? static_cast<uint16_t>((crc >> 1U) ^ 0x8408U)
                         : static_cast<uint16_t>(crc >> 1U);
      }
    }
  }
  return crc;
}

void sha256Compute(const uint8_t *data, size_t len, uint8_t out32[32]) {
  static constexpr uint32_t kK[64] = {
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

  auto compressBlock = [&](const uint8_t blk[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) w[i] = rdBe32(&blk[i * 4]);
    for (int i = 16; i < 64; ++i) {
      const uint32_t s0 = rotr(w[i - 15], 7U) ^ rotr(w[i - 15], 18U) ^ (w[i - 15] >> 3U);
      const uint32_t s1 = rotr(w[i - 2], 17U) ^ rotr(w[i - 2], 19U) ^ (w[i - 2] >> 10U);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
    uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; ++i) {
      const uint32_t S1  = rotr(e, 6U) ^ rotr(e, 11U) ^ rotr(e, 25U);
      const uint32_t ch  = (e & f) ^ ((~e) & g);
      const uint32_t t1  = hh + S1 + ch + kK[i] + w[i];
      const uint32_t S0  = rotr(a, 2U) ^ rotr(a, 13U) ^ rotr(a, 22U);
      const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
      const uint32_t t2  = S0 + maj;
      hh = g; g = f; f = e; e = d + t1;
      d = c;  c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
  };

  size_t off = 0U;
  while (off + 64U <= len) {
    compressBlock(data + off);
    off += 64U;
  }
  uint8_t tail[128]{};
  const size_t rem = len - off;
  if (rem > 0U && data) std::memcpy(tail, data + off, rem);
  tail[rem] = 0x80U;
  const size_t totalTail = (rem < 56U) ? 64U : 128U;
  const uint64_t bitLen = static_cast<uint64_t>(len) * 8ULL;
  for (int i = 0; i < 8; ++i) {
    tail[totalTail - 1U - i] = static_cast<uint8_t>((bitLen >> (i * 8)) & 0xFFULL);
  }
  compressBlock(tail);
  if (totalTail == 128U) compressBlock(tail + 64U);
  for (int i = 0; i < 8; ++i) wrBe32(&out32[i * 4], h[i]);
}

void sha256Hex(const uint8_t *data, size_t len, char outHex65[65]) {
  uint8_t dig[32]{};
  sha256Compute(data, len, dig);
  for (int i = 0; i < 32; ++i) std::snprintf(&outHex65[i * 2], 3U, "%02x", dig[i]);
  outHex65[64] = '\0';
}

bool verifyCim12842079ThreeBankCrc(const uint8_t *app179712, size_t len) {
  if (!app179712 || len != CIM_APP_FLASH_SIZE_BYTES) return false;
  uint16_t stored[3]{}, calc[3]{};
  return ::cim_fw_verify_3bank_crc(app179712, len, stored, calc);
}

void updateCim12842079ThreeBankCrc(uint8_t *app179712, size_t len) {
  if (!app179712 || len != CIM_APP_FLASH_SIZE_BYTES) return;
  uint16_t crcsBe[3]{};
  (void)::cim_fw_update_3bank_crc(app179712, len, crcsBe);
}

// ============================================================================
// 1. Non-Destructive 32 MB tech2.bin Working Clone & Copy-on-Write (.cow) Card
// ============================================================================
Tech2CardValidation validateTech2CardBuffer(const uint8_t *head64,
                                            const uint8_t *ssa714OrNull,
                                            uint64_t totalBytes,
                                            bool requireExact32Mb) {
  Tech2CardValidation v{};
  v.file_size  = totalBytes;
  v.exact_32mb = (totalBytes == kTech2CardExactBytes);
  if (requireExact32Mb && !v.exact_32mb) {
    v.reason = "Expected exact 32 MB (33,554,432 B) PCMCIA linear flash image.";
    return v;
  }
  if (!requireExact32Mb && (totalBytes < kTech2CardMinBytes || totalBytes > kTech2CardExactBytes)) {
    v.reason = "Expected PCMCIA linear flash image between 8 MB and 32 MB.";
    return v;
  }
  if (!head64) {
    v.reason = "Missing PCMCIA card header bytes.";
    return v;
  }

  bool allZero = true;
  bool allFf   = true;
  for (size_t i = 0; i < 64U; ++i) {
    if (head64[i] != 0x00U) allZero = false;
    if (head64[i] != 0xFFU) allFf   = false;
  }
  if (allZero || allFf) {
    v.reason = "PCMCIA card header is blank (all 0x00 or all 0xFF).";
    return v;
  }
  v.has_valid_header = true;

  if (ssa714OrNull) {
    const SasGrantSummary s = inspectSsaRecord714(ssa714OrNull);
    v.has_post_auth    = s.granted;
    v.ssa_seeds_total  = s.seeds_total;
    v.ssa_seeds_solved = s.seeds_solved;
    std::memcpy(v.card_vin, s.vin, sizeof(v.card_vin));
  }

  v.valid  = true;
  v.reason = "Valid 32 MB 68EC020 PCMCIA image.";
  return v;
}

Tech2CardValidation validateTech2CardFile(const char *srcPathUtf8, bool requireExact32Mb) {
  Tech2CardValidation v{};
  FILE *fp = openFileUtf8(srcPathUtf8, "rb");
  if (!fp) {
    v.reason = "Could not open source tech2.bin for read-only inspection.";
    return v;
  }
#if defined(_WIN32)
  if (_fseeki64(fp, 0, SEEK_END) != 0) { std::fclose(fp); v.reason = "Seek failed."; return v; }
  const int64_t sz = _ftelli64(fp);
  _fseeki64(fp, 0, SEEK_SET);
#else
  if (std::fseek(fp, 0, SEEK_END) != 0) { std::fclose(fp); v.reason = "Seek failed."; return v; }
  const long sz = std::ftell(fp);
  std::fseek(fp, 0, SEEK_SET);
#endif
  if (sz <= 0) {
    std::fclose(fp);
    v.reason = "Source tech2.bin is empty.";
    return v;
  }
  uint8_t head64[64]{};
  if (std::fread(head64, 1U, sizeof(head64), fp) != sizeof(head64)) {
    std::fclose(fp);
    v.reason = "Failed reading first 64 bytes of source tech2.bin.";
    return v;
  }
  uint8_t ssa714[kTech2SsaRecordBytes]{};
  bool gotSsa = false;
  if (static_cast<uint64_t>(sz) >= static_cast<uint64_t>(kTech2SsaOffset + kTech2SsaRecordBytes)) {
    if (std::fseek(fp, static_cast<long>(kTech2SsaOffset), SEEK_SET) == 0 &&
        std::fread(ssa714, 1U, sizeof(ssa714), fp) == sizeof(ssa714)) {
      gotSsa = true;
    }
  }
  std::fclose(fp);
  return validateTech2CardBuffer(head64, gotSsa ? ssa714 : nullptr, static_cast<uint64_t>(sz), requireExact32Mb);
}

bool ensureWorkingTech2CloneFile(const char *srcPathUtf8,
                                 const char *dstWorkPathUtf8,
                                 const char *dstCowPathUtf8,
                                 bool forceRecopyBase,
                                 std::string *outErr) {
  if (!srcPathUtf8 || !dstWorkPathUtf8 || std::strcmp(srcPathUtf8, dstWorkPathUtf8) == 0) {
    if (outErr) *outErr = "Working tech2.bin path must be distinct from master source tech2.bin.";
    return false;
  }
  const Tech2CardValidation val = validateTech2CardFile(srcPathUtf8, false);
  if (!val.valid) {
    if (outErr) *outErr = val.reason;
    return false;
  }

  bool needCopy = forceRecopyBase;
  if (!needCopy) {
    const Tech2CardValidation existing = validateTech2CardFile(dstWorkPathUtf8, false);
    if (!existing.valid || existing.file_size != val.file_size) {
      needCopy = true;
    }
  }

  if (needCopy) {
    FILE *src = openFileUtf8(srcPathUtf8, "rb"); // STRICT READ-ONLY ON MASTER SOURCE!
    if (!src) {
      if (outErr) *outErr = "Failed opening source tech2.bin read-only.";
      return false;
    }
    FILE *dst = openFileUtf8(dstWorkPathUtf8, "wb");
    if (!dst) {
      std::fclose(src);
      if (outErr) *outErr = "Failed creating working clone gunk_tech2_work.bin.";
      return false;
    }
    std::vector<uint8_t> chunk(65536U);
    uint64_t copied = 0ULL;
    bool copyOk = true;
    while (copied < val.file_size) {
      const size_t want = static_cast<size_t>(std::min<uint64_t>(chunk.size(), val.file_size - copied));
      if (std::fread(chunk.data(), 1U, want, src) != want ||
          std::fwrite(chunk.data(), 1U, want, dst) != want) {
        copyOk = false;
        break;
      }
      copied += want;
    }
    std::fflush(dst);
    std::fclose(dst);
    std::fclose(src);
    if (!copyOk) {
      if (outErr) *outErr = "I/O error while streaming working clone gunk_tech2_work.bin.";
      return false;
    }
  }

  if (dstCowPathUtf8 && dstCowPathUtf8[0]) {
    bool initCow = forceRecopyBase;
    if (!initCow) {
      FILE *cf = openFileUtf8(dstCowPathUtf8, "rb");
      if (!cf) initCow = true;
      else std::fclose(cf);
    }
    if (initCow) {
      GunkTech2CowCard tmp;
      if (tmp.openWorkingFile(dstWorkPathUtf8, dstCowPathUtf8, outErr)) {
        (void)tmp.resetCowOverlay(outErr);
      }
    }
  }
  return true;
}

GunkTech2CowCard::~GunkTech2CowCard() {
  close();
}

void GunkTech2CowCard::close() {
  if (m_workFp) {
    std::fclose(static_cast<FILE *>(m_workFp));
    m_workFp = nullptr;
  }
  m_roMem      = nullptr;
  m_baseReader = nullptr;
  m_cowPages.clear();
  m_workPath.clear();
  m_cowPath.clear();
  m_sizeBytes  = 0U;
  m_open       = false;
}

bool GunkTech2CowCard::openMemoryReadOnly(const uint8_t *roBase, uint32_t sizeBytes, const char *optCowPathUtf8) {
  close();
  if (!roBase || sizeBytes < kCowPageBytes) return false;
  m_roMem     = roBase;
  m_sizeBytes = sizeBytes;
  m_open      = true;
  if (optCowPathUtf8 && optCowPathUtf8[0]) {
    m_cowPath = optCowPathUtf8;
    (void)loadCowOverlay(nullptr);
  }
  return true;
}

bool GunkTech2CowCard::openWorkingFile(const char *workBinPathUtf8, const char *cowPathUtf8, std::string *outErr) {
  close();
  FILE *fp = openFileUtf8(workBinPathUtf8, "rb");
  if (!fp) {
    if (outErr) *outErr = "Could not open working gunk_tech2_work.bin.";
    return false;
  }
  if (std::fseek(fp, 0, SEEK_END) != 0) {
    std::fclose(fp);
    return false;
  }
  const long sz = std::ftell(fp);
  std::fseek(fp, 0, SEEK_SET);
  if (sz < static_cast<long>(kTech2CardMinBytes)) {
    std::fclose(fp);
    if (outErr) *outErr = "Working tech2.bin is smaller than 8 MB.";
    return false;
  }
  m_workFp    = fp;
  m_sizeBytes = static_cast<uint32_t>(sz);
  m_workPath  = workBinPathUtf8;
  m_open      = true;
  if (cowPathUtf8 && cowPathUtf8[0]) {
    m_cowPath = cowPathUtf8;
    (void)loadCowOverlay(nullptr);
  }
  return true;
}

bool GunkTech2CowCard::openCustomReader(uint32_t sizeBytes, BaseReadFn reader, const char *cowPathUtf8) {
  close();
  if (!reader || sizeBytes < kCowPageBytes) return false;
  m_sizeBytes  = sizeBytes;
  m_baseReader = std::move(reader);
  m_open       = true;
  if (cowPathUtf8 && cowPathUtf8[0]) {
    m_cowPath = cowPathUtf8;
    (void)loadCowOverlay(nullptr);
  }
  return true;
}

bool GunkTech2CowCard::readBasePage(uint32_t pageIdx, uint8_t outPage[kCowPageBytes]) const {
  std::memset(outPage, 0xFF, kCowPageBytes);
  if (!m_open) return false;
  const uint32_t byteOff = pageIdx * kCowPageBytes;
  if (byteOff >= m_sizeBytes) return false;
  const size_t avail = std::min<size_t>(kCowPageBytes, m_sizeBytes - byteOff);
  if (m_roMem) {
    std::memcpy(outPage, m_roMem + byteOff, avail);
    return true;
  }
  if (m_workFp) {
    FILE *fp = static_cast<FILE *>(m_workFp);
    if (std::fseek(fp, static_cast<long>(byteOff), SEEK_SET) != 0) return false;
    return std::fread(outPage, 1U, avail, fp) == avail;
  }
  if (m_baseReader) {
    return m_baseReader(byteOff, outPage, avail);
  }
  return false;
}

bool GunkTech2CowCard::readBytes(uint32_t offset, uint8_t *dst, size_t len) const {
  if (!dst || len == 0U) return len == 0U;
  if (!m_open || offset >= m_sizeBytes) {
    std::memset(dst, 0xFF, len);
    return false;
  }
  size_t done = 0U;
  while (done < len) {
    const uint32_t curOff = offset + static_cast<uint32_t>(done);
    if (curOff >= m_sizeBytes) {
      std::memset(dst + done, 0xFF, len - done);
      break;
    }
    const uint32_t pageIdx = curOff / kCowPageBytes;
    const uint32_t inPage  = curOff % kCowPageBytes;
    const size_t   step    = std::min<size_t>({len - done, kCowPageBytes - inPage, m_sizeBytes - curOff});

    auto it = m_cowPages.find(pageIdx);
    if (it != m_cowPages.end()) {
      std::memcpy(dst + done, it->second.data() + inPage, step);
    } else if (m_roMem) {
      std::memcpy(dst + done, m_roMem + curOff, step);
    } else if (m_workFp) {
      FILE *fp = static_cast<FILE *>(m_workFp);
      if (std::fseek(fp, static_cast<long>(curOff), SEEK_SET) != 0 ||
          std::fread(dst + done, 1U, step, fp) != step) {
        std::memset(dst + done, 0xFF, step);
      }
    } else if (m_baseReader) {
      if (!m_baseReader(curOff, dst + done, step)) {
        std::memset(dst + done, 0xFF, step);
      }
    }
    done += step;
  }
  return true;
}

uint8_t GunkTech2CowCard::read8(uint32_t offset) const {
  uint8_t b = 0xFFU;
  (void)readBytes(offset, &b, 1U);
  return b;
}

uint16_t GunkTech2CowCard::readBe16(uint32_t offset) const {
  uint8_t b[2]{0xFFU, 0xFFU};
  (void)readBytes(offset, b, 2U);
  return rdBe16(b);
}

uint32_t GunkTech2CowCard::readBe32(uint32_t offset) const {
  uint8_t b[4]{0xFFU, 0xFFU, 0xFFU, 0xFFU};
  (void)readBytes(offset, b, 4U);
  return rdBe32(b);
}

bool GunkTech2CowCard::writeBytes(uint32_t offset, const uint8_t *src, size_t len) {
  if (!m_open || !src || offset >= m_sizeBytes) return false;
  if (len == 0U) return true;
  const size_t clampedLen = std::min<size_t>(len, m_sizeBytes - offset);
  size_t done = 0U;
  while (done < clampedLen) {
    const uint32_t curOff  = offset + static_cast<uint32_t>(done);
    const uint32_t pageIdx = curOff / kCowPageBytes;
    const uint32_t inPage  = curOff % kCowPageBytes;
    const size_t   step    = std::min<size_t>(clampedLen - done, kCowPageBytes - inPage);

    auto it = m_cowPages.find(pageIdx);
    if (it == m_cowPages.end()) {
      std::array<uint8_t, 4096> basePage{};
      (void)readBasePage(pageIdx, basePage.data());
      it = m_cowPages.emplace(pageIdx, basePage).first;
    }
    std::memcpy(it->second.data() + inPage, src + done, step);
    done += step;
  }
  return true;
}

uint8_t GunkTech2CowCard::readPcmciaWindowByte(uint32_t cardOffset) const {
  if (cardOffset >= 0x00F00000UL && cardOffset < 0x01000000UL) {
    if (m_cfiStatusMode) return m_cfiStatusReg;
    if (m_cfiIdMode) {
      static constexpr uint8_t kIntelSharpId[4] = { 0x00U, 0x89U, 0x66U, 0xA0U };
      return kIntelSharpId[cardOffset & 3U];
    }
  }
  return read8(cardOffset);
}

void GunkTech2CowCard::writeCfiFlashWord(uint32_t off, uint16_t wordBe) {
  if (m_cfiProgArmed) {
    m_cfiProgArmed = false;
    if (m_cfiProgOff != off || off >= m_sizeBytes - 1U) {
      m_cfiStatusReg  = 0x90U;
      m_cfiStatusMode = true;
      return;
    }
    const uint8_t curHi = read8(off);
    const uint8_t curLo = read8(off + 1U);
    const uint8_t hi    = static_cast<uint8_t>((wordBe >> 8U) & 0xFFU);
    const uint8_t lo    = static_cast<uint8_t>(wordBe & 0xFFU);
    const uint8_t newBytes[2] = { static_cast<uint8_t>(curHi & hi), static_cast<uint8_t>(curLo & lo) };
    (void)writeBytes(off, newBytes, 2U);
    m_cfiStatusReg  = 0x80U;
    m_cfiStatusMode = true;
    m_cfiIdMode     = false;
    return;
  }

  if (wordBe == 0x2020U || wordBe == 0x0020U) {
    m_cfiEraseArmed = true;
    m_cfiIdMode     = false;
  } else if ((wordBe == 0xD0D0U || wordBe == 0x00D0U) && m_cfiEraseArmed) {
    m_cfiEraseArmed = false;
    m_cfiIdMode     = false;
    const uint32_t sectorBase = off & ~0xFFFFUL;
    if (sectorBase + kTech2SsaSectorBytes <= m_sizeBytes) {
      std::vector<uint8_t> ff(kTech2SsaSectorBytes, 0xFFU);
      (void)writeBytes(sectorBase, ff.data(), ff.size());
    }
    m_cfiStatusReg  = 0x80U;
    m_cfiStatusMode = true;
  } else if (wordBe == 0x4040U || wordBe == 0x1010U || wordBe == 0x0040U || wordBe == 0x0010U) {
    m_cfiProgArmed = true;
    m_cfiProgOff   = off;
    m_cfiIdMode    = false;
  } else if (wordBe == 0x5050U || wordBe == 0x0050U) {
    m_cfiStatusReg  = 0x80U;
    m_cfiStatusMode = true;
    m_cfiIdMode     = false;
  } else if (wordBe == 0x7070U || wordBe == 0x0070U) {
    m_cfiStatusMode = true;
    m_cfiIdMode     = false;
  } else if (wordBe == 0x9090U || wordBe == 0x9898U || wordBe == 0x0090U || wordBe == 0x0098U) {
    m_cfiEraseArmed = false;
    m_cfiStatusMode = false;
    m_cfiIdMode     = true;
  } else if (wordBe == 0xFFFFU || wordBe == 0x00FFU) {
    m_cfiEraseArmed = false;
    m_cfiStatusMode = false;
    m_cfiIdMode     = false;
  }
}

void GunkTech2CowCard::writeCfiFlashByte(uint32_t off, uint8_t val) {
  if (m_cfiHasPendingByte) {
    m_cfiHasPendingByte = false;
    if ((m_cfiPendByteOff & 1U) == 0U && off == (m_cfiPendByteOff + 1U)) {
      writeCfiFlashWord(m_cfiPendByteOff, static_cast<uint16_t>((static_cast<uint16_t>(m_cfiPendHi) << 8U) | val));
      return;
    }
    m_cfiProgArmed = false;
    m_cfiEraseArmed = false;
  }
  if (!m_cfiProgArmed && (val == 0xFFU || val == 0x70U || val == 0x50U)) {
    writeCfiFlashWord(off & ~1UL, val);
    return;
  }
  if ((off & 1U) == 0U) {
    m_cfiHasPendingByte = true;
    m_cfiPendByteOff    = off;
    m_cfiPendHi         = val;
  }
}

#pragma pack(push, 1)
struct CowDiskHeader {
  uint32_t magic;       // kCowFileMagic ("GCOW")
  uint16_t version;     // kCowFileVersion
  uint16_t page_bytes;  // 4096
  uint32_t card_bytes;
  uint32_t page_count;
  uint32_t payload_crc32;
};
#pragma pack(pop)

bool GunkTech2CowCard::resetCowOverlay(std::string *outErr) {
  m_cowPages.clear();
  m_cfiHasPendingByte = false;
  m_cfiProgArmed      = false;
  m_cfiEraseArmed     = false;
  m_cfiStatusMode     = false;
  m_cfiIdMode         = false;
  if (!m_cowPath.empty()) {
    return saveCowOverlay(outErr);
  }
  return true;
}

bool GunkTech2CowCard::saveCowOverlay(std::string *outErr) {
  if (m_cowPath.empty()) return true;
  FILE *fp = openFileUtf8(m_cowPath.c_str(), "wb");
  if (!fp) {
    if (outErr) *outErr = "Could not open .cow overlay file for write.";
    return false;
  }

  uint32_t crc = 0UL;
  for (const auto &kv : m_cowPages) {
    uint8_t idxLe[4];
    wrLe32(idxLe, kv.first);
    crc = crc32Ieee(idxLe, 4U, crc);
    crc = crc32Ieee(kv.second.data(), kCowPageBytes, crc);
  }

  CowDiskHeader hdr{};
  hdr.magic         = kCowFileMagic;
  hdr.version       = kCowFileVersion;
  hdr.page_bytes    = static_cast<uint16_t>(kCowPageBytes);
  hdr.card_bytes    = m_sizeBytes;
  hdr.page_count    = static_cast<uint32_t>(m_cowPages.size());
  hdr.payload_crc32 = crc;

  bool ok = (std::fwrite(&hdr, 1U, sizeof(hdr), fp) == sizeof(hdr));
  for (const auto &kv : m_cowPages) {
    if (!ok) break;
    uint8_t idxLe[4];
    wrLe32(idxLe, kv.first);
    ok = (std::fwrite(idxLe, 1U, 4U, fp) == 4U) &&
         (std::fwrite(kv.second.data(), 1U, kCowPageBytes, fp) == kCowPageBytes);
  }
  std::fflush(fp);
  std::fclose(fp);
  if (!ok && outErr) *outErr = "Failed writing .cow overlay entries.";
  return ok;
}

bool GunkTech2CowCard::loadCowOverlay(std::string *outErr) {
  if (m_cowPath.empty()) return false;
  FILE *fp = openFileUtf8(m_cowPath.c_str(), "rb");
  if (!fp) return false;
  CowDiskHeader hdr{};
  if (std::fread(&hdr, 1U, sizeof(hdr), fp) != sizeof(hdr) ||
      hdr.magic != kCowFileMagic ||
      hdr.version != kCowFileVersion ||
      hdr.page_bytes != kCowPageBytes ||
      hdr.page_count > 8192UL) {
    std::fclose(fp);
    if (outErr) *outErr = "Invalid or incompatible .cow overlay header.";
    return false;
  }

  std::map<uint32_t, std::array<uint8_t, 4096>> loaded;
  uint32_t crc = 0UL;
  bool ok = true;
  for (uint32_t i = 0U; i < hdr.page_count; ++i) {
    uint8_t idxLe[4]{};
    std::array<uint8_t, 4096> pg{};
    if (std::fread(idxLe, 1U, 4U, fp) != 4U ||
        std::fread(pg.data(), 1U, kCowPageBytes, fp) != kCowPageBytes) {
      ok = false;
      break;
    }
    crc = crc32Ieee(idxLe, 4U, crc);
    crc = crc32Ieee(pg.data(), kCowPageBytes, crc);
    loaded[rdLe32(idxLe)] = pg;
  }
  std::fclose(fp);
  if (!ok || crc != hdr.payload_crc32) {
    if (outErr) *outErr = "Corrupt .cow overlay CRC-32; keeping clean base working copy.";
    return false;
  }
  m_cowPages = std::move(loaded);
  return true;
}

// ============================================================================
// 2. Zero-Click Automatic Offline Security Access (SAS)
// ============================================================================
SasGrantSummary inspectSsaRecord714(const uint8_t ssa714[kTech2SsaRecordBytes]) {
  SasGrantSummary s{};
  if (!ssa714) return s;

  if (isValidTisSerial10(ssa714 + 2U)) {
    std::memcpy(s.tis_serial, ssa714 + 2U, 10U);
    s.tis_serial[10] = '\0';
  } else {
    std::strcpy(s.tis_serial, "----------");
  }

  const uint32_t freeMask = rdBe32(ssa714 + 0x0EU);
  uint8_t shots = 0U;
  for (int b = 0; b < 16; ++b) {
    if ((freeMask & (1UL << b)) != 0UL) ++shots;
  }
  s.free_shots_left = shots;

  for (uint8_t i = 0U; i < 11U; ++i) {
    const uint8_t *vslot = ssa714 + 0x14U + i * 26U;
    if (isValidVin17Chars(reinterpret_cast<const char *>(vslot))) {
      std::memcpy(s.vin, vslot, 17U);
      s.vin[17] = '\0';
      break;
    }
  }

  for (uint8_t i = 0U; i < 51U; ++i) {
    const uint8_t *slot = ssa714 + 0x132U + i * 8U;
    if (!isValidSeedTuple8(slot)) continue;
    ++s.seeds_total;
    const uint16_t key = rdBe16(slot + 6U);
    if (key != 0xFFFFU && key != 0x0000U) {
      ++s.seeds_solved;
    }
  }

  s.granted = (ssa714[0] == 0xB1U && ssa714[1] == 0x00U &&
               s.seeds_total > 0U && s.seeds_solved == s.seeds_total);
  s.detail = s.granted ? "POST_AUTH ACTIVE" : ((s.seeds_total > 0U) ? "PRE_AUTH PENDING" : "INIT_AUTH (0xFF)");
  return s;
}

bool authorizeOfflineSsa714(uint8_t ssa714[kTech2SsaRecordBytes],
                            const char *liveVin17OrNull,
                            const SeedKeySolverFn &keySolver,
                            const VinSecCodesFn &vinCodesOpt,
                            bool populateDefaultSaabSeeds,
                            SasGrantSummary &outSummary) {
  outSummary = {};
  if (!ssa714 || !keySolver) {
    outSummary.detail = "Security key solver unavailable (load local security vault first).";
    return false;
  }

  // Ensure at least 1 VIN tuple is present when liveVin17OrNull is supplied
  bool hasAnyVin = false;
  for (uint8_t i = 0U; i < 11U; ++i) {
    uint8_t *vslot = ssa714 + 0x14U + i * 26U;
    if (isValidVin17Chars(reinterpret_cast<const char *>(vslot))) {
      hasAnyVin = true;
      break;
    }
  }
  if (!hasAnyVin && isValidVin17Chars(liveVin17OrNull)) {
    std::memset(ssa714 + 0x14U, 0xFF, 11U * 26U);
    std::memcpy(ssa714 + 0x14U, liveVin17OrNull, 17U);
    ssa714[0x14U + 17U] = 0x00U;
  } else if (isValidVin17Chars(liveVin17OrNull)) {
    // Also upsert liveVin17 into the first empty VIN slot if not already present
    bool matchedLive = false;
    int firstEmpty = -1;
    for (uint8_t i = 0U; i < 11U; ++i) {
      uint8_t *vslot = ssa714 + 0x14U + i * 26U;
      if (isValidVin17Chars(reinterpret_cast<const char *>(vslot))) {
        if (std::memcmp(vslot, liveVin17OrNull, 17U) == 0) { matchedLive = true; break; }
      } else if (firstEmpty < 0) {
        firstEmpty = static_cast<int>(i);
      }
    }
    if (!matchedLive && firstEmpty >= 0) {
      uint8_t *vslot = ssa714 + 0x14U + static_cast<size_t>(firstEmpty) * 26U;
      std::memcpy(vslot, liveVin17OrNull, 17U);
      vslot[17] = 0x00U;
      std::memset(vslot + 18U, 0xFF, 8U);
    }
  }

  // Count existing module seed tuples @ 0x132..0x2C9
  uint8_t validSeeds = 0U;
  for (uint8_t i = 0U; i < 51U; ++i) {
    if (isValidSeedTuple8(ssa714 + 0x132U + i * 8U)) ++validSeeds;
  }

  // Zero-click Auto-SAS: if card is virgin/INIT_AUTH (0 seeds) and auto-populate is requested,
  // install canonical Saab 9-3 / 9-5 module algorithm tuples so POST_AUTH is non-hollow and active!
  if (validSeeds == 0U && populateDefaultSaabSeeds) {
    std::memset(ssa714 + 0x132U, 0xFF, 51U * 8U);
    struct DefaultAlgoSeed { uint16_t algo; uint16_t seed; };
    static constexpr DefaultAlgoSeed kDefaultSaabTuples[] = {
      { 0x0365U, 0x1234U }, // 03_CIM M16C
      { 0x032FU, 0x2468U }, // 02_TCM AW55-50SN
      { 0x0041U, 0x1357U }, // TWICE / Body
    };
    uint8_t wIdx = 0U;
    for (const auto &ds : kDefaultSaabTuples) {
      uint16_t testKey = 0U;
      if (keySolver(ds.algo, ds.seed, testKey) && testKey != 0U && testKey != 0xFFFFU) {
        uint8_t *slot = ssa714 + 0x132U + wIdx * 8U;
        wrBe32(slot, static_cast<uint32_t>(ds.algo));
        wrBe16(slot + 4U, ds.seed);
        wrBe16(slot + 6U, 0xFFFFU);
        ++wIdx;
      }
    }
    validSeeds = wIdx;
  }

  if (validSeeds == 0U) {
    outSummary.detail = "No PRE_AUTH module seeds present and vault could not solve default Saab tuples.";
    return false;
  }

  // Populate POST_AUTH header (0xB1 0x00 + TIS serial + DB 0x12EF + 16/16 FreeShots 0x0000FFFF)
  ssa714[0x00U] = 0xB1U;
  ssa714[0x01U] = 0x00U;
  if (!isValidTisSerial10(ssa714 + 0x02U)) {
    std::memcpy(ssa714 + 0x02U, "S000310723", 10U);
  }
  wrBe16(ssa714 + 0x0CU, 0x12EFU);
  wrBe32(ssa714 + 0x0EU, 0x0000FFFFUL);
  ssa714[0x12U] = 0xFFU;
  ssa714[0x13U] = 0xFFU;

  // Populate optional VIN security codes across populated VIN tuples
  for (uint8_t i = 0U; i < 11U; ++i) {
    uint8_t *vslot = ssa714 + 0x14U + i * 26U;
    if (!isValidVin17Chars(reinterpret_cast<const char *>(vslot))) continue;
    vslot[17] = 0x00U;
    char immo4[4]{}, info4[4]{};
    if (vinCodesOpt && vinCodesOpt(reinterpret_cast<const char *>(vslot), immo4, info4)) {
      std::memcpy(vslot + 18U, immo4, 4U);
      std::memcpy(vslot + 22U, info4, 4U);
    }
  }

  // Solve every populated SeedTuple @ 0x0132..0x02C9
  uint8_t solved = 0U;
  uint8_t total  = 0U;
  for (uint8_t i = 0U; i < 51U; ++i) {
    uint8_t *slot = ssa714 + 0x132U + i * 8U;
    if (!isValidSeedTuple8(slot)) continue;
    ++total;
    const uint16_t algo = rdBe16(slot + 2U);
    const uint16_t seed = rdBe16(slot + 4U);
    uint16_t key = 0U;
    if (seed == 0x0000U) {
      key = 0x0000U;
      wrBe16(slot + 6U, key);
      ++solved;
    } else if (keySolver(algo, seed, key) && key != 0x0000U && key != 0xFFFFU) {
      wrBe16(slot + 6U, key);
      ++solved;
    }
  }

  outSummary = inspectSsaRecord714(ssa714);
  outSummary.granted = (total > 0U && solved == total);
  if (outSummary.granted) {
    outSummary.detail = "Security Access Granted (Offline Security Engine)";
  }
  return outSummary.granted;
}

bool autoGrantSasOnCowCard(GunkTech2CowCard &cowCard,
                           const char *liveVin17OrNull,
                           const SeedKeySolverFn &keySolver,
                           const VinSecCodesFn &vinCodesOpt,
                           SasGrantSummary &outSummary) {
  outSummary = {};
  if (!cowCard.isOpen() || cowCard.sizeBytes() < (kTech2SsaOffset + kTech2SsaRecordBytes)) {
    outSummary.detail = "Working 68K card overlay is not open or < 16 MB.";
    return false;
  }
  uint8_t ssa714[kTech2SsaRecordBytes]{};
  if (!cowCard.readBytes(kTech2SsaOffset, ssa714, sizeof(ssa714))) {
    outSummary.detail = "Failed reading 0x00FE0000 SSA sector from working card.";
    return false;
  }
  if (!authorizeOfflineSsa714(ssa714, liveVin17OrNull, keySolver, vinCodesOpt, true, outSummary)) {
    return false;
  }
  if (!cowCard.writeBytes(kTech2SsaOffset, ssa714, sizeof(ssa714))) {
    outSummary.granted = false;
    outSummary.detail  = "Failed writing authorized SSA record into .cow overlay.";
    return false;
  }
  (void)cowCard.saveCowOverlay(nullptr);
  return true;
}

// ============================================================================
// 3. Standalone Programmer Catalog, Cross-Flash Shield & Direct BLKX Stage-to-Flash
// ============================================================================
const SpsTargetDef *getSaab93SpsTargets(size_t &outCount) {
  static const SpsTargetDef kTargets[] = {
    // P-Bus (500 kbps)
    { "03_CIM", "Steering Lock & Keys (CIM)",    0U, 0x245U, 0x645U, 0x0365U },
    { "01_ECM", "Engine Computer (ECM)",         0U, 0x7E0U, 0x7E8U, 0xFF11U },
    { "02_TCM", "Transmission (TCM)",            0U, 0x7E1U, 0x7E9U, 0x032FU },
    { "09_ESP", "Traction & Brakes (ESP)",       0U, 0x243U, 0x643U, 0x0365U },
    // I-Bus (33.333 kbps SW-CAN)
    { "04_UEC", "Front Fusebox & Lights (UEC)",  1U, 0x24FU, 0x64FU, 0xFF00U },
    { "05_REC", "Rear Fusebox & Lights (REC)",   1U, 0x249U, 0x649U, 0xFF00U },
    { "06_BCM", "Body & Locks (BCM)",            1U, 0x242U, 0x642U, 0x0342U },
    { "08_MIU", "Gauge Cluster (MIU)",           1U, 0x246U, 0x646U, 0xFF00U },
    { "16_ACC", "Climate & Heated Seats (ACC)",  1U, 0x245U, 0x645U, 0xFF00U },
    { "17_DDM", "Driver Door Control (DDM)",     1U, 0x243U, 0x643U, 0x0339U },
    { "18_PDM", "Passenger Door Control (PDM)",  1U, 0x248U, 0x648U, 0x0339U },
    { "10_ICM", "Radio & Display (ICM)",         1U, 0x247U, 0x647U, 0x0365U },
  };
  outCount = sizeof(kTargets) / sizeof(kTargets[0]);
  return kTargets;
}

const SpsTargetDef *findSaab93SpsTarget(const char *tagOrNull, uint8_t bus, uint16_t txId) {
  size_t n = 0U;
  const SpsTargetDef *arr = getSaab93SpsTargets(n);
  if (tagOrNull && tagOrNull[0]) {
    for (size_t i = 0U; i < n; ++i) {
      if (std::strcmp(arr[i].tag, tagOrNull) == 0) return &arr[i];
    }
  }
  for (size_t i = 0U; i < n; ++i) {
    if (arr[i].bus == bus && arr[i].tx_id == txId) return &arr[i];
  }
  return nullptr;
}

CrossFlashVerdict evaluateCimCrossFlashShield(const LiveEcuSpsInfo &info) {
  CrossFlashVerdict v{};
  v.target_pn = 12842079UL;

  if (!info.online) {
    v.reason = "03_CIM did not respond to $1A identification on P-Bus 0x245.";
    return v;
  }

  // 1. Hard-block VIN model years 2003..2005 for 12842079AA
  if (info.model_year >= 2003U && info.model_year <= 2005U) {
    char buf[160];
    std::snprintf(buf, sizeof(buf),
                  "CROSS-FLASH SHIELD BLOCKED: %u Model Year CIM (VIN %s) is incompatible with 2006-2009 12842079AA.",
                  static_cast<unsigned>(info.model_year), info.vin);
    v.reason = buf;
    return v;
  }

  // 2. Hard-block 2003-2005 HW/SW PNs & 2010+ 12821667BA downgrade BEFORE any $28/$A5/$34!
  static constexpr uint32_t kBlocked2003To2005Pns[] = {
    12787851UL, 12787852UL, 12802313UL, 12802314UL, 12805568UL, 12805569UL,
    12786575UL, 12800625UL, 12801147UL, 12800471UL, 12801016UL, 12800185UL,
    12804200UL, 12805154UL, 12805099UL, 12805566UL
  };
  const uint32_t pns[4] = { info.hw_pn, info.sw_pn, info.cal_pn, info.base_pn };
  for (uint32_t p : pns) {
    if (p == 0UL) continue;
    if (p == 12821667UL) {
      v.reason = "CROSS-FLASH SHIELD BLOCKED: 2010+ CIM 12821667BA detected — downgrading to 12842079AA is forbidden.";
      return v;
    }
    for (uint32_t b : kBlocked2003To2005Pns) {
      if (p == b) {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "CROSS-FLASH SHIELD BLOCKED: 2003-2005 CIM PN %lu is incompatible with 12842079AA.",
                      static_cast<unsigned long>(p));
        v.reason = buf;
        return v;
      }
    }
  }

  if ((info.cal_pn >= 12840000UL && info.cal_pn <= 12849999UL && info.cal_pn != 12842079UL) ||
      (info.sw_pn  >= 12840000UL && info.sw_pn  <= 12849999UL && info.sw_pn  != 12842079UL)) {
    v.reason = "CROSS-FLASH SHIELD BLOCKED: Distinct 1284xxxx CIM software family.";
    return v;
  }

  // 3. Explicit 2006-2009 NG9-3 M16C allowlist
  static constexpr uint32_t kAllowedNg93CimPns[] = {
    12842079UL, 12803037UL, 12803038UL, 12760544UL, 12761344UL,
    12771797UL, 12777264UL, 12761345UL, 12756474UL, 12769923UL,
    12771229UL, 12772782UL, 12778246UL, 12780541UL, 12785505UL,
    12802463UL, 12805012UL, 12847563UL, 12789509UL
  };
  bool matchedAllow = false;
  for (uint32_t p : pns) {
    if (p == 0UL) continue;
    for (uint32_t a : kAllowedNg93CimPns) {
      if (p == a) { matchedAllow = true; break; }
    }
    if (matchedAllow) break;
  }
  if (!matchedAllow) {
    v.reason = "CROSS-FLASH SHIELD BLOCKED: Unrecognized CIM hardware/software part number.";
    return v;
  }

  v.allowed = true;
  v.reason  = "Compatible 2006-2009 M16C 03_CIM verified -> 12842079AA + MOD749.";
  return v;
}

bool extractMod749Loader867FromGbf(const uint8_t *gbf, size_t gbfLen, std::vector<uint8_t> &out867) {
  out867.clear();
  if (!gbf || gbfLen == 0U) return false;
  const std::vector<uint8_t> raw(gbf, gbf + gbfLen);
  return gd_studio::cim_patches::extractCimMod749Loader867(raw, out867) &&
         (out867.size() == CIM_MOD749_LOADER_SIZE_BYTES);
}

bool extractCim12842079Stock179kFromGbf(const uint8_t *gbf, size_t gbfLen, std::vector<uint8_t> &out179712) {
  out179712.clear();
  if (!gbf || gbfLen == 0U) return false;
  const std::vector<uint8_t> raw(gbf, gbf + gbfLen);
  uint8_t hdr20[20]{};
  bool hadHdr = false;
  if (!gd_studio::cim_patches::extractCimApp179kFromGbfOrBin(raw, out179712, hdr20, hadHdr) ||
      out179712.size() != CIM_APP_FLASH_SIZE_BYTES) {
    out179712.clear();
    return false;
  }
  return crc32Ieee(out179712.data(), out179712.size()) == CIM_STOCK_APP_CRC32;
}

bool buildCim12842079SpsCalibration(const uint8_t *mod749Gbf, size_t mod749GbfLen,
                                    const uint8_t *app12842079Gbf, size_t appGbfLen,
                                    GunkSpsCalMode mode,
                                    const gd_studio::GunkModOptionBlock *optOverride,
                                    ResolvedSpsCalibration &outCal) {
  outCal = {};
  outCal.mode          = mode;
  outCal.target_tag    = "03_CIM";
  outCal.target_app_pn = 12842079UL;
  outCal.alpha_code    = "AA";
  outCal.loader_addr   = CIM_MOD749_LOADER_LOAD_ADDR;
  outCal.app_base_addr = CIM_APP_FLASH_BASE_ADDR;

  if (!extractMod749Loader867FromGbf(mod749Gbf, mod749GbfLen, outCal.loader_payload)) {
    outCal.error = "Failed extracting 867-byte MOD749 M16C RAM flash driver.";
    return false;
  }
  std::vector<uint8_t> stock179k;
  if (!extractCim12842079Stock179kFromGbf(app12842079Gbf, appGbfLen, stock179k)) {
    outCal.error = "Failed extracting stock 12842079AA 179,712 B image (CRC32 != 0x9EDE969F).";
    return false;
  }

  if (mode == GunkSpsCalMode::FACTORY_STOCK) {
    outCal.app_payload = std::move(stock179k);
  } else {
    uint16_t crcsBe[3]{};
    std::wstring wErr;
    if (!gd_studio::cim_patches::buildDefaultGunkCim12842079(
            stock179k.data(), stock179k.size(), outCal.app_payload, crcsBe, wErr, nullptr)) {
      outCal.error = "Gunk Enhanced 12842079AA patch builder failed 3-stage CRC verification.";
      return false;
    }
    if (optOverride) {
      gd_studio::GunkModOptionBlock opt = *optOverride;
      gd_studio::finalizeGunkOptionBlock(opt, gd_studio::kGunkModIdCim, true);
      std::memcpy(outCal.app_payload.data() + gd_studio::cim_patches::kCimCaveOptBlockOff, &opt, sizeof(opt));
      updateCim12842079ThreeBankCrc(outCal.app_payload.data(), outCal.app_payload.size());
    }
  }

  outCal.three_bank_ok = verifyCim12842079ThreeBankCrc(outCal.app_payload.data(), outCal.app_payload.size());
  if (!outCal.three_bank_ok) {
    outCal.error = "3-bank MCRF4XX flash checksum verification failed on resolved 12842079AA image.";
    return false;
  }
  outCal.app_crc32 = crc32Ieee(outCal.app_payload.data(), outCal.app_payload.size());
  sha256Compute(outCal.app_payload.data(), outCal.app_payload.size(), outCal.app_sha256);
  outCal.ready = true;
  return true;
}

bool resolveCim12842079FromDirectories(const std::vector<std::string> &searchDirsUtf8,
                                       GunkSpsCalMode mode,
                                       const gd_studio::GunkModOptionBlock *optOverride,
                                       ResolvedSpsCalibration &outCal) {
  outCal = {};
  std::vector<uint8_t> mod749Bytes, appBytes;
  std::string foundDir;

  std::vector<std::string> allDirs = searchDirsUtf8;
#if defined(_WIN32)
  allDirs.push_back(wideToUtf8Str(getWindowsVaultOriginalsCalDir(false) + L"\\raw"));
  allDirs.push_back(wideToUtf8Str(getWindowsVaultOriginalsCalDir(false)));
  allDirs.push_back(wideToUtf8Str(getWindowsGunkSuiteSpsCacheDir(false)));
#endif

  for (const std::string &dir : allDirs) {
    if (dir.empty()) continue;
    std::string base = dir;
    while (!base.empty() && (base.back() == '/' || base.back() == '\\')) base.pop_back();

    const char *kSubCandidates[] = { "", "/2006_Saab_93_LATEST_US_EN", "/raw" };
    for (const char *sub : kSubCandidates) {
      const std::string d = base + sub;
      const std::string pApp1 = d + "/01_MOD6186_12842079AA.gbf";
      const std::string pLdr1 = d + "/02_MOD749_12789509AA.gbf";
      if (mod749Bytes.empty()) {
        std::vector<uint8_t> cand, testLdr;
        if (readEntireFileUtf8(pLdr1.c_str(), cand, 65536U) &&
            extractMod749Loader867FromGbf(cand.data(), cand.size(), testLdr)) {
          mod749Bytes = std::move(cand);
        }
      }
      if (appBytes.empty()) {
        std::vector<uint8_t> cand, testApp;
        if (readEntireFileUtf8(pApp1.c_str(), cand, 524288U) &&
            extractCim12842079Stock179kFromGbf(cand.data(), cand.size(), testApp)) {
          appBytes = std::move(cand);
        }
      }
      if (!mod749Bytes.empty() && !appBytes.empty()) {
        foundDir = d;
        break;
      }
    }
    if (!mod749Bytes.empty() && !appBytes.empty()) break;

#if defined(_WIN32)
    // Recursively walk up to depth 6 inside vault_originals/calibrations/raw (e.g. modules/03_CIM/ECU_6187/...)
    std::function<void(const std::wstring &, int)> scanTree = [&](const std::wstring &curW, int depth) {
      if (depth > 6 || (!mod749Bytes.empty() && !appBytes.empty())) return;
      WIN32_FIND_DATAW ffd{};
      HANDLE hFind = FindFirstFileW((curW + L"\\*").c_str(), &ffd);
      if (hFind == INVALID_HANDLE_VALUE) return;
      std::vector<std::wstring> childDirs;
      do {
        if (wcscmp(ffd.cFileName, L".") == 0 || wcscmp(ffd.cFileName, L"..") == 0) continue;
        const std::wstring fullW = curW + L"\\" + ffd.cFileName;
        if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
          if (depth < 6) childDirs.push_back(fullW);
        } else {
          std::wstring fnLow = ffd.cFileName;
          for (wchar_t &c : fnLow) c = static_cast<wchar_t>(towlower(c));
          if (fnLow.size() > 4U && fnLow.substr(fnLow.size() - 4U) == L".gbf") {
            if (mod749Bytes.empty() &&
                (fnLow.find(L"mod749") != std::wstring::npos || fnLow.find(L"12789509") != std::wstring::npos)) {
              std::vector<uint8_t> cand, testLdr;
              if (readEntireFileUtf8(wideToUtf8Str(fullW).c_str(), cand, 65536U) &&
                  extractMod749Loader867FromGbf(cand.data(), cand.size(), testLdr)) {
                mod749Bytes = std::move(cand);
              }
            }
            if (appBytes.empty() && fnLow.find(L"12842079") != std::wstring::npos) {
              std::vector<uint8_t> cand, testApp;
              if (readEntireFileUtf8(wideToUtf8Str(fullW).c_str(), cand, 524288U) &&
                  extractCim12842079Stock179kFromGbf(cand.data(), cand.size(), testApp)) {
                appBytes = std::move(cand);
              }
            }
            if (!mod749Bytes.empty() && !appBytes.empty()) {
              foundDir = wideToUtf8Str(curW);
              break;
            }
          }
        }
      } while (FindNextFileW(hFind, &ffd));
      FindClose(hFind);
      for (const auto &cd : childDirs) {
        if (!mod749Bytes.empty() && !appBytes.empty()) break;
        scanTree(cd, depth + 1);
      }
    };
    scanTree(utf8ToWideStr(base), 0);
    if (!mod749Bytes.empty() && !appBytes.empty()) break;
#endif
  }

  if (mod749Bytes.empty() || appBytes.empty()) {
    outCal.error = "Could not locate 01_MOD6186_12842079AA.gbf and 02_MOD749_12789509AA.gbf in local calibration cache.";
    return false;
  }

  if (!buildCim12842079SpsCalibration(mod749Bytes.data(), mod749Bytes.size(),
                                      appBytes.data(), appBytes.size(),
                                      mode, optOverride, outCal)) {
    return false;
  }
  outCal.source_desc = foundDir;
  return true;
}

bool gatherLiveEcuSpsInfo(const SpsTargetDef &target,
                          const IsotpTransceiveFn &isotp,
                          LiveEcuSpsInfo &outInfo) {
  outInfo = {};
  std::strncpy(outInfo.tag, target.tag, sizeof(outInfo.tag) - 1U);
  outInfo.bus   = target.bus;
  outInfo.tx_id = target.tx_id;
  outInfo.rx_id = target.rx_id;
  if (!isotp) return false;

  auto queryDid = [&](uint8_t did, std::vector<uint8_t> &rx) -> bool {
    const uint8_t req[2] = { 0x1AU, did };
    uint8_t nrc = 0U;
    return isotp(target.bus, target.tx_id, target.rx_id, req, 2U, rx, &nrc, 700U) &&
           rx.size() >= 3U && rx[0] == 0x5AU && rx[1] == did;
  };

  std::vector<uint8_t> rx;
  if (queryDid(0x90U, rx) && rx.size() >= 19U) {
    outInfo.online = true;
    for (size_t i = 0U; i < 17U; ++i) {
      const char c = static_cast<char>(rx[2U + i]);
      outInfo.vin[i] = ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) ? c : 'X';
    }
    outInfo.vin[17]    = '\0';
    outInfo.model_year = decodeSaabVinModelYear(outInfo.vin);
  }
  if (queryDid(0xCBU, rx)) { outInfo.online = true; outInfo.hw_pn   = parseDidPnPayload(&rx[2], rx.size() - 2U); }
  if (queryDid(0xC1U, rx)) { outInfo.online = true; outInfo.sw_pn   = parseDidPnPayload(&rx[2], rx.size() - 2U); }
  if (queryDid(0xC2U, rx)) { outInfo.online = true; outInfo.cal_pn  = parseDidPnPayload(&rx[2], rx.size() - 2U); }
  if (queryDid(0xCCU, rx)) { outInfo.online = true; outInfo.base_pn = parseDidPnPayload(&rx[2], rx.size() - 2U); }

  // Independent key-in-ON check ($1A 0x45 and $1A 0x10)
  if (target.bus == 0U && target.tx_id == 0x245U) {
    bool k45 = false;
    if (queryDid(0x45U, rx)) {
      for (size_t k = 2U; k < rx.size(); ++k) {
        if (rx[k] != 0x00U) { k45 = true; break; }
      }
    }
    bool k10 = false;
    if (queryDid(0x10U, rx)) {
      if ((rx[2] & 0x01U) != 0U || (rx.size() >= 4U && (rx[3] & 0x0FU) != 0U)) k10 = true;
    }
    outInfo.ign_key_on = (k45 || k10);
  }

  // Check if module already answers Gunk Option Block $1A 0xF7
  if (queryDid(gd_studio::kGunkOptDid, rx) && rx.size() >= (2U + sizeof(gd_studio::GunkModOptionBlock))) {
    if (gd_studio::validateGunkOptionBlock(&rx[2], rx.size() - 2U, &outInfo.live_opt)) {
      outInfo.already_gunked = true;
    }
  }
  return outInfo.online;
}

bool readValidatedCim512BackupOver23(const IsotpTransceiveFn &isotp,
                                     const SleepMsFn &sleepFn,
                                     uint8_t out512[512],
                                     std::string *outErr,
                                     const SeedKeySolverFn &keySolver) {
  if (!isotp || !out512) return false;
  std::memset(out512, 0xFF, 512U);

  // If keySolver is supplied, perform GMLAN $27 01/02 (0x0365) unlock before $23 read
  // (with automatic 10.5s NRC 0x37 hold + zero-key abort protection).
  if (keySolver) {
    const uint8_t qSeed[2] = { 0x27U, 0x01U };
    bool unlocked = false;
    for (int r37 = 0; r37 < 4; ++r37) {
      std::vector<uint8_t> sRx;
      uint8_t nrc = 0U;
      const bool ok = isotp(0U, 0x245U, 0x645U, qSeed, 2U, sRx, &nrc, 900U);
      if (!ok && nrc == 0x37U) {
        for (int w = 0; w < 5; ++w) {
          if (sleepFn) sleepFn(2100U);
          const uint8_t tp = 0x3EU;
          std::vector<uint8_t> dRx;
          uint8_t dNrc = 0U;
          (void)isotp(0U, 0x245U, 0x645U, &tp, 1U, dRx, &dNrc, 120U);
        }
        continue;
      }
      if (!ok || sRx.size() < 4U || sRx[0] != 0x67U || sRx[1] != 0x01U) break;
      const uint16_t seed = rdBe16(&sRx[2]);
      if (seed == 0x0000U) {
        unlocked = true;
        break;
      }
      uint16_t key = 0U;
      if (!keySolver(0x0365U, seed, key) || key == 0x0000U) {
        if (outErr) *outErr = "SEC VAULT NOT LOADED — aborted before $27 02 TX (never sending key 0x0000).";
        return false;
      }
      if (sleepFn) sleepFn(12U);
      const uint8_t kReq[4] = { 0x27U, 0x02U, static_cast<uint8_t>(key >> 8U), static_cast<uint8_t>(key & 0xFFU) };
      std::vector<uint8_t> kRx;
      uint8_t kNrc = 0U;
      if (isotp(0U, 0x245U, 0x645U, kReq, 4U, kRx, &kNrc, 900U) && kRx.size() >= 2U && kRx[0] == 0x67U) {
        unlocked = true;
      }
      break;
    }
    if (!unlocked) {
      if (outErr) *outErr = "Failed unlocking 03_CIM SecurityAccess ($27 0x0365) for 93LC66A backup.";
      return false;
    }
    if (sleepFn) sleepFn(12U);
  }

  auto readSlice = [&](uint32_t addr24, uint8_t sz, uint8_t *dst) -> bool {
    const uint8_t req[6] = {
      0x23U,
      static_cast<uint8_t>((addr24 >> 16U) & 0xFFU),
      static_cast<uint8_t>((addr24 >> 8U) & 0xFFU),
      static_cast<uint8_t>(addr24 & 0xFFU),
      0x00U,
      sz
    };
    for (int attempt = 0; attempt < 2; ++attempt) {
      if (sleepFn) {
        sleepFn(12U); // GMLAN P3_client >= 12 ms gap before every $23 slice
      }
      std::vector<uint8_t> rx;
      uint8_t nrc = 0U;
      if (isotp(0U, 0x245U, 0x645U, req, 6U, rx, &nrc, 750U)) {
        if (rx.size() >= static_cast<size_t>(4U + sz) && rx[0] == 0x63U) {
          std::memcpy(dst, &rx[4], sz);
          return true;
        }
        if (rx.size() >= static_cast<size_t>(1U + sz) && rx[0] == 0x63U) {
          std::memcpy(dst, &rx[1], sz);
          return true;
        }
      }
      if (attempt == 0 && sleepFn) sleepFn(30U);
    }
    return false;
  };

  uint8_t hdr27[27]{};
  const bool gotHdr = readSlice(0x200000UL, 27U, hdr27) || readSlice(0x1012B9UL, 27U, hdr27);
  if (!gotHdr) {
    if (outErr) *outErr = "Failed reading 27-byte CIM 93LC66A header slice over $23.";
    return false;
  }

  uint8_t shadow275[275]{};
  uint16_t off = 0U;
  while (off < 275U) {
    const uint8_t chunk = ((275U - off) > 16U) ? 16U : static_cast<uint8_t>(275U - off);
    if (!readSlice(0x1012D4UL + off, chunk, shadow275 + off)) {
      if (outErr) *outErr = "Failed reading 275-byte CIM 93LC66A shadow RAM slice over $23.";
      return false;
    }
    off = static_cast<uint16_t>(off + chunk);
  }

  // Assemble & validate 512 B image (supports both Cim93Lc66 codec and direct 512 B $23 mirror)
#if defined(GUNK_HAS_CIM_93LC66_CODEC_H)
  Cim93Lc66::Report rep{};
  if (Cim93Lc66::assembleFromLive23(hdr27, 27U, shadow275, out512, rep) &&
      rep.validCrcs24 >= Cim93Lc66::MIN_VALID_CRCS) {
    if (sleepFn) sleepFn(12U);
    return true;
  }
#endif
  // Fallback: direct 512 B $23 read @ 0x200000..0x2001FF with 16-slot MCRF4XX validation
  uint16_t rawOff = 0U;
  bool gotRaw512 = true;
  while (rawOff < 512U) {
    const uint8_t chunk = ((512U - rawOff) > 16U) ? 16U : static_cast<uint8_t>(512U - rawOff);
    if (!readSlice(0x200000UL + rawOff, chunk, out512 + rawOff)) {
      gotRaw512 = false;
      break;
    }
    rawOff = static_cast<uint16_t>(rawOff + chunk);
  }
  if (gotRaw512) {
    cim_nvm_validation_t val{};
    cim_nvm_validate_unmasked(out512, &val);
    if (val.valid_crc_copies >= 16U) {
      if (sleepFn) sleepFn(12U);
      return true;
    }
  }
  if (outErr) *outErr = "512-byte 93LC66A backup failed MCRF4XX CRC validation (refusing to flash without valid backup).";
  return false;
}

bool buildCim12842079Gdj2Image(const ResolvedSpsCalibration &cal,
                               bool benchOverride,
                               uint16_t minVbatMv,
                               std::vector<uint8_t> &outGdj2,
                               uint32_t &outCrc32,
                               uint8_t outSha256[32]) {
  outGdj2.clear();
  outCrc32 = 0U;
  std::memset(outSha256, 0, 32U);
  if (!cal.ready ||
      cal.loader_payload.size() != CIM_MOD749_LOADER_SIZE_BYTES ||
      cal.app_payload.size() != CIM_APP_FLASH_SIZE_BYTES ||
      !verifyCim12842079ThreeBankCrc(cal.app_payload.data(), cal.app_payload.size())) {
    return false;
  }

  PortableGdj2Builder jb;
  jb.begin(/*bus=*/0U, /*txId=*/0x245U, /*rxId=*/0x645U, /*funcId=*/0x101U,
           /*tpMs=*/2000U, /*abortSettleMs=*/80U,
           static_cast<uint8_t>(GDJ_HF_RESTORE_ON_FAIL | (benchOverride ? GDJ_HF_BENCH_OVERRIDE : 0U)),
           minVbatMv, 0x00U);

  const uint32_t offLdr = jb.addBlob(cal.loader_payload.data(), static_cast<uint32_t>(cal.loader_payload.size()));
  const uint32_t offApp = jb.addBlob(cal.app_payload.data(), static_cast<uint32_t>(cal.app_payload.size()));

  const uint8_t sf3E[1] = { 0x3EU };
  const uint8_t sf28[1] = { 0x28U };
  jb.opFuncSf(sf3E, 1U);
  jb.opDrain(25U);
  jb.opFuncSf(sf28, 1U);
  jb.opDrain(65U);
  jb.opTp(true);

  // App-mode $27 pre-unlock (tolerated), pause $3E across physical $A5 01 -> 0xE5 -> $A5 03, then bootblock $27
  jb.opSec27(0x01U, 0x0365U, GDJ_SF_TOLERATE_FAIL);
  jb.opTp(false);
  jb.opA5Prog(350U);

  jb.opTp(true);
  jb.opSec27(0x01U, 0x0365U, 0U);

  // MOD749 (867 B @ 0x0C0000 -> M16C 0x000400) upload & $36 80 activation
  uint8_t req34L[6] = { 0x34U, 0x00U, 0, 0, 0, 0 };
  wrBe32(&req34L[2], CIM_MOD749_LOADER_SIZE_BYTES);
  jb.opIsotp(0U, 0x74U, 2000U, 10000UL, req34L, 6U);
  jb.opUpload32(0x00U, 256U, CIM_MOD749_LOADER_LOAD_ADDR, offLdr,
                static_cast<uint32_t>(cal.loader_payload.size()), 0x76U, 2000U, 10000UL);

  uint8_t reqExecL[6] = { 0x36U, 0x80U, 0, 0, 0, 0 };
  wrBe32(&reqExecL[2], CIM_MOD749_LOADER_LOAD_ADDR);
  jb.opIsotp(0U, 0x76U, 2000U, 10000UL, reqExecL, 6U);
  jb.opDrain(250U);

  // Autonomous Commit Point: all $27 keys verified; C6 completes $34 + 702x$36 + $A2 + $20 even on link drop
  jb.opCommitPoint();

  uint8_t erase34[6] = { 0x34U, 0x00U, 0, 0, 0, 0 };
  wrBe32(&erase34[2], CIM_APP_FLASH_SIZE_BYTES);
  jb.opIsotp(0U, 0x74U, 2500U, 45000UL, erase34, 6U);

  jb.opUpload32(0x00U, 256U, CIM_APP_FLASH_BASE_ADDR, offApp,
                CIM_APP_FLASH_SIZE_BYTES, 0x76U, 4500U, 15000UL);

  uint8_t fin80[6] = { 0x36U, 0x80U, 0, 0, 0, 0 };
  wrBe32(&fin80[2], CIM_APP_FLASH_BASE_ADDR);
  jb.opIsotp(GDJ_IF_ALLOW_FAIL, 0x76U, 3000U, 8000UL, fin80, 6U);

  jb.opVerifyA2(1500U, 5000UL);
  jb.opRestore(60U);

  jb.finish(outGdj2);
  outCrc32 = crc32Ieee(outGdj2.data(), outGdj2.size());
  sha256Compute(outGdj2.data(), outGdj2.size(), outSha256);
  return true;
}

namespace {
struct PauseGuard68k {
  std::function<void(bool)> fn;
  explicit PauseGuard68k(std::function<void(bool)> f) : fn(std::move(f)) {
    if (fn) fn(true);
  }
  ~PauseGuard68k() {
    if (fn) fn(false);
  }
};
} // namespace

SpsProgramResult executeOfflineSpsCimProgram(const IsotpTransceiveFn &isotp,
                                             const SleepMsFn &sleepFn,
                                             const SaveCimBackupFn &saveBackupFn,
                                             const BlkxStageExecFn &blkxExecFn,
                                             const std::function<void(bool)> &pause68kBusFn,
                                             const std::function<void()> &sweepUCodesFn,
                                             const ResolvedSpsCalibration &cal,
                                             bool benchOverride,
                                             uint16_t minVbatMv,
                                             const SpsProgressFn &progressFn,
                                             const SeedKeySolverFn &keySolver) {
  SpsProgramResult res{};
  PauseGuard68k pauseGuard(pause68kBusFn);

  if (progressFn) progressFn(5, "Checking Key & Part Number...");
  size_t tCnt = 0U;
  const SpsTargetDef *cimTarget = getSaab93SpsTargets(tCnt); // index 0 is 03_CIM
  LiveEcuSpsInfo live{};
  if (!gatherLiveEcuSpsInfo(cimTarget[0], isotp, live)) {
    res.message = "Steering Lock & Keys (CIM) did not respond — check ignition key is ON.";
    return res;
  }

  const CrossFlashVerdict shield = evaluateCimCrossFlashShield(live);
  if (!shield.allowed) {
    res.blocked_guard = true;
    res.message       = shield.reason;
    return res;
  }

  if (!benchOverride && !live.ign_key_on) {
    res.message = "Turn paired ignition key to ON before updating Steering Lock & Keys (CIM).";
    return res;
  }

  if (!cal.ready) {
    res.message = cal.error.empty() ? "Calibration package is not ready." : cal.error;
    return res;
  }

  // Mandatory pre-flash 512 B 93LC66A backup (app-mode $27 unlock happens inside backup caller or BLKX)
  if (progressFn) progressFn(18, "Saving Key & Immobilizer Backup...");
  uint8_t raw512[512]{};
  std::string bakErr;
  if (!readValidatedCim512BackupOver23(isotp, sleepFn, raw512, &bakErr, keySolver)) {
    res.message = bakErr;
    return res;
  }
  if (saveBackupFn) {
    if (!saveBackupFn(raw512, live.vin, res.backup_note)) {
      res.message = "Failed saving mandatory Key & Immobilizer pre-flash backup.";
      return res;
    }
  }
  res.backup_saved = true;

  if (progressFn) progressFn(32, "Loading Update Into Dongle Memory (0%)...");
  std::vector<uint8_t> gdj2;
  if (!buildCim12842079Gdj2Image(cal, benchOverride, minVbatMv, gdj2, res.staged_crc32, res.staged_sha256)) {
    res.message = "Failed building verified dongle stage image.";
    return res;
  }

  if (!blkxExecFn) {
    res.message = "No dongle stage-to-flash hardware executor attached.";
    return res;
  }
  std::string execErr;
  if (!blkxExecFn(GD_BLKX_JOB_CIM_FLASH_179K, gdj2.data(), static_cast<uint32_t>(gdj2.size()),
                  res.staged_crc32, res.staged_sha256, execErr)) {
    res.message = execErr.empty() ? "Module software update failed." : execErr;
    return res;
  }

  if (progressFn) progressFn(96, "Clearing Neighbor Fault Codes & Finishing...");
  if (sweepUCodesFn) sweepUCodesFn();
  if (progressFn) progressFn(100, "Programming Complete");

  res.ok      = true;
  res.message = "Programming Complete";
  return res;
}

SpsProgramResult executeOfflineSpsIbusGbfProgram(const SpsTargetDef &target,
                                                 const IsotpTransceiveFn &isotp,
                                                 const BlkxStageExecFn &blkxExecFn,
                                                 const std::function<void(bool)> &pause68kBusFn,
                                                 const std::function<void()> &sweepUCodesFn,
                                                 const ResolvedSpsCalibration &cal,
                                                 uint16_t chunkBytes,
                                                 uint16_t altAlgo,
                                                 bool postAeF0,
                                                 bool benchOverride,
                                                 uint16_t minVbatMv,
                                                 const SpsProgressFn &progressFn) {
  SpsProgramResult res{};
  PauseGuard68k pauseGuard(pause68kBusFn);

  if (progressFn) progressFn(8, "Checking Key & Part Number...");
  LiveEcuSpsInfo live{};
  if (!gatherLiveEcuSpsInfo(target, isotp, live)) {
    res.message = formatMechanicModuleTitle(target.tag, false) + " did not respond — check ignition key is ON.";
    return res;
  }

  const CrossFlashVerdict shield = evaluateIbusModuleCrossFlashShield(target.tag, cal.target_app_pn, live);
  if (!shield.allowed) {
    res.blocked_guard = true;
    res.message       = shield.reason;
    return res;
  }

  if (!cal.ready || cal.loader_payload.empty() || cal.app_payload.empty()) {
    res.message = cal.error.empty() ? "Module software package is not ready." : cal.error;
    return res;
  }

  if (progressFn) progressFn(28, "Loading Update Into Dongle Memory (0%)...");
  std::vector<uint8_t> gdj2;
  std::string buildErr;
  if (!buildIbusGbfGdj2Image(target.tx_id, chunkBytes, target.default_algo, altAlgo, postAeF0,
                             cal.loader_payload.data(), cal.loader_payload.size(),
                             cal.app_payload.data(), cal.app_payload.size(),
                             benchOverride, minVbatMv,
                             gdj2, res.staged_crc32, res.staged_sha256, &buildErr)) {
    res.blocked_guard = (buildErr.find("BLOCKED") != std::string::npos);
    res.message       = buildErr.empty() ? "Failed building dongle stage image." : buildErr;
    return res;
  }

  if (!blkxExecFn) {
    res.message = "No dongle stage-to-flash hardware executor attached.";
    return res;
  }
  std::string execErr;
  if (!blkxExecFn(GD_BLKX_JOB_IBUS_GBF_FLASH, gdj2.data(), static_cast<uint32_t>(gdj2.size()),
                  res.staged_crc32, res.staged_sha256, execErr)) {
    res.message = execErr.empty() ? "Module software update failed." : execErr;
    return res;
  }

  if (progressFn) progressFn(96, "Clearing Neighbor Fault Codes & Finishing...");
  if (sweepUCodesFn) sweepUCodesFn();
  if (progressFn) progressFn(100, "Programming Complete");

  res.ok      = true;
  res.message = "Programming Complete";
  return res;
}

// ============================================================================
// 4. Portable Host GDJ2 COBS Client
// ============================================================================
bool runHostBlkxStageJobV2(const CobsRpcExchangeFn &rpc,
                           const PopBlkxSeedEvtFn &popSeedEvt,
                           bool isBleLink,
                           uint8_t jobKind,
                           const uint8_t *gdj2Img,
                           uint32_t gdj2Len,
                           bool benchOverride,
                           uint16_t minVbatMv,
                           const SeedKeySolverFn &keySolver,
                           const SleepMsFn &sleepFn,
                           const SpsProgressFn &progressFn,
                           HostStageRunStats &outStats) {
  outStats = {};
  if (!rpc || !gdj2Img || gdj2Len < sizeof(GdBlkxJobImgHdrV2) || gdj2Len > GD_BLKX_STAGE_MAX_BYTES) {
    outStats.error = "Invalid GDJ2 image size or missing COBS RPC transport.";
    return false;
  }

  // 1. BLKX HELLO v2 check
  {
    GdBlkxHelloReq hreq{};
    hreq.host_ver = GD_BLKX_VERSION;
    hreq.link     = isBleLink ? 1U : 0U;
    hreq.link_mtu = isBleLink ? 512U : 0U;
    hreq.phy_2m   = isBleLink ? 1U : 0U;

    uint8_t rspCmd = 0U;
    std::vector<uint8_t> rsp;
    if (!rpc(GD_CMD_BLKX_HELLO, &hreq, sizeof(hreq), rspCmd, rsp, 1500U) ||
        rspCmd != GD_RSP_BLKX_HELLO || rsp.size() < sizeof(GdBlkxHelloRsp)) {
      outStats.error = "GunkDong did not respond to BLKX v2 HELLO (upgrade C6 firmware to v3.0.0+).";
      return false;
    }
    GdBlkxHelloRsp hr{};
    std::memcpy(&hr, rsp.data(), sizeof(hr));
    if (hr.ver < 2U || (hr.features & GD_BLKX_FEAT_STAGE_FLASH) == 0U || hr.stage_max_bytes < gdj2Len) {
      outStats.error = "Connected GunkDong lacks 4 MB blkx_stage GDJ2 partition capacity.";
      return false;
    }
  }

  const uint32_t imgCrc = crc32Ieee(gdj2Img, gdj2Len);
  uint8_t imgSha[32]{};
  sha256Compute(gdj2Img, gdj2Len, imgSha);

  // 2. JOB_BEGIN v2 (48 B)
  static uint8_t s_nextJobId = 0x40U;
  const uint8_t jobId = ++s_nextJobId ? s_nextJobId : (++s_nextJobId);
  {
    GdBlkxJobBeginV2Req breq{};
    breq.job_id         = jobId;
    breq.kind           = jobKind;
    breq.flags          = benchOverride ? GD_BLKX_JBF_BENCH_OVERRIDE : 0U;
    breq.total_len      = gdj2Len;
    breq.crc32          = imgCrc;
    std::memcpy(breq.sha256, imgSha, 32U);
    breq.key_timeout_ms = 6000U;
    breq.min_vbat_mv    = minVbatMv;

    uint8_t rspCmd = 0U;
    std::vector<uint8_t> rsp;
    // Allow up to 8s for C6 64 KB sector-aligned blkx_stage erase
    if (!rpc(GD_CMD_BLKX_JOB_BEGIN, &breq, sizeof(breq), rspCmd, rsp, 8000U) ||
        rspCmd != GD_RSP_BLKX_JOB || rsp.size() < GD_BLKX_JOB_RSP_V1_LEN) {
      outStats.error = "BLKX JOB_BEGIN v2 failed on GunkDong.";
      return false;
    }
    GdBlkxJobRsp jr{};
    std::memcpy(&jr, rsp.data(), std::min(sizeof(jr), rsp.size()));
    if (jr.status != GD_BLKX_OK) {
      outStats.final_status = jr.status;
      outStats.error        = (jr.status == GD_BLKX_ERR_NO_VBAT)
                                ? "OBD +12V VBAT < 10.70 V (attach battery maintainer)."
                                : "BLKX JOB_BEGIN rejected by GunkDong.";
      return false;
    }
  }

  // 3. Stream chunks into blkx_stage (480 B w/ 8-chunk window on BLE; 1024 B ACKed on USB)
  const uint16_t chunkMax = isBleLink ? 480U : 1024U;
  const uint8_t  winSize  = isBleLink ? GD_BLKX_STAGE_BLE_WINDOW : 1U;
  uint32_t offset = 0U;
  uint16_t seq16  = 0U;
  uint8_t  inWin  = 0U;

  while (offset < gdj2Len) {
    const uint16_t step = static_cast<uint16_t>(std::min<uint32_t>(chunkMax, gdj2Len - offset));
    const bool isLast   = (offset + step >= gdj2Len);
    ++inWin;
    const bool needAck  = isLast || (inWin >= winSize);

    std::vector<uint8_t> pkt(sizeof(GdBlkxJobDataV2Hdr) + step);
    GdBlkxJobDataV2Hdr dh{};
    dh.job_id = jobId;
    dh.flags  = GD_BLKX_JDF_ACK_NOW; // synchronous RPC exchange expects reply per frame
    dh.len    = step;
    dh.offset = offset;
    dh.crc16  = crc16CcittFalse(gdj2Img + offset, step);
    dh.seq16  = seq16++;
    std::memcpy(pkt.data(), &dh, sizeof(dh));
    std::memcpy(pkt.data() + sizeof(dh), gdj2Img + offset, step);

    uint8_t rspCmd = 0U;
    std::vector<uint8_t> rsp;
    if (!rpc(GD_CMD_BLKX_JOB_DATA, pkt.data(), static_cast<uint16_t>(pkt.size()), rspCmd, rsp, 2500U) ||
        rspCmd != GD_RSP_BLKX_JOB || rsp.size() < GD_BLKX_JOB_RSP_V1_LEN) {
      outStats.error = "BLKX JOB_DATA chunk transfer failed.";
      return false;
    }
    GdBlkxJobRsp jr{};
    std::memcpy(&jr, rsp.data(), std::min(sizeof(jr), rsp.size()));
    if (jr.status == GD_BLKX_ERR_SEQ && rsp.size() >= sizeof(GdBlkxJobRsp)) {
      offset = jr.staged_bytes32;
      inWin  = 0U;
      continue;
    }
    if (jr.status != GD_BLKX_OK) {
      outStats.final_status = jr.status;
      outStats.error        = "BLKX JOB_DATA rejected by C6 CRC16/bounds check.";
      return false;
    }
    offset += step;
    ++outStats.chunks_sent;
    outStats.bytes_staged = offset;
    if (needAck) {
      inWin = 0U;
      if (progressFn) {
        const int stagePct = static_cast<int>((static_cast<uint64_t>(offset) * 100ULL) / gdj2Len);
        const int pct = 32 + static_cast<int>((static_cast<uint64_t>(offset) * 18ULL) / gdj2Len);
        char sline[72];
        std::snprintf(sline, sizeof(sline), "Loading Update Into Dongle Memory (%d%%)...", stagePct);
        progressFn(pct, sline);
      }
    }
  }

  // 4. JOB_COMMIT: C6 verifies full IEEE CRC-32 + SHA-256 across blkx_stage BEFORE any CAN TX!
  {
    GdBlkxJobCtlReq creq{ jobId, 0U };
    uint8_t rspCmd = 0U;
    std::vector<uint8_t> rsp;
    if (!rpc(GD_CMD_BLKX_JOB_COMMIT, &creq, sizeof(creq), rspCmd, rsp, 5000U) ||
        rspCmd != GD_RSP_BLKX_JOB || rsp.size() < GD_BLKX_JOB_RSP_V1_LEN) {
      outStats.error = "BLKX JOB_COMMIT timed out.";
      return false;
    }
    GdBlkxJobRsp jr{};
    std::memcpy(&jr, rsp.data(), std::min(sizeof(jr), rsp.size()));
    if (jr.status != GD_BLKX_OK || jr.state != GD_BLKX_JS_VERIFIED) {
      outStats.final_status = jr.status;
      outStats.error        = "BLKX JOB_COMMIT failed C6 NOR flash CRC-32 / SHA-256 verification!";
      return false;
    }
  }

  // 5. JOB_EXEC: start autonomous C6 executor
  {
    GdBlkxJobCtlReq ereq{ jobId, static_cast<uint8_t>(benchOverride ? GD_BLKX_JBF_BENCH_OVERRIDE : 0U) };
    uint8_t rspCmd = 0U;
    std::vector<uint8_t> rsp;
    if (!rpc(GD_CMD_BLKX_JOB_EXEC, &ereq, sizeof(ereq), rspCmd, rsp, 2500U) ||
        rspCmd != GD_RSP_BLKX_JOB || rsp.size() < GD_BLKX_JOB_RSP_V1_LEN) {
      outStats.error = "BLKX JOB_EXEC failed to launch.";
      return false;
    }
    GdBlkxJobRsp jr{};
    std::memcpy(&jr, rsp.data(), std::min(sizeof(jr), rsp.size()));
    if (jr.status != GD_BLKX_OK) {
      outStats.final_status = jr.status;
      outStats.error        = (jr.status == GD_BLKX_ERR_NO_VBAT)
                                ? "Pre-flash VBAT < 10.70 V or Engine RPM != 0 — aborted safely before CAN TX."
                                : "BLKX JOB_EXEC rejected.";
      return false;
    }
  }

  // 6. Drain GD_EVT_BLKX_JOB_SEED ($27 challenges), relay GD_CMD_BLKX_JOB_KEY, and poll JOB_QUERY
  uint8_t lastSolvedStep = 0xFFU;
  for (uint32_t pollIdx = 0U; pollIdx < 6000U; ++pollIdx) {
    GdBlkxJobSeedEvt se{};
    while (popSeedEvt && popSeedEvt(se)) {
      if (se.job_id != jobId) continue;
      const uint16_t algo16 = (se.algo != 0U) ? se.algo : 0x0365U;
      const uint16_t seed16 = (se.seed_len >= 2U) ? rdBe16(se.seed) : 0U;
      uint16_t key16 = 0U;
      bool solved = false;
      if (seed16 == 0x0000U) {
        key16  = 0x0000U;
        solved = true;
      } else if (keySolver && keySolver(algo16, seed16, key16) && key16 != 0x0000U) {
        solved = true;
      }

      GdBlkxJobKeyReq kreq{};
      kreq.job_id  = jobId;
      kreq.step    = se.step;
      kreq.status  = solved ? 0U : 1U;
      kreq.key_len = solved ? 2U : 0U;
      wrBe16(kreq.key, key16);

      uint8_t krCmd = 0U;
      std::vector<uint8_t> krRsp;
      (void)rpc(GD_CMD_BLKX_JOB_KEY, &kreq, sizeof(kreq), krCmd, krRsp, 1500U);
      if (!solved) {
        outStats.error = "SEC VAULT NOT LOADED — aborted before $27 02 TX (never sending key 0x0000).";
        return false;
      }
      if (se.step != lastSolvedStep) {
        lastSolvedStep = se.step;
        ++outStats.seeds_solved;
        if (progressFn) progressFn(54, "Unlocking Module Security...");
      }
    }

    GdBlkxJobCtlReq qreq{ jobId, 0U };
    uint8_t rspCmd = 0U;
    std::vector<uint8_t> rsp;
    if (!rpc(GD_CMD_BLKX_JOB_QUERY, &qreq, sizeof(qreq), rspCmd, rsp, 1500U) ||
        rspCmd != GD_RSP_BLKX_JOB || rsp.size() < GD_BLKX_JOB_RSP_V1_LEN) {
      // If past COMMIT_POINT, keep polling across transient BLE/USB blips while C6 flashes autonomously!
      if (sleepFn) sleepFn(50U);
      continue;
    }

    GdBlkxJobRsp jr{};
    std::memcpy(&jr, rsp.data(), std::min(sizeof(jr), rsp.size()));
    outStats.final_status = jr.status;
    outStats.final_state  = jr.state;
    outStats.fail_step    = jr.step;
    outStats.last_nrc     = jr.nrc;
    outStats.committed    = ((jr.flags & 0x01U) != 0U);

    if (jr.state == GD_BLKX_JS_WAIT_KEY && !popSeedEvt && jr.step != lastSolvedStep) {
      const uint16_t seed16 = jr.result_frames;
      const uint16_t algo16 = (jr.result_len != 0U) ? jr.result_len : 0x0365U;
      uint16_t key16 = 0U;
      bool solved = false;
      if (seed16 == 0x0000U) {
        key16  = 0x0000U;
        solved = true;
      } else if (keySolver && keySolver(algo16, seed16, key16) && key16 != 0x0000U) {
        solved = true;
      }

      GdBlkxJobKeyReq kreq{};
      kreq.job_id  = jobId;
      kreq.step    = jr.step;
      kreq.status  = solved ? 0U : 1U;
      kreq.key_len = solved ? 2U : 0U;
      wrBe16(kreq.key, key16);

      uint8_t krCmd = 0U;
      std::vector<uint8_t> krRsp;
      (void)rpc(GD_CMD_BLKX_JOB_KEY, &kreq, sizeof(kreq), krCmd, krRsp, 1500U);
      if (!solved) {
        outStats.error = "SEC VAULT NOT LOADED — aborted before $27 02 TX (never sending key 0x0000).";
        return false;
      }
      lastSolvedStep = jr.step;
      ++outStats.seeds_solved;
      if (progressFn) progressFn(54, "Unlocking Module Security...");
      continue;
    }

    if (jr.state == GD_BLKX_JS_RUNNING && progressFn && rsp.size() >= sizeof(GdBlkxJobRsp)) {
      if (std::strcmp(jr.msg, "sec_delay_0x37_10s5") == 0) {
        progressFn(53, "Security Wait Timer — Keep Key ON (10s)...");
      } else if (jr.total_bytes32 > 0U) {
        const int pct = 56 + static_cast<int>((static_cast<uint64_t>(jr.progress_bytes32) * 38ULL) / jr.total_bytes32);
        const uint32_t appPct = static_cast<uint32_t>(
            (static_cast<uint64_t>(jr.progress_bytes32) * 100ULL) / std::max<uint32_t>(1U, jr.total_bytes32));
        char sline[80];
        std::snprintf(sline, sizeof(sline),
                      "Writing Module Software — Do Not Turn Key Off (%lu%%)...",
                      static_cast<unsigned long>(std::min<uint32_t>(100U, appPct)));
        progressFn(std::min(95, pct), sline);
      }
    }

    if (jr.state == GD_BLKX_JS_DONE_OK && jr.status == GD_BLKX_OK) {
      outStats.ok = true;
      return true;
    }
    if (jr.state == GD_BLKX_JS_FAILED) {
      char ebuf[128];
      std::snprintf(ebuf, sizeof(ebuf), "BLKX job failed at step %u (status=0x%02X, NRC=0x%02X: %.24s)",
                    static_cast<unsigned>(jr.step), static_cast<unsigned>(jr.status),
                    static_cast<unsigned>(jr.nrc), jr.msg);
      outStats.error = ebuf;
      return false;
    }
    if (sleepFn) sleepFn(25U);
  }

  outStats.error = "Timed out waiting for autonomous C6 BLKX job completion.";
  return false;
}

// ============================================================================
// 5. Emulated RS-232 Virtual TIS Serial Responder
// ============================================================================
void GunkVirtualTisEngine::setSpsCallbacks(IsotpTransceiveFn isotp,
                                           SleepMsFn sleepFn,
                                           SaveCimBackupFn backupFn,
                                           BlkxStageExecFn blkxFn,
                                           std::function<void(bool)> pauseVmFn,
                                           std::function<void()> sweepFn) {
  m_isotp       = std::move(isotp);
  m_sleep       = std::move(sleepFn);
  m_saveBackup  = std::move(backupFn);
  m_blkxExec    = std::move(blkxFn);
  m_pauseVm     = std::move(pauseVmFn);
  m_sweepUCodes = std::move(sweepFn);
}

bool GunkVirtualTisEngine::onLiveVehicleVinObserved(const char *vin17, bool ignKeyOn, SasGrantSummary *outSum) {
  if (!ignKeyOn || !isValidVin17Chars(vin17)) return false;
  std::memcpy(m_lastVin, vin17, 17U);
  m_lastVin[17] = '\0';
  if (!m_cowCard || !m_cowCard->isOpen() || !m_keySolver) return false;
  SasGrantSummary sum{};
  const bool ok = autoGrantSasOnCowCard(*m_cowCard, m_lastVin, m_keySolver, m_vinLookup, sum);
  if (outSum) *outSum = sum;
  return ok;
}

std::vector<uint8_t> GunkVirtualTisEngine::buildFramedPacket(uint8_t cmd, const uint8_t *payload, uint16_t len) {
  std::vector<uint8_t> pkt(7U + len);
  pkt[0] = 0x5AU;
  pkt[1] = 0xA5U;
  pkt[2] = cmd;
  wrBe16(&pkt[3], len);
  if (payload && len > 0U) std::memcpy(&pkt[5], payload, len);
  const uint16_t crc = crc16CcittFalse(&pkt[2], 3U + len);
  wrBe16(&pkt[5U + len], crc);
  return pkt;
}

bool GunkVirtualTisEngine::parseFramedPacket(const std::vector<uint8_t> &wire, uint8_t &outCmd, std::vector<uint8_t> &outPayload) {
  outPayload.clear();
  if (wire.size() < 7U || wire[0] != 0x5AU || wire[1] != 0xA5U) return false;
  const uint16_t len = rdBe16(&wire[3]);
  if (wire.size() < static_cast<size_t>(7U + len)) return false;
  const uint16_t rxCrc   = rdBe16(&wire[5U + len]);
  const uint16_t calcCrc = crc16CcittFalse(&wire[2], 3U + len);
  if (rxCrc != calcCrc) return false;
  outCmd = wire[2];
  if (len > 0U) outPayload.assign(wire.begin() + 5, wire.begin() + 5 + len);
  return true;
}

void GunkVirtualTisEngine::feedTech2SerialTxBuf(const uint8_t *buf, size_t len) {
  if (!buf) return;
  for (size_t i = 0U; i < len; ++i) feedTech2SerialTxByte(buf[i]);
}

void GunkVirtualTisEngine::feedTech2SerialTxByte(uint8_t txByte) {
  // Legacy single-byte ENQ poll -> immediate ACK
  if (m_txAccum.empty() && txByte == 0x05U) {
    m_rxQueue.push_back(0x06U);
    return;
  }

  if (m_txAccum.empty()) {
    if (txByte == 0x5AU) m_txAccum.push_back(txByte);
    return;
  }
  if (m_txAccum.size() == 1U && txByte != 0xA5U) {
    m_txAccum.clear();
    if (txByte == 0x5AU) m_txAccum.push_back(txByte);
    return;
  }

  m_txAccum.push_back(txByte);
  if (m_txAccum.size() >= 5U) {
    const uint16_t payLen = rdBe16(&m_txAccum[3]);
    if (payLen > 4096U) {
      m_txAccum.clear();
      return;
    }
    if (m_txAccum.size() == static_cast<size_t>(7U + payLen)) {
      const uint16_t rxCrc   = rdBe16(&m_txAccum[5U + payLen]);
      const uint16_t calcCrc = crc16CcittFalse(&m_txAccum[2], 3U + payLen);
      if (rxCrc == calcCrc) {
        handleFramedCommand(m_txAccum[2], payLen ? &m_txAccum[5] : nullptr, payLen);
      } else {
        const char *err = "CRC_ERR";
        queueFramedResponse(VTIS_RSP_ERROR, reinterpret_cast<const uint8_t *>(err), 7U);
      }
      m_txAccum.clear();
    }
  }
}

bool GunkVirtualTisEngine::popSerialRxForTech2(uint8_t &outByte) {
  if (m_rxReadPos >= m_rxQueue.size()) return false;
  outByte = m_rxQueue[m_rxReadPos++];
  if (m_rxReadPos >= m_rxQueue.size()) {
    m_rxQueue.clear();
    m_rxReadPos = 0U;
  }
  return true;
}

void GunkVirtualTisEngine::drainSerialRxForTech2(std::vector<uint8_t> &outBytes) {
  outBytes.clear();
  if (m_rxReadPos < m_rxQueue.size()) {
    outBytes.assign(m_rxQueue.begin() + static_cast<ptrdiff_t>(m_rxReadPos), m_rxQueue.end());
  }
  m_rxQueue.clear();
  m_rxReadPos = 0U;
}

void GunkVirtualTisEngine::queueFramedResponse(uint8_t rspCmd, const uint8_t *payload, uint16_t len) {
  const std::vector<uint8_t> pkt = buildFramedPacket(rspCmd, payload, len);
  m_rxQueue.insert(m_rxQueue.end(), pkt.begin(), pkt.end());
}

void GunkVirtualTisEngine::handleFramedCommand(uint8_t cmd, const uint8_t *payload, uint16_t len) {
  if (cmd == VTIS_CMD_PING) {
    static constexpr char kReady[] = "GUNK_VTIS_READY";
    queueFramedResponse(VTIS_RSP_PING, reinterpret_cast<const uint8_t *>(kReady), sizeof(kReady) - 1U);
    return;
  }

  if (cmd == VTIS_CMD_SAS_GRANT) {
    uint8_t ssa714[kTech2SsaRecordBytes];
    std::memset(ssa714, 0xFF, sizeof(ssa714));
    const char *vinPtr = m_lastVin[0] ? m_lastVin : nullptr;
    char reqVin[18]{};
    if (payload && len >= kTech2SsaRecordBytes) {
      std::memcpy(ssa714, payload, kTech2SsaRecordBytes);
    } else {
      if (m_cowCard && m_cowCard->isOpen()) {
        (void)m_cowCard->readBytes(kTech2SsaOffset, ssa714, sizeof(ssa714));
      }
      if (payload && len >= 17U) {
        std::memcpy(reqVin, payload, 17U);
        reqVin[17] = '\0';
        if (isValidVin17Chars(reqVin)) vinPtr = reqVin;
      }
    }

    SasGrantSummary sum{};
    if (!authorizeOfflineSsa714(ssa714, vinPtr, m_keySolver, m_vinLookup, true, sum)) {
      queueFramedResponse(VTIS_RSP_ERROR, reinterpret_cast<const uint8_t *>(sum.detail.data()),
                          static_cast<uint16_t>(sum.detail.size()));
      return;
    }
    if (m_cowCard && m_cowCard->isOpen()) {
      (void)m_cowCard->writeBytes(kTech2SsaOffset, ssa714, sizeof(ssa714));
      (void)m_cowCard->saveCowOverlay(nullptr);
    }
    queueFramedResponse(VTIS_RSP_SAS_GRANT, ssa714, kTech2SsaRecordBytes);
    return;
  }

  if (cmd == VTIS_CMD_SPS_REQ_INFO) {
    char tag[16] = "03_CIM";
    if (payload && len > 0U) {
      const size_t n = std::min<size_t>(len, sizeof(tag) - 1U);
      std::memcpy(tag, payload, n);
      tag[n] = '\0';
    }
    const SpsTargetDef *t = findSaab93SpsTarget(tag, 0U, 0x245U);
    if (!t || !m_isotp) {
      const char *err = "NO_TARGET_OR_ISOTP";
      queueFramedResponse(VTIS_RSP_ERROR, reinterpret_cast<const uint8_t *>(err),
                          static_cast<uint16_t>(std::strlen(err)));
      return;
    }
    LiveEcuSpsInfo info{};
    const bool ok = gatherLiveEcuSpsInfo(*t, m_isotp, info);
    if (ok && isValidVin17Chars(info.vin)) {
      (void)onLiveVehicleVinObserved(info.vin, info.ign_key_on, nullptr);
    }
    CrossFlashVerdict shield{};
    if (std::strcmp(t->tag, "03_CIM") == 0) {
      shield = evaluateCimCrossFlashShield(info);
    } else {
      shield = evaluateIbusModuleCrossFlashShield(t->tag, info.sw_pn, info);
    }

    // Payload: [u8 allowed, u16 year_be, u32 hw_be, u32 sw_be, u32 target_pn_be, char vin[17], reason...]
    std::vector<uint8_t> out(1U + 2U + 12U + 17U + shield.reason.size());
    out[0] = shield.allowed ? 1U : 0U;
    wrBe16(&out[1], info.model_year);
    wrBe32(&out[3], info.hw_pn);
    wrBe32(&out[7], info.sw_pn);
    wrBe32(&out[11], shield.target_pn);
    std::memcpy(&out[15], info.vin, 17U);
    if (!shield.reason.empty()) {
      std::memcpy(&out[32], shield.reason.data(), shield.reason.size());
    }
    queueFramedResponse(VTIS_RSP_SPS_REQ_INFO, out.data(), static_cast<uint16_t>(out.size()));
    return;
  }

  if (cmd == VTIS_CMD_SPS_PROGRAM_ECU) {
    // Payload: [u8 mode (1=STOCK, 2=ENHANCED), u8 benchOverride, char tag...]
    GunkSpsCalMode mode = GunkSpsCalMode::FACTORY_STOCK;
    bool benchOverride  = false;
    char tag[16]        = "03_CIM";
    if (payload && len >= 1U) {
      mode = (payload[0] == 2U) ? GunkSpsCalMode::GUNK_ENHANCED : GunkSpsCalMode::FACTORY_STOCK;
    }
    if (payload && len >= 2U) {
      benchOverride = (payload[1] != 0U);
    }
    if (payload && len > 2U) {
      const size_t n = std::min<size_t>(len - 2U, sizeof(tag) - 1U);
      std::memcpy(tag, payload + 2U, n);
      tag[n] = '\0';
    }

    ResolvedSpsCalibration cal{};
    if (!m_calResolver || !m_calResolver(tag, mode, cal)) {
      const std::string err = cal.error.empty() ? "Calibration resolver unavailable." : cal.error;
      queueFramedResponse(VTIS_RSP_ERROR, reinterpret_cast<const uint8_t *>(err.data()),
                          static_cast<uint16_t>(err.size()));
      return;
    }

    SpsProgramResult pr{};
    if (std::strcmp(tag, "03_CIM") == 0) {
      pr = executeOfflineSpsCimProgram(
          m_isotp, m_sleep, m_saveBackup, m_blkxExec, m_pauseVm, m_sweepUCodes,
          cal, benchOverride, 10700U, nullptr, m_keySolver);
    } else {
      const SpsTargetDef *t = findSaab93SpsTarget(tag, 1U, 0U);
      if (!t) {
        const char *err = "UNKNOWN_SPS_TARGET";
        queueFramedResponse(VTIS_RSP_ERROR, reinterpret_cast<const uint8_t *>(err),
                            static_cast<uint16_t>(std::strlen(err)));
        return;
      }
      const uint16_t chunkB = (std::strcmp(tag, "16_ACC") == 0 || std::strcmp(tag, "08_MIU") == 0) ? 512U : 240U;
      const uint16_t altAlg = (std::strcmp(tag, "04_UEC") == 0) ? 0x034FU
                            : ((std::strcmp(tag, "05_REC") == 0) ? 0x0349U : 0U);
      const bool postAe     = (std::strcmp(tag, "04_UEC") == 0 || std::strcmp(tag, "05_REC") == 0);
      pr = executeOfflineSpsIbusGbfProgram(
          *t, m_isotp, m_blkxExec, m_pauseVm, m_sweepUCodes,
          cal, chunkB, altAlg, postAe, benchOverride, 10700U, nullptr);
    }

    std::vector<uint8_t> out(2U + pr.message.size());
    out[0] = pr.ok ? 1U : 0U;
    out[1] = pr.blocked_guard ? 1U : 0U;
    if (!pr.message.empty()) {
      std::memcpy(&out[2], pr.message.data(), pr.message.size());
    }
    queueFramedResponse(VTIS_RSP_SPS_PROGRAM_ECU, out.data(), static_cast<uint16_t>(out.size()));
    return;
  }

  const char *unknown = "UNKNOWN_VTIS_CMD";
  queueFramedResponse(VTIS_RSP_ERROR, reinterpret_cast<const uint8_t *>(unknown),
                      static_cast<uint16_t>(std::strlen(unknown)));
}

// ============================================================================
// 6. v3.0.0 Mechanic Language, Non-CIM GBF BLKX Builder, MIU Guard & Forensic SRS
// ============================================================================
std::string formatMechanicModuleTitle(const char *tag, bool techHexView) {
  if (!tag || !tag[0]) return "Vehicle Module";
  struct ModNameRow { const char *tag; const char *plain; const char *hexSuffix; };
  static const ModNameRow kRows[] = {
    { "03_CIM", "Steering Lock & Keys (CIM)",   " [P-Bus 0x245]" },
    { "04_UEC", "Front Fusebox & Lights (UEC)", " [I-Bus 0x24F]" },
    { "05_REC", "Rear Fusebox & Lights (REC)",  " [I-Bus 0x249]" },
    { "16_ACC", "Climate & Heated Seats (ACC)", " [I-Bus 0x245]" },
    { "06_BCM", "Body & Locks (BCM)",           " [I-Bus 0x242]" },
    { "09_BCM", "Body & Locks (BCM)",           " [I-Bus 0x242]" },
    { "08_MIU", "Gauge Cluster (MIU)",          " [I-Bus 0x246]" },
    { "11_MIU", "Gauge Cluster (MIU)",          " [I-Bus 0x246]" },
    { "17_DDM", "Driver Door Control (DDM)",    " [I-Bus 0x243]" },
    { "18_PDM", "Passenger Door Control (PDM)", " [I-Bus 0x248]" },
    { "DOORS",  "Driver & Passenger Doors",     " [I-Bus 0x243/0x248]" },
    { "01_ECM", "Engine Computer (ECM)",        " [P-Bus 0x7E0]" },
    { "02_TCM", "Transmission (TCM)",           " [P-Bus 0x7E1]" },
    { "06_ESP", "Traction & Brakes (ESP)",      " [P-Bus 0x243]" },
    { "09_ESP", "Traction & Brakes (ESP)",      " [P-Bus 0x243]" },
    { "12_SDM", "Airbag & Seatbelt SRS",        " [I-Bus 0x250]" },
    { "10_ICM", "Radio & Display (ICM)",        " [I-Bus 0x247]" },
  };
  for (const auto &r : kRows) {
    if (std::strcmp(tag, r.tag) == 0) {
      return techHexView ? (std::string(r.plain) + r.hexSuffix) : std::string(r.plain);
    }
  }
  return std::string(tag);
}

bool parseGmRegTableGbf(const uint8_t *gbf, size_t gbfLen, ParsedGmRegTableGbf &outParsed) {
  outParsed = {};
  if (!gbf || gbfLen < 20U) {
    outParsed.error = "GBF buffer is shorter than 20-byte minimum header.";
    return false;
  }
  const uint8_t nReg = gbf[11];
  if (nReg == 0U || nReg > 32U) {
    outParsed.error = "Invalid GM_GBF_REG_TABLE region count.";
    return false;
  }
  const uint32_t hdrLen = 12UL + static_cast<uint32_t>(nReg) * 8UL;
  if (gbfLen <= hdrLen) {
    outParsed.error = "GBF buffer truncated inside region table header.";
    return false;
  }
  uint32_t sumLen = 0UL;
  outParsed.regions.reserve(nReg);
  for (uint8_t r = 0U; r < nReg; ++r) {
    GmRegTableRegion reg{};
    reg.addr = rdBe32(&gbf[12U + r * 8U]);
    reg.len  = rdBe32(&gbf[16U + r * 8U]);
    if (reg.len == 0UL || reg.len > (gbfLen - hdrLen)) {
      outParsed.error = "Invalid zero or oversized region length in GBF table.";
      return false;
    }
    sumLen += reg.len;
    outParsed.regions.push_back(reg);
  }
  const uint32_t payLen = static_cast<uint32_t>(gbfLen) - hdrLen;
  // GM v0x21 GBF files pad each region to 256B/512B flash blocks (e.g. 17-region 12784999AA IPC has 2,103 B pad).
  const uint32_t maxPad = std::max<uint32_t>(2048UL, static_cast<uint32_t>(nReg) * 512UL);
  if (sumLen == 0UL || sumLen > payLen || (payLen - sumLen) > maxPad) {
    outParsed.error = "GBF region table sum is outside valid GM block-padded payload bounds.";
    return false;
  }
  outParsed.valid          = true;
  outParsed.n_reg          = nReg;
  outParsed.hdr_len        = hdrLen;
  outParsed.payload_len    = payLen;
  outParsed.total_unpadded = sumLen;
  return true;
}

bool isAllowedMiuWriteDid3B(uint8_t did) {
  // Hard-block odometer / mileage / VIN / immobilizer DIDs on 08_MIU (0x246)
  if (did == 0x4AU || did == 0x90U || did == 0x91U || did == 0xE0U || did == 0xE1U || did == 0xFEU) {
    return false;
  }
  return true;
}

bool verifyMiuOdometerWriteProtection(const ParsedGmRegTableGbf &parsed, std::string *outErr) {
  if (!parsed.valid) {
    if (outErr) *outErr = "Invalid MIU GBF region table.";
    return false;
  }
  for (const auto &reg : parsed.regions) {
    const uint64_t start = reg.addr;
    const uint64_t end   = static_cast<uint64_t>(reg.addr) + reg.len;
    // MC9S12DG128 / DG256 MIU internal registers, RAM, and 2 KB/4 KB odometer/immobilizer EEPROM
    // sit at 0x000000..0x003FFF, while primary HCS12 bootloaders sit at 0x00F000..0x00FFFF and 0x3FF000..0x3FFFFF.
    // Valid MIU application flash regions live at unbanked 0x004000..0x007FFF, 0x00C000..0x00EFFF,
    // and banked PPAGE 0x308000..0x3FEFFF.
    const bool hitsOdoEeprom  = (start < 0x004000ULL);
    const bool hitsUnbankBoot = (start < 0x010000ULL && end > 0x00F000ULL);
    const bool hitsBankBoot   = (end > 0x3FF000ULL);
    if (hitsOdoEeprom || hitsUnbankBoot || hitsBankBoot) {
      if (outErr) {
        *outErr = "BLOCKED: Gauge Cluster (MIU) odometer EEPROM & boot regions are write-protected.";
      }
      return false;
    }
  }
  return true;
}

CrossFlashVerdict evaluateIbusModuleCrossFlashShield(const char *targetTag,
                                                     uint32_t expectedAppPn,
                                                     const LiveEcuSpsInfo &liveInfo) {
  CrossFlashVerdict v{};
  v.target_pn = expectedAppPn;
  if (!targetTag || !targetTag[0]) {
    v.reason = "Missing target module identifier.";
    return v;
  }
  if (std::strcmp(targetTag, "03_CIM") == 0) {
    return evaluateCimCrossFlashShield(liveInfo);
  }
  if (!liveInfo.online) {
    v.reason = formatMechanicModuleTitle(targetTag, false) + " did not respond — check ignition key is ON.";
    return v;
  }

  struct KnownIbusFamily {
    const char *tag;
    uint32_t    allowedPns[14];
  };
  static const KnownIbusFamily kFamilies[] = {
    { "04_UEC", { 12783250UL, 12798092UL, 12762247UL, 12771438UL, 12799145UL, 12767113UL, 12779522UL, 12805397UL, 0 } },
    { "05_REC", { 12772126UL, 12802267UL, 12762250UL, 12758450UL, 12781982UL, 12764433UL, 12771439UL, 0 } },
    { "16_ACC", { 12758248UL, 12772896UL, 12765900UL, 12794630UL, 12765115UL, 12780212UL, 12780213UL, 12804462UL, 12824610UL, 0 } },
    { "06_BCM", { 12779986UL, 12779987UL, 12798235UL, 12769702UL, 12759876UL, 12771036UL, 12771037UL, 12784122UL, 12803121UL, 12773077UL, 12843165UL, 0 } },
    { "08_MIU", { 12763132UL, 12759341UL, 12784999UL, 12806076UL, 12758905UL, 12769508UL, 12778290UL, 12802590UL, 12824523UL, 12776888UL, 0 } },
    { "17_DDM", { 12805707UL, 12798800UL, 12777211UL, 12757913UL, 12765421UL, 12798490UL, 12773082UL, 12823895UL, 0 } },
    { "18_PDM", { 12758528UL, 12798800UL, 12777212UL, 12757914UL, 12765422UL, 12798490UL, 12773083UL, 12823895UL, 0 } },
  };

  auto isBls9460RecPn = [](uint32_t p) { return p == 12764433UL; };
  auto isFaceliftAccPn = [](uint32_t p) {
    return p == 12772896UL || p == 12765900UL || p == 12780213UL || p == 12824610UL;
  };
  auto isPreFaceliftAccPn = [](uint32_t p) {
    return p == 12758248UL || p == 12794630UL || p == 12765115UL;
  };
  auto isFaceliftMiuPn = [](uint32_t p) {
    return p == 12784999UL || p == 12806076UL || p == 12778290UL || p == 12802590UL ||
           p == 12824523UL || p == 12776888UL;
  };
  auto isBls9460MiuPn = [](uint32_t p) { return p == 12824523UL || p == 12776888UL; };
  auto isPreFaceliftMiuPn = [](uint32_t p) {
    return p == 12763132UL || p == 12759341UL || p == 12758905UL || p == 12769508UL;
  };

  const uint32_t livePns[4] = { liveInfo.hw_pn, liveInfo.sw_pn, liveInfo.cal_pn, liveInfo.base_pn };
  bool anyNonZero = false;
  for (uint32_t p : livePns) if (p != 0UL) anyNonZero = true;

  for (const auto &fam : kFamilies) {
    if (std::strcmp(targetTag, fam.tag) == 0) {
      if (!anyNonZero) {
        v.reason = "BLOCKED: Could not verify live hardware part number before flashing.";
        return v;
      }
      // First enforce strict cross-era / cross-platform isolation across ALL live PNs
      for (uint32_t lp : livePns) {
        if (lp == 0UL) continue;
        if (std::strcmp(targetTag, "05_REC") == 0 && (isBls9460RecPn(expectedAppPn) != isBls9460RecPn(lp)) &&
            (isBls9460RecPn(expectedAppPn) || isBls9460RecPn(lp))) {
          v.reason = "BLOCKED: 9440 and 9460 Rear Fusebox calibrations cannot be cross-flashed.";
          return v;
        }
        if (std::strcmp(targetTag, "16_ACC") == 0) {
          if (isPreFaceliftAccPn(expectedAppPn) && isFaceliftAccPn(lp)) {
            v.reason = "BLOCKED: 2007+ 3-Knob Climate Unit cannot be cross-flashed with 2003-2006 button-panel software.";
            return v;
          }
          if (isFaceliftAccPn(expectedAppPn) && isPreFaceliftAccPn(lp)) {
            v.reason = "BLOCKED: 2003-2006 Climate Unit cannot be cross-flashed with 2007+ 3-knob software.";
            return v;
          }
        }
        if (std::strcmp(targetTag, "08_MIU") == 0) {
          if ((isPreFaceliftMiuPn(expectedAppPn) && isFaceliftMiuPn(lp)) ||
              (isFaceliftMiuPn(expectedAppPn) && isPreFaceliftMiuPn(lp))) {
            v.reason = "BLOCKED: 2003-2006 MIU and 2007-2011 Facelift IPC clusters cannot be cross-flashed.";
            return v;
          }
          if ((isBls9460MiuPn(expectedAppPn) != isBls9460MiuPn(lp)) &&
              (isBls9460MiuPn(expectedAppPn) || isBls9460MiuPn(lp))) {
            v.reason = "BLOCKED: 9440 and 9460 Gauge Clusters cannot be cross-flashed.";
            return v;
          }
        }
      }
      for (uint32_t lp : livePns) {
        if (lp == 0UL) continue;
        if (lp == expectedAppPn) {
          v.allowed = true;
          v.reason  = "Verified matching hardware family for " + formatMechanicModuleTitle(targetTag, false) + ".";
          return v;
        }
        for (uint32_t ap : fam.allowedPns) {
          if (ap != 0UL && lp == ap) {
            v.allowed = true;
            v.reason  = "Verified matching hardware family for " + formatMechanicModuleTitle(targetTag, false) + ".";
            return v;
          }
        }
      }
      v.reason = "BLOCKED: Incompatible hardware part number detected on " + formatMechanicModuleTitle(targetTag, false) + ".";
      return v;
    }
  }

  v.reason = "BLOCKED: Unrecognized module family for software programming.";
  return v;
}

bool buildIbusGbfGdj2Image(uint16_t txId,
                           uint16_t chunkBytes,
                           uint16_t primaryAlgo,
                           uint16_t altAlgo,
                           bool postAeF0,
                           const uint8_t *drvGbf,
                           size_t drvGbfLen,
                           const uint8_t *appGbf,
                           size_t appGbfLen,
                           bool benchOverride,
                           uint16_t minVbatMv,
                           std::vector<uint8_t> &outGdj2,
                           uint32_t &outCrc32,
                           uint8_t outSha256[32],
                           std::string *outErr) {
  outGdj2.clear();
  outCrc32 = 0U;
  std::memset(outSha256, 0, 32U);

  if (gunkdong_is_sdm_airbag_tx_id(txId)) {
    if (outErr) *outErr = "SAFETY INTERLOCK: Programming is permanently disabled on Airbag & Seatbelt SRS.";
    return false;
  }
  if (chunkBytes < 32U || chunkBytes > 1024U) {
    if (outErr) *outErr = "Invalid I-Bus GBF transfer block size.";
    return false;
  }

  ParsedGmRegTableGbf drvParsed{}, appParsed{};
  if (!parseGmRegTableGbf(drvGbf, drvGbfLen, drvParsed)) {
    if (outErr) *outErr = "Loader GBF error: " + drvParsed.error;
    return false;
  }
  if (!parseGmRegTableGbf(appGbf, appGbfLen, appParsed)) {
    if (outErr) *outErr = "Application GBF error: " + appParsed.error;
    return false;
  }
  if (txId == 0x246U && !verifyMiuOdometerWriteProtection(appParsed, outErr)) {
    return false;
  }

  const uint16_t rxId = static_cast<uint16_t>(txId + 0x400U);
  PortableGdj2Builder jb;
  jb.begin(/*bus=*/1U, txId, rxId, /*funcId=*/0x101U,
           /*tpMs=*/2000U, /*abortSettleMs=*/80U,
           static_cast<uint8_t>(GDJ_HF_RESTORE_ON_FAIL | (benchOverride ? GDJ_HF_BENCH_OVERRIDE : 0U)),
           minVbatMv, 0x00U);

  const uint32_t offDrvPay = jb.addBlob(drvGbf + drvParsed.hdr_len, drvParsed.payload_len);
  const uint32_t offAppPay = jb.addBlob(appGbf + appParsed.hdr_len, appParsed.payload_len);

  jb.opHvwu(160U, 160U);
  const uint8_t sf3E[1] = { 0x3EU };
  const uint8_t sf28[1] = { 0x28U };
  jb.opFuncSf(sf3E, 1U);
  jb.opDrain(30U);
  jb.opFuncSf(sf28, 1U);
  jb.opDrain(80U);

  // Physical $A5 01 -> 0xE5 -> physical [02 A5 03] (tolerated if module is already in boot mode)
  const uint8_t a501[2] = { 0xA5U, 0x01U };
  const uint8_t a503[2] = { 0xA5U, 0x03U };
  jb.opIsotp(GDJ_IF_ALLOW_FAIL, 0xE5U, 1500U, 3000UL, a501, 2U);
  jb.opIsotp(static_cast<uint8_t>(GDJ_IF_SEND_ONLY | GDJ_IF_ALLOW_FAIL), 0U, 100U, 100UL, a503, 2U);
  jb.opDrain(350U);

  jb.opTp(true);
  jb.opSec27(0x01U, (primaryAlgo != 0U) ? primaryAlgo : 0xFF00U, 0U, altAlgo);

  // Autonomous Commit Point: all $27 keys unlocked; C6 finishes flash on +12V even if USB/BLE drops!
  jb.opCommitPoint();

  // 1. RAM Flash Driver GBF: $34 -> Packet #1 ($36 80 0x00000000 <hdr>) -> $36 80 <wireOff> 0xFF-padded blocks
  uint8_t r34Drv[6] = { 0x34U, 0x00U, 0, 0, 0, 0 };
  wrBe32(&r34Drv[2], drvParsed.total_unpadded);
  jb.opIsotp(0U, 0x74U, 2500U, 20000UL, r34Drv, 6U);

  std::vector<uint8_t> drvHdrPdu(6U + drvParsed.hdr_len, 0U);
  drvHdrPdu[0] = 0x36U;
  drvHdrPdu[1] = 0x80U;
  wrBe32(&drvHdrPdu[2], 0UL);
  std::memcpy(&drvHdrPdu[6], drvGbf, drvParsed.hdr_len);
  jb.opIsotp(0U, 0x76U, 2500U, 12000UL, drvHdrPdu.data(), static_cast<uint16_t>(drvHdrPdu.size()));

  jb.opUpload32GbfStream(0x80U, chunkBytes, drvParsed.hdr_len, offDrvPay, drvParsed.payload_len,
                         0x76U, 3000U, 15000UL);
  jb.opDrain(250U);

  // 2. Application GBF: $34 (45s multi-0x78 erase) -> Packet #1 -> $36 80 <wireOff> 0xFF-padded blocks
  uint8_t r34App[6] = { 0x34U, 0x00U, 0, 0, 0, 0 };
  wrBe32(&r34App[2], appParsed.total_unpadded);
  jb.opIsotp(0U, 0x74U, 3000U, 45000UL, r34App, 6U);

  std::vector<uint8_t> appHdrPdu(6U + appParsed.hdr_len, 0U);
  appHdrPdu[0] = 0x36U;
  appHdrPdu[1] = 0x80U;
  wrBe32(&appHdrPdu[2], 0UL);
  std::memcpy(&appHdrPdu[6], appGbf, appParsed.hdr_len);
  jb.opIsotp(0U, 0x76U, 3000U, 15000UL, appHdrPdu.data(), static_cast<uint16_t>(appHdrPdu.size()));

  jb.opUpload32GbfStream(0x80U, chunkBytes, appParsed.hdr_len, offAppPay, appParsed.payload_len,
                         0x76U, 4500U, 18000UL);

  // 3. Stage-C $A2 == 0xE2 0x00 verification + optional NEC 78K0 $AE F0 + 33.3k $20 restore
  jb.opVerifyA2(1500U, 5000UL);
  if (postAeF0) {
    const uint8_t aeF0[2] = { 0xAEU, 0xF0U };
    jb.opIsotp(GDJ_IF_ALLOW_FAIL, 0xEEU, 1200U, 3000UL, aeF0, 2U);
  }
  jb.opRestore(60U);

  jb.finish(outGdj2);
  outCrc32 = crc32Ieee(outGdj2.data(), outGdj2.size());
  sha256Compute(outGdj2.data(), outGdj2.size(), outSha256);
  return true;
}

const SdmSquibSpec *getSaab93SdmSquibSpecs(size_t &outCount) {
  static const SdmSquibSpec kSpecs[10] = {
    { 0U, 0x0021U, 0x2501U, "Driver Wheel Airbag Stage 1",   "Check steering wheel clockspring ribbon" },
    { 1U, 0x0022U, 0x2502U, "Driver Wheel Airbag Stage 2",   "Check steering wheel clockspring ribbon" },
    { 2U, 0x0023U, 0x2503U, "Passenger Dash Airbag Stage 1", "Check glovebox top yellow airbag plug" },
    { 3U, 0x0024U, 0x2504U, "Passenger Dash Airbag Stage 2", "Check glovebox top yellow airbag plug" },
    { 4U, 0x0025U, 0x2505U, "Driver Seat Side Airbag",       "Check yellow plug under driver seat" },
    { 5U, 0x0026U, 0x2506U, "Passenger Seat Side Airbag",    "Check yellow plug under passenger seat" },
    { 6U, 0x0027U, 0x2507U, "Left Roof Curtain Airbag",      "Check left C-pillar headliner plug" },
    { 7U, 0x0028U, 0x2508U, "Right Roof Curtain Airbag",     "Check right C-pillar headliner plug" },
    { 8U, 0x0029U, 0x2509U, "Driver Seatbelt Pretensioner",  "Check yellow plug under driver seat" },
    { 9U, 0x002AU, 0x250AU, "Pass. Seatbelt Pretensioner",   "Check yellow plug under passenger seat" },
  };
  outCount = 10U;
  return kSpecs;
}

SdmLoopState classifySdmLoopRawByte(uint8_t rawByte, bool gotResponse, float &outOhms) {
  outOhms = 0.0f;
  if (!gotResponse || rawByte == 0x00U || rawByte == 0xFFU) {
    return SdmLoopState::NOT_EQUIPPED;
  }
  if (rawByte >= 0xFBU) {
    outOhms = 25.5f;
    return SdmLoopState::OPEN_CIRCUIT;
  }
  outOhms = static_cast<float>(rawByte) * 0.1f;
  if (outOhms > 4.5f) return SdmLoopState::OPEN_CIRCUIT;
  if (outOhms < 1.3f) return SdmLoopState::SHORTED_WIRE;
  if (outOhms >= 1.8f && outOhms <= 3.6f) return SdmLoopState::GOOD;
  return SdmLoopState::MARGINAL;
}

std::string formatSdmLoopValueText(SdmLoopState state, float ohms, const char *locationHint) {
  if (state == SdmLoopState::NOT_EQUIPPED) {
    return "Not Equipped";
  }
  char buf[160];
  if (state == SdmLoopState::GOOD) {
    std::snprintf(buf, sizeof(buf), "%.1f \xCE\xA9  [GOOD]", static_cast<double>(ohms));
  } else if (state == SdmLoopState::OPEN_CIRCUIT) {
    if (locationHint && locationHint[0]) {
      std::snprintf(buf, sizeof(buf), "%.1f \xCE\xA9  [OPEN \xE2\x80\x94 %s]",
                    static_cast<double>(ohms), locationHint);
    } else {
      std::snprintf(buf, sizeof(buf), "%.1f \xCE\xA9  [OPEN \xE2\x80\x94 CHECK PLUG / CLOCKSPRING]",
                    static_cast<double>(ohms));
    }
  } else if (state == SdmLoopState::SHORTED_WIRE) {
    std::snprintf(buf, sizeof(buf), "%.1f \xCE\xA9  [SHORTED WIRE]", static_cast<double>(ohms));
  } else {
    std::snprintf(buf, sizeof(buf), "%.1f \xCE\xA9  [MARGINAL PLUG]", static_cast<double>(ohms));
  }
  return std::string(buf);
}

const char *describeSaab93SdmDtcPlain(uint16_t rawDtc16, uint8_t symptomByte) {
  (void)symptomByte;
  switch (rawDtc16) {
    case 0x8012U: case 0x8013U: case 0x8016U: case 0x8017U: case 0x8022U:
      return "Driver Wheel Airbag — Check Clockspring Ribbon";
    case 0x8014U: case 0x8015U: case 0x8019U: case 0x8020U:
      return "Passenger Dash Airbag — Check Glovebox Plug";
    case 0x8026U: case 0x8028U: case 0x8057U:
      return "Driver Seat Side Airbag — Check Yellow Under-Seat Plug";
    case 0x8029U: case 0x8030U: case 0x8058U:
      return "Pass. Seat Side Airbag — Check Yellow Under-Seat Plug";
    case 0x8040U: case 0x8041U:
      return "Left Roof Curtain Airbag — Check C-Pillar Plug";
    case 0x8042U: case 0x8043U:
      return "Right Roof Curtain Airbag — Check C-Pillar Plug";
    case 0x8064U: case 0x8065U: case 0x8073U:
      return "Driver Seatbelt Pretensioner — Check Yellow Under-Seat Plug";
    case 0x8066U: case 0x8067U: case 0x8074U:
      return "Pass. Seatbelt Pretensioner — Check Yellow Under-Seat Plug";
    case 0x8051U: case 0x8052U: case 0x8053U:
      return "Crash Deployment Recorded — Replace SRS Module";
    case 0x8081U: case 0x8092U:
      return "Passenger Seat Sensor — Check Under-Seat Mat Plug";
    case 0x9000U:
      return "Airbag Module Internal Hardware Fault";
    default:
      if ((rawDtc16 & 0xFF00U) == 0xE100U || (rawDtc16 >= 0xC100U && rawDtc16 <= 0xC15FU)) {
        return "Temporary Bus Communication Loss (Low Battery / Key Cycle)";
      }
      return "Airbag / Seatbelt Circuit Fault — Check Wiring & Plugs";
  }
}

bool sendSdmClearRequestGmw3110(uint16_t sdmTxId,
                                const IsotpTransceiveFn &isotp,
                                bool &outUsed04,
                                bool &outUsed14) {
  outUsed04 = false;
  outUsed14 = false;
  if (!isotp || !gunkdong_is_sdm_airbag_tx_id(sdmTxId)) return false;

  const uint16_t sdmRxId = static_cast<uint16_t>(sdmTxId + 0x400U);
  std::vector<uint8_t> rx;
  uint8_t nrc = 0U;

  // 1. Primary GMLAN GMW3110 ClearDiagnosticInformation = Service $04 ([04] -> 0x44)
  const uint8_t req04[1] = { 0x04U };
  static_assert(gunkdong_is_safe_sdm_sid(0x04U), "$04 must pass SDM interlock");
  if (isotp(1U, sdmTxId, sdmRxId, req04, 1U, rx, &nrc, 900U) && !rx.empty() && rx[0] == 0x44U) {
    outUsed04 = true;
    return true;
  }

  const uint8_t effNrc = (rx.size() >= 3U && rx[0] == 0x7FU && rx[1] == 0x04U) ? rx[2] : nrc;
  // 2. Fall back to $14 ONLY if module explicitly replies 7F 04 11 (serviceNotSupported)
  if (effNrc == 0x11U) {
    static_assert(gunkdong_is_safe_sdm_sid(0x14U), "$14 must pass SDM interlock");
    const uint8_t req14a[3] = { 0x14U, 0xFFU, 0x00U };
    if (isotp(1U, sdmTxId, sdmRxId, req14a, 3U, rx, &nrc, 900U) && !rx.empty() && rx[0] == 0x54U) {
      outUsed14 = true;
      return true;
    }
    const uint8_t req14b[4] = { 0x14U, 0xFFU, 0xFFU, 0xFFU };
    if (isotp(1U, sdmTxId, sdmRxId, req14b, 4U, rx, &nrc, 900U) && !rx.empty() && rx[0] == 0x54U) {
      outUsed14 = true;
      return true;
    }
    const uint8_t req14c[1] = { 0x14U };
    if (isotp(1U, sdmTxId, sdmRxId, req14c, 1U, rx, &nrc, 900U) && !rx.empty() && rx[0] == 0x54U) {
      outUsed14 = true;
      return true;
    }
  }
  return false;
}

// ============================================================================
// 7. v3.0 Carbon Master: Live-Car Gate, Sub-250ms Fast Scan & DID 0xF8 Auto-Sync,
//    Multi-Year 2003-2011 9440 + 9460 Calibrations, CIM Crank, Cluster Info HUD & Key Wizards
// ============================================================================

namespace {

bool unlockGmlan27WithDelay37(uint8_t bus,
                              uint16_t txId,
                              uint16_t rxId,
                              uint16_t primaryAlgo,
                              uint16_t altAlgo,
                              const IsotpTransceiveFn &isotp,
                              const SeedKeySolverFn &keySolver,
                              const SleepMsFn &sleepFn,
                              std::string *outErr) {
  if (!isotp) {
    if (outErr) *outErr = kLiveCarGateBlockMsg;
    return false;
  }
  if (!keySolver) {
    if (outErr) *outErr = "Security Access tables not loaded — open Settings -> Security Access first.";
    return false;
  }
  if (gunkdong_is_sdm_airbag_tx_id(txId)) {
    if (outErr) *outErr = "SAFETY INTERLOCK: Security unlock is disabled on Airbag & Seatbelt SRS.";
    return false;
  }

  const uint8_t reqSeed[2] = { 0x27U, 0x01U };
  for (int r37 = 0; r37 < 4; ++r37) {
    std::vector<uint8_t> sRx;
    uint8_t nrc = 0U;
    const bool ok = isotp(bus, txId, rxId, reqSeed, 2U, sRx, &nrc, 900U);
    const bool isSeedNrc37 = (nrc == 0x37U) ||
                             (sRx.size() >= 3U && sRx[0] == 0x7FU && sRx[2] == 0x37U);
    if (isSeedNrc37) {
      for (int w = 0; w < 5; ++w) {
        if (sleepFn) sleepFn(2100U);
        const uint8_t tp = 0x3EU;
        std::vector<uint8_t> dRx;
        uint8_t dNrc = 0U;
        (void)isotp(bus, txId, rxId, &tp, 1U, dRx, &dNrc, 150U);
      }
      continue;
    }
    if (!ok || sRx.size() < 4U || sRx[0] != 0x67U || sRx[1] != 0x01U) {
      if (outErr) *outErr = "Module rejected Security Access seed request — verify ignition key is ON.";
      return false;
    }
    const uint16_t seed = rdBe16(&sRx[2]);
    if (seed == 0x0000U) {
      return true;
    }
    uint16_t key = 0U;
    bool solved = keySolver(primaryAlgo, seed, key) && (key != 0x0000U);
    if (!solved && altAlgo != 0U && altAlgo != primaryAlgo) {
      solved = keySolver(altAlgo, seed, key) && (key != 0x0000U);
    }
    if (!solved || key == 0x0000U) {
      if (outErr) *outErr = "Security Access tables not loaded — aborted before sending key.";
      return false;
    }
    if (sleepFn) sleepFn(12U);
    const uint8_t reqKey[4] = {
      0x27U, 0x02U,
      static_cast<uint8_t>((key >> 8U) & 0xFFU),
      static_cast<uint8_t>(key & 0xFFU)
    };
    std::vector<uint8_t> kRx;
    uint8_t kNrc = 0U;
    if (isotp(bus, txId, rxId, reqKey, 4U, kRx, &kNrc, 900U) && kRx.size() >= 2U && kRx[0] == 0x67U) {
      return true;
    }
    if (kNrc == 0x37U || (kRx.size() >= 3U && kRx[0] == 0x7FU && kRx[2] == 0x37U)) {
      for (int w = 0; w < 5; ++w) {
        if (sleepFn) sleepFn(2100U);
        const uint8_t tp = 0x3EU;
        std::vector<uint8_t> dRx;
        uint8_t dNrc = 0U;
        (void)isotp(bus, txId, rxId, &tp, 1U, dRx, &dNrc, 150U);
      }
      continue;
    }
    if (outErr) *outErr = "Security Access key rejected by module.";
    return false;
  }
  if (outErr) *outErr = "Security Wait Timer did not clear — keep key ON for 15 seconds and retry.";
  return false;
}

void decodeVinEngineAndBody(const char *vin17, uint8_t platformCode, char outEng[24], char outBody[24]) {
  std::strcpy(outEng, "Turbo");
  std::strcpy(outBody, "Sport Sedan");
  if (!isValidVin17Chars(vin17)) return;

  if (platformCode == 2U) {
    std::strcpy(outBody, "9460");
  } else {
    const char b5 = static_cast<char>((vin17[5] >= 'a' && vin17[5] <= 'z') ? (vin17[5] - 'a' + 'A') : vin17[5]);
    if (b5 == '4')      std::strcpy(outBody, "Sport Sedan");
    else if (b5 == '5') std::strcpy(outBody, "SportCombi Wagon");
    else if (b5 == '6') std::strcpy(outBody, "Convertible");
  }

  const char e7 = static_cast<char>((vin17[7] >= 'a' && vin17[7] <= 'z') ? (vin17[7] - 'a' + 'A') : vin17[7]);
  switch (e7) {
    case 'F': std::strcpy(outEng, "1.8t B207E"); break;
    case 'S': std::strcpy(outEng, "2.0t B207L"); break;
    case 'Y': std::strcpy(outEng, "2.0T B207R"); break;
    case 'U': case 'R': case 'P': std::strcpy(outEng, "2.8T V6 B284"); break;
    case 'W': case 'V': std::strcpy(outEng, "1.9 TiD / TTiD"); break;
    case 'B': std::strcpy(outEng, "1.8i Z18XE"); break;
    default:  std::strcpy(outEng, "2.0T Turbo"); break;
  }
}

bool probeCimKeyAndIgnLive(const IsotpTransceiveFn &isotp, bool &outIgnOn, bool &outKeyMarried, bool *outAnsweredAny = nullptr) {
  outIgnOn      = false;
  outKeyMarried = false;
  if (outAnsweredAny) *outAnsweredAny = false;
  if (!isotp) return false;

  bool anyAns = false;
  std::vector<uint8_t> rx;
  uint8_t nrc = 0U;

  const uint8_t q45[2] = { 0x1AU, 0x45U };
  if (isotp(0U, 0x245U, 0x645U, q45, 2U, rx, &nrc, 450U) && rx.size() >= 3U && rx[0] == 0x5AU && rx[1] == 0x45U) {
    anyAns = true;
    for (size_t i = 2U; i < rx.size(); ++i) {
      if (rx[i] != 0x00U) {
        outIgnOn      = true;
        outKeyMarried = true;
        break;
      }
    }
  }

  const uint8_t q10[2] = { 0x1AU, 0x10U };
  if (isotp(0U, 0x245U, 0x645U, q10, 2U, rx, &nrc, 450U) && rx.size() >= 3U && rx[0] == 0x5AU && rx[1] == 0x10U) {
    anyAns = true;
    if ((rx[2] & 0x01U) != 0U || (rx.size() >= 4U && (rx[3] & 0x0FU) != 0U)) {
      outIgnOn = true;
    }
  }

  const uint8_t qFb[2] = { 0x1AU, gd_studio::kGunkCimCtrlDid };
  if (isotp(0U, 0x245U, 0x645U, qFb, 2U, rx, &nrc, 350U) &&
      rx.size() >= (2U + sizeof(gd_studio::GunkCimControlStatus)) && rx[0] == 0x5AU) {
    anyAns = true;
    gd_studio::GunkCimControlStatus st{};
    std::memcpy(&st, &rx[2], sizeof(st));
    if ((st.statusFlags & gd_studio::kCimCtrlStatusKeyInOn) != 0U)    outIgnOn = true;
    if ((st.statusFlags & gd_studio::kCimCtrlStatusKeyMarried) != 0U) outKeyMarried = true;
  }

  if (outAnsweredAny) *outAnsweredAny = anyAns;
  return anyAns;
}

} // namespace

LiveVehicleGateVerdict evaluateLiveVehicleReady(const LiveVehicleGateReq &req,
                                                const LiveVehicleGateState &state,
                                                const IsotpTransceiveFn &isotp) {
  LiveVehicleGateVerdict v{};
  v.measured_mv = state.live_vbat_mv;

  // (a) Active USB or BLE dongle link
  if (!state.link_active || !isotp) {
    v.ui_message = kLiveCarGateBlockMsg;
    return v;
  }

  // (b) Live OBD VBAT >= 10,500 mV (or >= 10,700 mV for flash) — 0 mV on desk HARD BLOCKS!
  const uint16_t minMv = (req.custom_min_mv != 0U)
                             ? req.custom_min_mv
                             : (req.is_flash_op ? 10700U : 10500U);
  if (state.live_vbat_mv < 6000U) {
    v.ui_message = kLiveCarGateBlockMsg;
    return v;
  }
  if (state.live_vbat_mv < minMv) {
    char buf[140];
    std::snprintf(buf, sizeof(buf),
                  "LOW VEHICLE BATTERY (%.2f V < %.2f V) — CONNECT CHARGER & KEEP KEY ON",
                  static_cast<double>(state.live_vbat_mv) / 1000.0,
                  static_cast<double>(minMv) / 1000.0);
    v.ui_message = buf;
    return v;
  }

  // Moving vehicle safety guard
  if (state.live_speed_kph10 > 0U) {
    v.ui_message = "VEHICLE MUST BE PARKED (0 KM/H) BEFORE RUNNING THIS OPERATION";
    return v;
  }

  // (d) Active READ CAR vehicle profile loaded
  if (req.require_car_read && (!state.car_profile_loaded || !isValidVin17Chars(state.profile_vin))) {
    v.ui_message = std::string(kLiveCarGateBlockMsg) + " — RUN READ CAR FIRST";
    return v;
  }

  // (c) Live CAN response ($1A / $3E) from the target ECU right now!
  const uint16_t rxId = (req.target_rx_id != 0U)
                            ? req.target_rx_id
                            : static_cast<uint16_t>(req.target_tx_id + ((req.target_tx_id >= 0x7E0U) ? 8U : 0x400U));
  std::vector<uint8_t> rx;
  uint8_t nrc = 0U;
  bool ecuAlive = false;

  const uint8_t q1aCb[2] = {
    0x1AU,
    static_cast<uint8_t>(gunkdong_is_sdm_airbag_tx_id(req.target_tx_id) ? 0xB0U : 0xCBU)
  };
  if (isotp(req.target_bus, req.target_tx_id, rxId, q1aCb, 2U, rx, &nrc, 550U) &&
      !rx.empty() && rx[0] == 0x5AU) {
    ecuAlive = true;
  }
  if (!ecuAlive) {
    const uint8_t q1a90[2] = { 0x1AU, 0x90U };
    if (isotp(req.target_bus, req.target_tx_id, rxId, q1a90, 2U, rx, &nrc, 550U) &&
        !rx.empty() && rx[0] == 0x5AU) {
      ecuAlive = true;
    }
  }
  if (!ecuAlive) {
    const uint8_t q3e[1] = { 0x3EU };
    if (isotp(req.target_bus, req.target_tx_id, rxId, q3e, 1U, rx, &nrc, 450U) &&
        !rx.empty() && rx[0] == 0x7EU) {
      ecuAlive = true;
    }
  }

  v.ecu_responded = ecuAlive;
  if (!ecuAlive) {
    v.ui_message = kLiveCarGateBlockMsg;
    return v;
  }

  if (req.require_ign_on) {
    bool ignLive = false;
    bool keyMar  = false;
    bool cimAns  = false;
    if (probeCimKeyAndIgnLive(isotp, ignLive, keyMar, &cimAns) && cimAns) {
      v.ign_verified = ignLive;
    } else {
      v.ign_verified = state.ign_on_hint;
    }
    if (!v.ign_verified) {
      v.ui_message = kLiveCarGateBlockMsg;
      return v;
    }
  } else {
    v.ign_verified = true;
  }

  v.ok         = true;
  v.ui_message = "LIVE VEHICLE CONNECTED & READY";
  return v;
}

uint8_t classifyVehiclePlatformFromVin(const char *vin17) {
  if (!isValidVin17Chars(vin17)) return 0U;
  char p[5]{};
  for (int i = 0; i < 4; ++i) {
    char c = vin17[i];
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    p[i] = c;
  }
  if (std::strncmp(p, "YS3F", 4) == 0) return 1U; // 9440 Saab 9-3NG (2003-2014)
  if (std::strncmp(p, "YSCB", 4) == 0 || std::strncmp(p, "YSC", 3) == 0 ||
      std::strncmp(p, "1G6B", 4) == 0) {
    return 2U; // 9460 Cadillac BLS (Trollhattan-built Epsilon platform)
  }
  if (std::strncmp(p, "YS3", 3) == 0) return 1U;
  return 0U;
}

uint8_t classifyCimHardwareEra(const LiveEcuSpsInfo &info, uint32_t *outCanonicalTargetPn) {
  if (outCanonicalTargetPn) *outCanonicalTargetPn = 0UL;
  const uint32_t pns[4] = { info.cal_pn, info.sw_pn, info.hw_pn, info.base_pn };

  // 1. Check explicit Era C (2010-2011 9440 & late 9460 BLS: 12821667BA) FIRST
  for (uint32_t p : pns) {
    if (p == 12821667UL || p == 12778248UL || p == 12780542UL || p == 12824520UL) {
      if (outCanonicalTargetPn) *outCanonicalTargetPn = 12821667UL;
      return 3U;
    }
  }

  // 2. Check Era A (2003-2005 9440: 12805099AD / 12804200AA / 12805566AB)
  for (uint32_t p : pns) {
    if (p == 12804200UL) {
      if (outCanonicalTargetPn) *outCanonicalTargetPn = 12804200UL;
      return 1U;
    }
    if (p == 12805566UL || p == 12805568UL || p == 12805569UL) {
      if (outCanonicalTargetPn) *outCanonicalTargetPn = 12805566UL;
      return 1U;
    }
    if (p == 12805099UL || p == 12787851UL || p == 12787852UL ||
        p == 12802313UL || p == 12802314UL || p == 12786575UL ||
        p == 12800625UL || p == 12801147UL || p == 12800471UL ||
        p == 12801016UL || p == 12800185UL || p == 12805154UL) {
      if (outCanonicalTargetPn) {
        *outCanonicalTargetPn = (info.model_year == 2005U) ? 12805566UL : 12805099UL;
      }
      return 1U;
    }
  }
  if (info.model_year >= 2003U && info.model_year <= 2005U) {
    if (outCanonicalTargetPn) {
      *outCanonicalTargetPn = (info.model_year == 2005U) ? 12805566UL : 12805099UL;
    }
    return 1U;
  }

  // 3. Check Era B (2006-2009 9440 & early 9460 BLS: 12842079AA)
  static constexpr uint32_t kEraBPns[] = {
    12842079UL, 12803037UL, 12803038UL, 12760544UL, 12761344UL,
    12771797UL, 12777264UL, 12761345UL, 12756474UL, 12769923UL,
    12771229UL, 12772782UL, 12778246UL, 12780541UL, 12785505UL,
    12802463UL, 12805012UL, 12847563UL, 12789509UL
  };
  for (uint32_t p : pns) {
    if (p == 0UL) continue;
    for (uint32_t b : kEraBPns) {
      if (p == b) {
        if (info.model_year >= 2010U && info.sw_pn != 12842079UL && info.cal_pn != 12842079UL) {
          if (outCanonicalTargetPn) *outCanonicalTargetPn = 12821667UL;
          return 3U;
        }
        if (outCanonicalTargetPn) *outCanonicalTargetPn = 12842079UL;
        return 2U;
      }
    }
  }

  return 0U;
}

CrossFlashVerdict evaluateMultiYearCimCrossFlashShield(const LiveEcuSpsInfo &info, uint32_t targetCalPn) {
  if (targetCalPn == 12842079UL) {
    return evaluateCimCrossFlashShield(info);
  }

  CrossFlashVerdict v{};
  v.target_pn = targetCalPn;
  if (!info.online) {
    v.reason = "Steering Lock & Keys (CIM) did not respond — verify ignition key is ON.";
    return v;
  }

  uint8_t targetEra = 0U;
  if (targetCalPn == 12805099UL || targetCalPn == 12804200UL || targetCalPn == 12805566UL) {
    targetEra = 1U;
  } else if (targetCalPn == 12821667UL) {
    targetEra = 3U;
  } else {
    v.reason = "CROSS-FLASH SHIELD BLOCKED: Unsupported target CIM calibration family.";
    return v;
  }

  uint32_t canonicalPn = 0UL;
  const uint8_t liveEra = classifyCimHardwareEra(info, &canonicalPn);
  if (liveEra == 0U) {
    v.reason = "CROSS-FLASH SHIELD BLOCKED: Unrecognized live CIM hardware/software part number.";
    return v;
  }
  if (liveEra != targetEra) {
    char buf[180];
    std::snprintf(buf, sizeof(buf),
                  "CROSS-FLASH SHIELD BLOCKED: Era-%u CIM cannot be cross-flashed with Era-%u calibration %lu.",
                  static_cast<unsigned>(liveEra),
                  static_cast<unsigned>(targetEra),
                  static_cast<unsigned long>(targetCalPn));
    v.reason = buf;
    return v;
  }

  // Within Era A (2003-2005), prevent mixing 12804200AA vs 12805099AD vs 12805566AB when live SW/Cal is explicit
  if (targetEra == 1U) {
    const uint32_t explicitCal = (info.cal_pn == 12805099UL || info.cal_pn == 12804200UL || info.cal_pn == 12805566UL)
                                     ? info.cal_pn
                                     : ((info.sw_pn == 12805099UL || info.sw_pn == 12804200UL || info.sw_pn == 12805566UL)
                                            ? info.sw_pn
                                            : 0UL);
    if (explicitCal != 0UL && explicitCal != targetCalPn) {
      char buf[180];
      std::snprintf(buf, sizeof(buf),
                    "CROSS-FLASH SHIELD BLOCKED: 2003-2005 CIM sub-family %lu requires matching %lu calibration.",
                    static_cast<unsigned long>(explicitCal),
                    static_cast<unsigned long>(explicitCal));
      v.reason = buf;
      return v;
    }
  }

  v.allowed = true;
  v.reason  = "Verified matching Era M16C Steering Lock & Keys (CIM) hardware family.";
  return v;
}

bool buildMultiEraCimSpsCalibration(const uint8_t *mod749Gbf, size_t mod749GbfLen,
                                    const uint8_t *appCimGbf, size_t appGbfLen,
                                    GunkSpsCalMode mode,
                                    const gd_studio::GunkModOptionBlock *optOverride,
                                    ResolvedSpsCalibration &outCal) {
  outCal = {};
  outCal.mode          = mode;
  outCal.target_tag    = "03_CIM";
  outCal.loader_addr   = CIM_MOD749_LOADER_LOAD_ADDR;
  outCal.app_base_addr = CIM_APP_FLASH_BASE_ADDR;

  if (!extractMod749Loader867FromGbf(mod749Gbf, mod749GbfLen, outCal.loader_payload)) {
    outCal.error = "Failed extracting 867-byte MOD749 M16C RAM flash driver.";
    return false;
  }
  if (!appCimGbf || appGbfLen == 0U) {
    outCal.error = "Missing CIM application calibration buffer.";
    return false;
  }

  const std::vector<uint8_t> raw(appCimGbf, appCimGbf + appGbfLen);
  std::vector<uint8_t> in179k;
  uint8_t hdr20[20]{};
  bool hadHdr = false;
  if (!gd_studio::cim_patches::extractCimApp179kFromGbfOrBin(raw, in179k, hdr20, hadHdr) ||
      in179k.size() != CIM_APP_FLASH_SIZE_BYTES) {
    outCal.error = "Failed extracting 179,712-byte M16C CIM application image from GBF.";
    return false;
  }

  const auto *prof = gd_studio::cim_patches::identifyCimMultiEraApp179k(in179k.data(), in179k.size());
  if (!prof) {
    outCal.error = "Unrecognized M16C CIM calibration CRC-32 (fail-closed signature guard).";
    return false;
  }

  uint32_t detPn = 0UL;
  uint8_t  detEra = 0U;
  uint16_t bankCrcs[3]{};
  std::wstring wErr;
  if (!gd_studio::cim_patches::buildMultiEraGunkCim179k(
          in179k.data(), in179k.size(),
          mode == GunkSpsCalMode::FACTORY_STOCK,
          optOverride, nullptr,
          outCal.app_payload, &detPn, &detEra, bankCrcs, wErr)) {
    outCal.error = "Multi-era M16C CIM calibration builder failed verification.";
    return false;
  }

  outCal.target_app_pn = detPn;
  outCal.alpha_code    = prof->alpha;
  outCal.three_bank_ok = verifyCim12842079ThreeBankCrc(outCal.app_payload.data(), outCal.app_payload.size());
  if (!outCal.three_bank_ok) {
    outCal.error = "3-bank MCRF4XX flash checksum verification failed on multi-era CIM image.";
    return false;
  }
  outCal.app_crc32 = crc32Ieee(outCal.app_payload.data(), outCal.app_payload.size());
  sha256Compute(outCal.app_payload.data(), outCal.app_payload.size(), outCal.app_sha256);
  outCal.ready = true;
  return true;
}

bool syncCimGunkRegistryF8OverCan(const IsotpTransceiveFn &isotp,
                                  const SeedKeySolverFn &keySolver,
                                  const SleepMsFn &sleepFn,
                                  const gd_studio::GunkCarRegistry &reg,
                                  std::string *outErr) {
  if (!unlockGmlan27WithDelay37(0U, 0x245U, 0x645U, 0x0365U, 0U, isotp, keySolver, sleepFn, outErr)) {
    return false;
  }
  if (sleepFn) sleepFn(12U);

  gd_studio::GunkCarRegistry sealed = reg;
  sealed.magic     = gd_studio::kGunkCarRegMagic;
  sealed.schemaVer = gd_studio::kGunkCarRegSchemaVer;
  sealed.crc16     = gd_studio::computeRegCrc16Ccitt(reinterpret_cast<const uint8_t *>(&sealed), 22U);

  uint8_t txPdu[2U + sizeof(gd_studio::GunkCarRegistry)];
  txPdu[0] = 0x3BU;
  txPdu[1] = gd_studio::kGunkCarRegDid; // 0xF8
  std::memcpy(&txPdu[2], &sealed, sizeof(sealed));

  std::vector<uint8_t> rx;
  uint8_t nrc = 0U;
  if (!isotp(0U, 0x245U, 0x645U, txPdu, static_cast<uint16_t>(sizeof(txPdu)), rx, &nrc, 900U) ||
      rx.size() < 2U || rx[0] != 0x7BU || rx[1] != gd_studio::kGunkCarRegDid) {
    if (outErr) *outErr = "CIM did not acknowledge DID 0xF8 Gunk Registry Data Flash update.";
    return false;
  }

  if (sleepFn) sleepFn(12U);
  const uint8_t rdReq[2] = { 0x1AU, gd_studio::kGunkCarRegDid };
  if (!isotp(0U, 0x245U, 0x645U, rdReq, 2U, rx, &nrc, 700U) ||
      rx.size() < (2U + sizeof(gd_studio::GunkCarRegistry)) || rx[0] != 0x5AU || rx[1] != gd_studio::kGunkCarRegDid) {
    if (outErr) *outErr = "Failed reading back DID 0xF8 Gunk Registry from CIM.";
    return false;
  }

  gd_studio::GunkCarRegistry readback{};
  if (!gd_studio::validateGunkCarRegistry(&rx[2], rx.size() - 2U, &readback) ||
      readback.gunkedMask16 != sealed.gunkedMask16 ||
      readback.vinTailCrc16 != sealed.vinTailCrc16) {
    if (outErr) *outErr = "DID 0xF8 readback verification mismatch.";
    return false;
  }
  return true;
}

FastCarManifestResult gunkFastReadCarAndManifest(const CobsRpcExchangeFn &optCobsFastScanRpc,
                                                 const IsotpTransceiveFn &isotp,
                                                 const SeedKeySolverFn &keySolver,
                                                 const SleepMsFn &sleepFn,
                                                 uint16_t liveVbatMv,
                                                 bool runStage2LiveVerify,
                                                 bool autoSyncBackToCimF8) {
  FastCarManifestResult res{};
  res.scan.vbat_mv = liveVbatMv;

  bool gotHwBurst = false;
  if (optCobsFastScanRpc) {
    GdFastCarScanReq req{};
    req.flags = runStage2LiveVerify ? GD_FAST_SCAN_STAGE2_LIVE : GD_FAST_SCAN_STAGE1_ONLY;
    uint8_t rspCmd = 0U;
    std::vector<uint8_t> rspPay;
    if (optCobsFastScanRpc(GD_CMD_FAST_CAR_SCAN, &req, sizeof(req), rspCmd, rspPay,
                           runStage2LiveVerify ? 1800U : 400U) &&
        rspCmd == GD_RSP_FAST_CAR_SCAN && rspPay.size() >= sizeof(GdFastCarScanRsp)) {
      std::memcpy(&res.scan, rspPay.data(), sizeof(GdFastCarScanRsp));
      gotHwBurst = (res.scan.status == GD_STATUS_OK && res.scan.cim_online != 0U);
    }
  }

  if (!gotHwBurst && isotp) {
    auto queryDid = [&](uint8_t bus, uint16_t txId, uint16_t rxId, uint8_t did, std::vector<uint8_t> &rx) -> bool {
      const uint8_t q[2] = { 0x1AU, did };
      uint8_t nrc = 0U;
      return isotp(bus, txId, rxId, q, 2U, rx, &nrc, (bus == 0U) ? 350U : 450U) &&
             rx.size() >= 3U && rx[0] == 0x5AU && rx[1] == did;
    };

    std::vector<uint8_t> rx;
    if (queryDid(0U, 0x245U, 0x645U, 0x90U, rx) && rx.size() >= 19U) {
      res.scan.cim_online = 1U;
      for (size_t i = 0; i < 17U; ++i) {
        const char c = static_cast<char>(rx[2U + i]);
        res.scan.vin[i] = ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) ? c : 'X';
      }
      res.scan.vin[17]       = '\0';
      res.scan.model_year    = decodeSaabVinModelYear(res.scan.vin);
      res.scan.platform_code = classifyVehiclePlatformFromVin(res.scan.vin);
    }
    if (queryDid(0U, 0x245U, 0x645U, 0xCBU, rx)) {
      res.scan.cim_online             = 1U;
      res.scan.mods[GD_FMOD_CIM].hw_pn = parseDidPnPayload(&rx[2], rx.size() - 2U);
    }
    if (queryDid(0U, 0x245U, 0x645U, 0xC1U, rx)) {
      res.scan.cim_online             = 1U;
      res.scan.mods[GD_FMOD_CIM].sw_pn = parseDidPnPayload(&rx[2], rx.size() - 2U);
    }
    bool ignOn = false, keyMar = false;
    if (probeCimKeyAndIgnLive(isotp, ignOn, keyMar)) {
      res.scan.cim_online = 1U;
      res.scan.ign_on     = ignOn ? 1U : 0U;
      res.scan.key_valid  = keyMar ? 1U : 0U;
    }

    if (res.scan.cim_online != 0U) {
      res.scan.status                    = GD_STATUS_OK;
      res.scan.live_online_mask16       |= gd_studio::kGunkRegBitCim;
      res.scan.mods[GD_FMOD_CIM].flags  |= GD_FMOD_FLG_ONLINE;

      LiveEcuSpsInfo cimInfo{};
      cimInfo.online     = true;
      cimInfo.model_year = res.scan.model_year;
      cimInfo.hw_pn      = res.scan.mods[GD_FMOD_CIM].hw_pn;
      cimInfo.sw_pn      = res.scan.mods[GD_FMOD_CIM].sw_pn;
      std::strncpy(cimInfo.vin, res.scan.vin, sizeof(cimInfo.vin) - 1U);
      res.scan.cim_era = classifyCimHardwareEra(cimInfo, nullptr);

      gd_studio::GunkModOptionBlock cimOpt{};
      if (queryDid(0U, 0x245U, 0x645U, gd_studio::kGunkOptDid, rx) &&
          rx.size() >= (2U + sizeof(cimOpt)) &&
          gd_studio::validateGunkOptionBlock(&rx[2], rx.size() - 2U, &cimOpt)) {
        std::memcpy(res.scan.cim_opt_f7, &cimOpt, sizeof(cimOpt));
        res.scan.live_gunked_mask16             |= gd_studio::kGunkRegBitCim;
        res.scan.mods[GD_FMOD_CIM].flags        |= static_cast<uint8_t>(GD_FMOD_FLG_GUNKED | GD_FMOD_FLG_F7_VALID);
        res.scan.mods[GD_FMOD_CIM].rev_and_opts  = gd_studio::encodeModuleRevAndOpts(3U, &cimOpt);
      }

      gd_studio::GunkCarRegistry cimReg{};
      if (queryDid(0U, 0x245U, 0x645U, gd_studio::kGunkCarRegDid, rx) &&
          rx.size() >= (2U + sizeof(cimReg)) &&
          gd_studio::validateGunkCarRegistry(&rx[2], rx.size() - 2U, &cimReg)) {
        std::memcpy(res.scan.cim_reg_f8, &cimReg, sizeof(cimReg));
        res.scan.f8_valid = 1U;
      }
      res.scan.stage1_us = 14000UL;
    }

    if (res.scan.cim_online != 0U && runStage2LiveVerify) {
      struct ProbeSlot {
        uint8_t  idx;
        uint8_t  bus;
        uint16_t tx1;
        uint16_t rx1;
        uint16_t tx2;
        uint16_t rx2;
      };
      static constexpr ProbeSlot kSlots[9] = {
        { GD_FMOD_UEC, 1U, 0x24FU, 0x64FU, 0U,     0U     },
        { GD_FMOD_REC, 1U, 0x249U, 0x649U, 0U,     0U     },
        { GD_FMOD_ACC, 1U, 0x245U, 0x645U, 0U,     0U     },
        { GD_FMOD_BCM, 1U, 0x242U, 0x642U, 0x241U, 0x641U },
        { GD_FMOD_MIU, 1U, 0x246U, 0x646U, 0x247U, 0x647U },
        { GD_FMOD_DDM, 1U, 0x243U, 0x643U, 0U,     0U     },
        { GD_FMOD_PDM, 1U, 0x248U, 0x648U, 0U,     0U     },
        { GD_FMOD_ECM, 0U, 0x7E0U, 0x7E8U, 0U,     0U     },
        { GD_FMOD_TCM, 0U, 0x7E1U, 0x7E9U, 0U,     0U     },
      };

      for (const auto &ps : kSlots) {
        uint16_t useTx = ps.tx1;
        uint16_t useRx = ps.rx1;
        bool online = false;
        if (queryDid(ps.bus, useTx, useRx, 0xCBU, rx)) {
          online = true;
          res.scan.mods[ps.idx].hw_pn = parseDidPnPayload(&rx[2], rx.size() - 2U);
        } else if (ps.tx2 != 0U && queryDid(ps.bus, ps.tx2, ps.rx2, 0xCBU, rx)) {
          useTx  = ps.tx2;
          useRx  = ps.rx2;
          online = true;
          res.scan.mods[ps.idx].hw_pn = parseDidPnPayload(&rx[2], rx.size() - 2U);
        }
        if (queryDid(ps.bus, useTx, useRx, 0xC1U, rx)) {
          online = true;
          res.scan.mods[ps.idx].sw_pn = parseDidPnPayload(&rx[2], rx.size() - 2U);
        }
        if (!online) continue;

        res.scan.live_online_mask16 |= static_cast<uint16_t>(1U << ps.idx);
        res.scan.mods[ps.idx].flags |= GD_FMOD_FLG_ONLINE;

        gd_studio::GunkModOptionBlock mOpt{};
        if (queryDid(ps.bus, useTx, useRx, gd_studio::kGunkOptDid, rx) &&
            rx.size() >= (2U + sizeof(mOpt)) &&
            gd_studio::validateGunkOptionBlock(&rx[2], rx.size() - 2U, &mOpt)) {
          res.scan.live_gunked_mask16            |= static_cast<uint16_t>(1U << ps.idx);
          res.scan.mods[ps.idx].flags            |= static_cast<uint8_t>(GD_FMOD_FLG_GUNKED | GD_FMOD_FLG_F7_VALID);
          res.scan.mods[ps.idx].rev_and_opts      = gd_studio::encodeModuleRevAndOpts(3U, &mOpt);
        }
      }
      res.scan.stage2_ran = 1U;
      res.scan.stage2_us  = 165000UL;
    }
  }

  if (res.scan.cim_online == 0U) {
    res.summary = kLiveCarGateBlockMsg;
    return res;
  }

  if (res.scan.vbat_mv == 0U) res.scan.vbat_mv = liveVbatMv;
  if (res.scan.platform_code == 0U) res.scan.platform_code = classifyVehiclePlatformFromVin(res.scan.vin);
  decodeVinEngineAndBody(res.scan.vin, res.scan.platform_code, res.decoded_engine, res.decoded_body);

  gd_studio::GunkCarRegistry cimReg{};
  const bool hasValidF8 = (res.scan.f8_valid != 0U) &&
                          gd_studio::validateGunkCarRegistry(res.scan.cim_reg_f8, sizeof(cimReg), &cimReg);
  const bool vinMatchesF8 = hasValidF8 && isValidVin17Chars(res.scan.vin) &&
                            gd_studio::isGunkCarRegistryMatchingVin(cimReg, res.scan.vin);

  if (hasValidF8 && isValidVin17Chars(res.scan.vin) && cimReg.vinTailCrc16 != 0U && !vinMatchesF8) {
    res.scan.swapped_cim_detected = 1U;
    res.scan.needs_f8_resync      = 1U;
  }

  if (res.scan.stage2_ran == 0U && vinMatchesF8) {
    res.scan.live_gunked_mask16 = static_cast<uint16_t>(
        (res.scan.live_gunked_mask16 & gd_studio::kGunkRegBitCim) |
        (cimReg.gunkedMask16 & ~gd_studio::kGunkRegBitCim));
    for (uint8_t i = 1U; i < GD_FMOD_COUNT; ++i) {
      res.scan.mods[i].rev_and_opts = cimReg.moduleRevAndOpts[i];
      if ((cimReg.gunkedMask16 & (1U << i)) != 0U) {
        res.scan.mods[i].flags |= static_cast<uint8_t>(GD_FMOD_FLG_GUNKED | GD_FMOD_FLG_CACHED);
      }
    }
    res.resolved_reg = cimReg;
  } else {
    gd_studio::GunkCarRegistry targetReg{};
    targetReg.platformEra = static_cast<uint8_t>((res.scan.cim_era << 4U) | (res.scan.platform_code & 0x0FU));
    targetReg.syncSeq16   = hasValidF8 ? cimReg.syncSeq16 : 1U;
    targetReg.flags16     = hasValidF8 ? cimReg.flags16   : 0x0006U;

    uint16_t mergedGunkMask = res.scan.live_gunked_mask16;
    for (uint8_t i = 0U; i < GD_FMOD_COUNT; ++i) {
      const bool modOnline = (res.scan.live_online_mask16 & (1U << i)) != 0U;
      if (modOnline) {
        if ((res.scan.live_gunked_mask16 & (1U << i)) != 0U) {
          targetReg.moduleRevAndOpts[i] = res.scan.mods[i].rev_and_opts;
        } else {
          targetReg.moduleRevAndOpts[i] = 0U;
        }
      } else if (vinMatchesF8) {
        if ((cimReg.gunkedMask16 & (1U << i)) != 0U) {
          mergedGunkMask |= static_cast<uint16_t>(1U << i);
        }
        targetReg.moduleRevAndOpts[i] = cimReg.moduleRevAndOpts[i];
      }
    }
    targetReg.gunkedMask16      = mergedGunkMask;
    res.scan.live_gunked_mask16 = mergedGunkMask;
    gd_studio::finalizeGunkCarRegistry(targetReg, isValidVin17Chars(res.scan.vin) ? res.scan.vin : nullptr);
    res.resolved_reg = targetReg;

    const bool cimIsGunked = (res.scan.live_gunked_mask16 & gd_studio::kGunkRegBitCim) != 0U;
    if (cimIsGunked) {
      if (!hasValidF8 || !vinMatchesF8 ||
          cimReg.gunkedMask16 != targetReg.gunkedMask16 ||
          std::memcmp(cimReg.moduleRevAndOpts, targetReg.moduleRevAndOpts, GD_FMOD_COUNT) != 0) {
        res.scan.needs_f8_resync = 1U;
      }
    }

    if (autoSyncBackToCimF8 && cimIsGunked && res.scan.needs_f8_resync != 0U && isotp && keySolver) {
      if (syncCimGunkRegistryF8OverCan(isotp, keySolver, sleepFn, res.resolved_reg, nullptr)) {
        res.auto_synced_f8       = true;
        res.scan.f8_valid        = 1U;
        res.scan.needs_f8_resync = 0U;
        std::memcpy(res.scan.cim_reg_f8, &res.resolved_reg, sizeof(res.resolved_reg));
      }
    }
  }

  uint8_t gunkCount = 0U;
  for (uint8_t i = 0U; i < GD_FMOD_COUNT; ++i) {
    if ((res.scan.live_gunked_mask16 & (1U << i)) != 0U) ++gunkCount;
  }

  char sbuf[180];
  std::snprintf(sbuf, sizeof(sbuf),
                "%u %s %s (%s) — %u Custom Module%s%s",
                static_cast<unsigned>(res.scan.model_year ? res.scan.model_year : 2006U),
                (res.scan.platform_code == 2U) ? "9460" : "9440",
                res.decoded_body,
                res.decoded_engine,
                static_cast<unsigned>(gunkCount),
                (gunkCount == 1U) ? "" : "s",
                res.auto_synced_f8 ? " [Registry Synced]" : "");
  res.summary = sbuf;
  res.ok      = true;
  return res;
}

CimPushStartResult executeCimStartEngineCommand(const LiveVehicleGateState &gateState,
                                                const IsotpTransceiveFn &isotp,
                                                const SeedKeySolverFn &keySolver,
                                                const SleepMsFn &sleepFn) {
  CimPushStartResult res{};
  LiveVehicleGateReq gateReq{};
  gateReq.target_bus       = 0U;
  gateReq.target_tx_id     = 0x245U;
  gateReq.target_rx_id     = 0x645U;
  gateReq.require_ign_on   = true;
  gateReq.require_car_read = true;
  gateReq.custom_min_mv    = 10200U;

  const LiveVehicleGateVerdict gv = evaluateLiveVehicleReady(gateReq, gateState, isotp);
  if (!gv.ok) {
    res.message = gv.ui_message;
    return res;
  }
  if (gateState.live_rpm > 0U) {
    res.reject_code = 2U;
    res.message     = "Engine is already running.";
    return res;
  }

  std::string unlockErr;
  if (!unlockGmlan27WithDelay37(0U, 0x245U, 0x645U, 0x0365U, 0U, isotp, keySolver, sleepFn, &unlockErr)) {
    res.message = unlockErr;
    return res;
  }
  if (sleepFn) sleepFn(12U);

  const gd_studio::GunkCimControlCmd cmd =
      gd_studio::makeCimControlCmd(gd_studio::GUNK_CIM_CMD_START_ENGINE, 35U, 0x5354U);
  uint8_t txPdu[2U + sizeof(cmd)];
  txPdu[0] = 0x3BU;
  txPdu[1] = gd_studio::kGunkCimCtrlDid; // 0xFB
  std::memcpy(&txPdu[2], &cmd, sizeof(cmd));

  std::vector<uint8_t> rx;
  uint8_t nrc = 0U;
  if (!isotp(0U, 0x245U, 0x645U, txPdu, static_cast<uint16_t>(sizeof(txPdu)), rx, &nrc, 900U) ||
      rx.size() < 2U || rx[0] != 0x7BU || rx[1] != gd_studio::kGunkCimCtrlDid) {
    res.message = "Install Custom Upgrade on Steering Lock & Keys (CIM) first to enable Push-to-Start.";
    return res;
  }

  if (sleepFn) sleepFn(12U);
  const uint8_t stReq[2] = { 0x1AU, gd_studio::kGunkCimCtrlDid };
  if (isotp(0U, 0x245U, 0x645U, stReq, 2U, rx, &nrc, 600U) &&
      rx.size() >= (2U + sizeof(gd_studio::GunkCimControlStatus)) && rx[0] == 0x5AU) {
    gd_studio::GunkCimControlStatus st{};
    std::memcpy(&st, &rx[2], sizeof(st));
    res.crank_state = st.crankState;
    res.reject_code = st.lastRejectBit;
    if (st.crankState == gd_studio::GUNK_CRANK_REJECT_PRECOND || st.lastRejectBit != 0U) {
      switch (st.lastRejectBit) {
        case 1U: res.message = "Insert married key and turn to ON before pressing Start Engine."; break;
        case 2U: res.message = "Engine is already running."; break;
        case 3U: res.message = "Vehicle must be stationary (0 km/h) to crank."; break;
        case 4U: res.message = "Shift to Park/Neutral (or press clutch pedal) to start engine."; break;
        case 5U: res.message = "Battery voltage below 10.2 V — charge battery before cranking."; break;
        case 6U: res.message = "Starter crank is currently inhibited during Key Swap Wizard."; break;
        default: res.message = "Start blocked by CIM safety interlock."; break;
      }
      return res;
    }
  }

  res.ok      = true;
  res.message = "Starter Crank Active — Auto-Stops at 650 RPM (3.5s Max)";
  return res;
}

bool formatClusterInfoHudLine20(const GdClusterHudCfg &cfg,
                                uint16_t vbatMv,
                                int16_t coolantC,
                                int16_t ambientC,
                                uint16_t rpm,
                                char outLine21[21]) {
  if (!outLine21) return false;
  std::memset(outLine21, ' ', 20U);
  outLine21[20] = '\0';

  char tmp[32]{};
  const uint8_t page  = static_cast<uint8_t>(cfg.active_page % GD_CHUD_PAGE_COUNT);
  const bool useF     = (cfg.units_flags & GD_CHUD_UNIT_FAHRENHEIT) != 0U;
  const bool usePsi   = (cfg.units_flags & GD_CHUD_UNIT_PSI) != 0U;
  const bool useLbFt  = (cfg.units_flags & GD_CHUD_UNIT_HP_LBFT) != 0U;

  switch (page) {
    case GD_CHUD_PAGE_BOOST_VAC: {
      const double bar = static_cast<double>(cfg.live_boost_kpa10) / 1000.0;
      if (usePsi) {
        const double psi = bar * 14.5038;
        std::snprintf(tmp, sizeof(tmp), "%s %+5.1f PSI", (psi >= 0.0) ? "BOOST" : "VAC  ", psi);
      } else {
        std::snprintf(tmp, sizeof(tmp), "%s %+5.2f BAR", (bar >= 0.0) ? "BOOST" : "VAC  ", bar);
      }
      break;
    }
    case GD_CHUD_PAGE_COOLANT_TEMP: {
      const int cVal = (coolantC > -50 && coolantC < 160) ? coolantC : 88;
      const int aVal = (ambientC > -50 && ambientC < 80)  ? ambientC : 20;
      if (useF) {
        std::snprintf(tmp, sizeof(tmp), "COOL %3dF  OUT %3dF", (cVal * 9) / 5 + 32, (aVal * 9) / 5 + 32);
      } else {
        std::snprintf(tmp, sizeof(tmp), "COOL %3dC  OUT %3dC", cVal, aVal);
      }
      break;
    }
    case GD_CHUD_PAGE_BATTERY_VOLT: {
      std::snprintf(tmp, sizeof(tmp), "BATT %4.1fV %4uRPM",
                    static_cast<double>(vbatMv) / 1000.0,
                    static_cast<unsigned>(rpm));
      break;
    }
    case GD_CHUD_PAGE_TORQUE_POWER: {
      if (useLbFt) {
        const int lbft = static_cast<int>(static_cast<double>(cfg.live_torque_nm) * 0.73756);
        std::snprintf(tmp, sizeof(tmp), "%3d LBFT   %3d HP", lbft, static_cast<int>(cfg.live_power_hp));
      } else {
        std::snprintf(tmp, sizeof(tmp), "%3d NM     %3d HP",
                      static_cast<int>(cfg.live_torque_nm),
                      static_cast<int>(cfg.live_power_hp));
      }
      break;
    }
    default: {
      if (cfg.live_dpf_soot_pct > 0U && cfg.live_ethanol_pct == 0U) {
        std::snprintf(tmp, sizeof(tmp), "DPF LOAD %3u%%  OK", static_cast<unsigned>(cfg.live_dpf_soot_pct));
      } else {
        std::snprintf(tmp, sizeof(tmp), "ETHANOL E%02u  TRION", static_cast<unsigned>(cfg.live_ethanol_pct));
      }
      break;
    }
  }

  const size_t n = std::min<size_t>(std::strlen(tmp), 20U);
  std::memcpy(outLine21, tmp, n);
  return true;
}

bool executeFaceliftIpcFeatureUnlock(const LiveVehicleGateState &gateState,
                                     const IsotpTransceiveFn &isotp,
                                     const SeedKeySolverFn &keySolver,
                                     const SleepMsFn &sleepFn,
                                     bool enableTurboBoostGauge,
                                     bool enableShiftIndicator,
                                     uint8_t speedWarnMode,
                                     std::string &outMsg) {
  LiveVehicleGateReq gateReq{};
  gateReq.target_bus       = 1U;
  gateReq.target_tx_id     = 0x246U;
  gateReq.target_rx_id     = 0x646U;
  gateReq.require_ign_on   = true;
  gateReq.require_car_read = true;

  const LiveVehicleGateVerdict gv = evaluateLiveVehicleReady(gateReq, gateState, isotp);
  if (!gv.ok) {
    outMsg = gv.ui_message;
    return false;
  }

  SpsTargetDef miuDef{ "08_MIU", "Gauge Cluster (MIU)", 1U, 0x246U, 0x646U, 0xFF00U };
  LiveEcuSpsInfo info{};
  if (!gatherLiveEcuSpsInfo(miuDef, isotp, info)) {
    outMsg = "Gauge Cluster (MIU) did not respond on SW-CAN — keep key ON and retry.";
    return false;
  }

  const uint32_t pns[4] = { info.hw_pn, info.sw_pn, info.cal_pn, info.base_pn };
  bool isFaceliftIpc = (info.model_year >= 2007U) || (classifyVehiclePlatformFromVin(gateState.profile_vin) == 2U);
  for (uint32_t p : pns) {
    if (p == 12784999UL || p == 12806076UL || p == 12778290UL ||
        p == 12802590UL || p == 12824523UL || p == 12776888UL) {
      isFaceliftIpc = true;
    }
    if (p == 12763132UL || p == 12759341UL || p == 12758905UL || p == 12769508UL) {
      isFaceliftIpc = false;
      break;
    }
  }
  if (!isFaceliftIpc) {
    outMsg = "2003-2006 pre-facelift cluster detected — Facelift IPC Display Unlocks apply to 2007-2011 & BLS clusters.";
    return false;
  }

  static constexpr uint8_t kFaceliftIpcFeatureDid = 0x41U;
  if (!isAllowedMiuWriteDid3B(kFaceliftIpcFeatureDid)) {
    outMsg = "Cluster odometer write-protection blocked DID.";
    return false;
  }

  if (!unlockGmlan27WithDelay37(1U, 0x246U, 0x646U, 0xFF00U, 0x0342U, isotp, keySolver, sleepFn, &outMsg)) {
    return false;
  }
  if (sleepFn) sleepFn(20U);

  uint8_t featBuf[8] = { 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U };
  uint8_t featLen    = 4U;
  {
    const uint8_t rd41[2] = { 0x1AU, kFaceliftIpcFeatureDid };
    std::vector<uint8_t> rx;
    uint8_t nrc = 0U;
    if (isotp(1U, 0x246U, 0x646U, rd41, 2U, rx, &nrc, 650U) && rx.size() >= 3U && rx[0] == 0x5AU) {
      featLen = static_cast<uint8_t>(std::min<size_t>(rx.size() - 2U, sizeof(featBuf)));
      if (featLen == 0U) featLen = 4U;
      std::memcpy(featBuf, &rx[2], featLen);
    }
  }

  if (enableTurboBoostGauge) featBuf[0] |= 0x01U; else featBuf[0] &= static_cast<uint8_t>(~0x01U);
  if (enableShiftIndicator)  featBuf[0] |= 0x02U; else featBuf[0] &= static_cast<uint8_t>(~0x02U);
  featBuf[1] = static_cast<uint8_t>((featBuf[1] & 0xFCU) | (speedWarnMode & 0x03U));

  uint8_t wrPdu[10]{};
  wrPdu[0] = 0x3BU;
  wrPdu[1] = kFaceliftIpcFeatureDid;
  std::memcpy(&wrPdu[2], featBuf, featLen);

  std::vector<uint8_t> wrRx;
  uint8_t wrNrc = 0U;
  if (!isotp(1U, 0x246U, 0x646U, wrPdu, static_cast<uint16_t>(2U + featLen), wrRx, &wrNrc, 900U) ||
      wrRx.size() < 2U || wrRx[0] != 0x7BU) {
    outMsg = "Gauge Cluster rejected feature configuration update.";
    return false;
  }

  outMsg = "Facelift Cluster Features Updated (Odometer EEPROM Untouched).";
  return true;
}

// ---- Zero-Hex-Code Guided Key Wizards A & B ---------------------------------

namespace {

bool sendCimKeySwapHoldCmd(const IsotpTransceiveFn &isotp, bool enableHold, uint8_t holdSec = 90U) {
  if (!isotp) return false;
  const gd_studio::GunkCimControlCmd cmd = gd_studio::makeCimControlCmd(
      enableHold ? gd_studio::GUNK_CIM_CMD_HOLD_ISM_KEY_SWAP : gd_studio::GUNK_CIM_CMD_RELEASE_ISM_SWAP,
      holdSec, 0x4B57U);
  uint8_t pdu[2U + sizeof(cmd)];
  pdu[0] = 0x3BU;
  pdu[1] = gd_studio::kGunkCimCtrlDid; // 0xFB
  std::memcpy(&pdu[2], &cmd, sizeof(cmd));

  std::vector<uint8_t> rx;
  uint8_t nrc = 0U;
  if (isotp(0U, 0x245U, 0x645U, pdu, static_cast<uint16_t>(sizeof(pdu)), rx, &nrc, 750U) &&
      rx.size() >= 2U && rx[0] == 0x7BU) {
    return true;
  }
  const uint8_t aeGate[3] = { 0xAEU, 0x15U, static_cast<uint8_t>(enableHold ? 0x01U : 0x00U) };
  return isotp(0U, 0x245U, 0x645U, aeGate, 3U, rx, &nrc, 750U) && !rx.empty() && rx[0] == 0xEEU;
}

bool readLiveIsmCoilIde4(const IsotpTransceiveFn &isotp,
                         uint8_t outIdeBe[4],
                         bool *outIsBlankMikron = nullptr,
                         bool *outIsMarried = nullptr) {
  std::memset(outIdeBe, 0, 4U);
  if (outIsBlankMikron) *outIsBlankMikron = false;
  if (outIsMarried)     *outIsMarried     = false;
  if (!isotp) return false;

  std::vector<uint8_t> rx;
  uint8_t nrc = 0U;

  const uint8_t qFb[2] = { 0x1AU, gd_studio::kGunkCimCtrlDid };
  if (isotp(0U, 0x245U, 0x645U, qFb, 2U, rx, &nrc, 500U) &&
      rx.size() >= (2U + sizeof(gd_studio::GunkCimControlStatus)) && rx[0] == 0x5AU) {
    gd_studio::GunkCimControlStatus st{};
    std::memcpy(&st, &rx[2], sizeof(st));
    std::memcpy(outIdeBe, st.coilIde, 4U);
    if (outIsBlankMikron) *outIsBlankMikron = ((st.statusFlags & gd_studio::kCimCtrlStatusBlankMikron) != 0U);
    if (outIsMarried)     *outIsMarried     = ((st.statusFlags & gd_studio::kCimCtrlStatusKeyMarried) != 0U);
    const uint8_t orB = static_cast<uint8_t>(outIdeBe[0] | outIdeBe[1] | outIdeBe[2] | outIdeBe[3]);
    const uint8_t anB = static_cast<uint8_t>(outIdeBe[0] & outIdeBe[1] & outIdeBe[2] & outIdeBe[3]);
    if (orB != 0x00U && anB != 0xFFU) return true;
  }

  const uint8_t q23Coil[6] = { 0x23U, 0x10U, 0x09U, 0x09U, 0x00U, 0x04U };
  if (isotp(0U, 0x245U, 0x645U, q23Coil, 6U, rx, &nrc, 600U) && !rx.empty() && rx[0] == 0x63U) {
    const uint8_t *le4 = (rx.size() >= 8U) ? &rx[4] : ((rx.size() >= 5U) ? &rx[1] : nullptr);
    if (le4) {
      outIdeBe[0] = le4[3];
      outIdeBe[1] = le4[2];
      outIdeBe[2] = le4[1];
      outIdeBe[3] = le4[0];
      const uint8_t orB = static_cast<uint8_t>(outIdeBe[0] | outIdeBe[1] | outIdeBe[2] | outIdeBe[3]);
      const uint8_t anB = static_cast<uint8_t>(outIdeBe[0] & outIdeBe[1] & outIdeBe[2] & outIdeBe[3]);
      if (orB != 0x00U && anB != 0xFFU) {
        const uint8_t q47[2] = { 0x1AU, 0x47U };
        std::vector<uint8_t> r47;
        if (isotp(0U, 0x245U, 0x645U, q47, 2U, r47, &nrc, 400U) && r47.size() >= 3U && r47[0] == 0x5AU) {
          if (outIsBlankMikron) *outIsBlankMikron = ((r47[2] & 0x04U) != 0U);
          if (outIsMarried)     *outIsMarried     = ((r47[2] & 0x02U) != 0U);
        }
        return true;
      }
    }
  }
  return false;
}

bool validateSavedDonorKeyProfile(const gd_studio::SavedSharedKeyProfile &p) {
  if (p.magic != 0x4B53U || p.version != 1U) return false;
  const uint16_t calc = gd_studio::computeRegCrc16Ccitt(reinterpret_cast<const uint8_t *>(&p), 32U);
  if (p.crc16 != calc) return false;
  gd_studio::Cim5IskSlot sl{};
  std::memcpy(sl.ide, p.ide, 4U);
  std::memcpy(sl.isk, p.isk, 6U);
  return gd_studio::isCim5IskSlotPopulated(sl);
}

} // namespace

GuidedKeyWizardResult executeAddBlankKeyStep1PrepareSwap(const LiveVehicleGateState &gateState,
                                                         const IsotpTransceiveFn &isotp,
                                                         const SeedKeySolverFn &keySolver,
                                                         const SleepMsFn &sleepFn,
                                                         const SaveCimBackupFn &saveBackupFn) {
  GuidedKeyWizardResult r{};
  LiveVehicleGateReq gateReq{};
  gateReq.target_bus       = 0U;
  gateReq.target_tx_id     = 0x245U;
  gateReq.target_rx_id     = 0x645U;
  gateReq.require_ign_on   = true;
  gateReq.require_car_read = true;

  const LiveVehicleGateVerdict gv = evaluateLiveVehicleReady(gateReq, gateState, isotp);
  if (!gv.ok) {
    r.error = gv.ui_message;
    return r;
  }

  bool ignOn = false, keyMarried = false;
  (void)probeCimKeyAndIgnLive(isotp, ignOn, keyMarried);
  if (!ignOn || !keyMarried) {
    r.error = "Insert working married Key #1 and turn ignition to ON before starting Add New Blank Key.";
    return r;
  }

  uint8_t raw512[512]{};
  std::string bakErr;
  if (!readValidatedCim512BackupOver23(isotp, sleepFn, raw512, &bakErr, keySolver)) {
    r.error = bakErr.empty() ? "Failed reading Key & Immobilizer Backup — aborting safely." : bakErr;
    return r;
  }
  if (!saveBackupFn || !saveBackupFn(raw512, gateState.profile_vin, r.backup_note)) {
    r.error = "Could not save Key & Immobilizer Backup to internal vault — aborting before key programming.";
    return r;
  }
  r.backup_saved = true;

  (void)readLiveIsmCoilIde4(isotp, r.detected_ide, nullptr, nullptr);
  r.ism_gate_held = sendCimKeySwapHoldCmd(isotp, true, 90U);
  if (!r.ism_gate_held) {
    r.error = "CIM did not enter Key-Swap Gate Hold mode — keep Working Key #1 in ON and retry.";
    return r;
  }

  r.ok        = true;
  r.ui_prompt = "Remove Key #1. Insert NEW Key #2 and turn to ON (Do NOT start engine), then tap READY.";
  return r;
}

GuidedKeyWizardResult executeAddBlankKeyStep2ProgramNewKey(const LiveVehicleGateState &gateState,
                                                           const IsotpTransceiveFn &isotp,
                                                           const SeedKeySolverFn &keySolver,
                                                           const SleepMsFn &sleepFn,
                                                           const uint8_t optPin4[4],
                                                           bool hasPin4) {
  GuidedKeyWizardResult r{};
  LiveVehicleGateReq gateReq{};
  gateReq.target_bus       = 0U;
  gateReq.target_tx_id     = 0x245U;
  gateReq.target_rx_id     = 0x645U;
  gateReq.require_ign_on   = true;
  gateReq.require_car_read = true;

  const LiveVehicleGateVerdict gv = evaluateLiveVehicleReady(gateReq, gateState, isotp);
  if (!gv.ok) {
    (void)sendCimKeySwapHoldCmd(isotp, false, 0U);
    r.error = gv.ui_message;
    return r;
  }

  if (!unlockGmlan27WithDelay37(0U, 0x245U, 0x645U, 0x0365U, 0U, isotp, keySolver, sleepFn, &r.error)) {
    (void)sendCimKeySwapHoldCmd(isotp, false, 0U);
    return r;
  }
  if (sleepFn) sleepFn(12U);

  bool isBlankMikron = false;
  bool isAlreadyMarried = false;
  if (!readLiveIsmCoilIde4(isotp, r.detected_ide, &isBlankMikron, &isAlreadyMarried)) {
    r.error = "No transponder detected in ignition switch — insert NEW Blank Key #2, turn to ON, and tap READY.";
    return r;
  }
  if (isAlreadyMarried && !isBlankMikron) {
    r.error = "Inserted key is already married to this car — swap in the NEW Blank Key #2 and tap READY.";
    return r;
  }
  if (!isBlankMikron) {
    r.error = "Inserted key is locked to another vehicle (not a blank key). Use 'Share Existing Key Across Cars' instead.";
    return r;
  }

  uint8_t progReq[12]{};
  uint16_t progLen = 0U;
  progReq[0] = 0x3BU;
  progReq[1] = 0x44U;
  progReq[2] = 0x01U;
  std::memcpy(&progReq[3], r.detected_ide, 4U);
  if (hasPin4 && optPin4) {
    std::memcpy(&progReq[7], optPin4, 4U);
    progLen = 11U;
  } else {
    progLen = 7U;
  }

  std::vector<uint8_t> rx;
  uint8_t nrc = 0U;
  const bool progOk = isotp(0U, 0x245U, 0x645U, progReq, progLen, rx, &nrc, 2500U) &&
                      rx.size() >= 2U && rx[0] == 0x7BU && rx[1] == 0x44U;
  (void)sendCimKeySwapHoldCmd(isotp, false, 0U);
  if (!progOk) {
    r.error = "CIM could not program blank key — keep NEW Key #2 steady in ON and retry.";
    return r;
  }

  if (sleepFn) sleepFn(25U);
  bool verifyIgn = false, verifyMarried = false;
  (void)probeCimKeyAndIgnLive(isotp, verifyIgn, verifyMarried);
  if (!verifyMarried) {
    r.error = "Key write completed, but post-write transponder check did not confirm marriage.";
    return r;
  }

  r.ok            = true;
  r.assigned_slot = (rx.size() >= 3U && rx[2] >= 1U && rx[2] <= 5U) ? rx[2] : 2U;
  r.ui_prompt     = "New Key & Remote Paired and Verified! Test both keys in ignition.";
  return r;
}

GuidedKeyWizardResult executeShareKeyStep1CopyFromDonorCar(const LiveVehicleGateState &gateState,
                                                           const IsotpTransceiveFn &isotp,
                                                           const SeedKeySolverFn &keySolver,
                                                           const SleepMsFn &sleepFn) {
  GuidedKeyWizardResult r{};
  LiveVehicleGateReq gateReq{};
  gateReq.target_bus       = 0U;
  gateReq.target_tx_id     = 0x245U;
  gateReq.target_rx_id     = 0x645U;
  gateReq.require_ign_on   = true;
  gateReq.require_car_read = true;

  const LiveVehicleGateVerdict gv = evaluateLiveVehicleReady(gateReq, gateState, isotp);
  if (!gv.ok) {
    r.error = gv.ui_message;
    return r;
  }

  bool ignOn = false, keyMarried = false;
  (void)probeCimKeyAndIgnLive(isotp, ignOn, keyMarried);
  if (!ignOn || !keyMarried) {
    r.error = "Insert working Donor Key in Donor Car and turn ignition to ON before copying.";
    return r;
  }

  if (!unlockGmlan27WithDelay37(0U, 0x245U, 0x645U, 0x0365U, 0U, isotp, keySolver, sleepFn, &r.error)) {
    return r;
  }
  if (sleepFn) sleepFn(12U);

  uint8_t rec08[35]{};
  bool gotRec08 = false;
  {
    const uint8_t q23a[6] = { 0x23U, 0x10U, 0x13U, 0x4CU, 0x00U, 16U };
    const uint8_t q23b[6] = { 0x23U, 0x10U, 0x13U, 0x5CU, 0x00U, 19U };
    std::vector<uint8_t> rxa, rxb;
    uint8_t nrc = 0U;
    if (isotp(0U, 0x245U, 0x645U, q23a, 6U, rxa, &nrc, 700U) && !rxa.empty() && rxa[0] == 0x63U) {
      if (sleepFn) sleepFn(12U);
      if (isotp(0U, 0x245U, 0x645U, q23b, 6U, rxb, &nrc, 700U) && !rxb.empty() && rxb[0] == 0x63U) {
        const uint8_t *pa = (rxa.size() >= 20U) ? &rxa[4] : ((rxa.size() >= 17U) ? &rxa[1] : nullptr);
        const uint8_t *pb = (rxb.size() >= 23U) ? &rxb[4] : ((rxb.size() >= 20U) ? &rxb[1] : nullptr);
        if (pa && pb) {
          std::memcpy(rec08, pa, 16U);
          std::memcpy(rec08 + 16U, pb, 19U);
          gotRec08 = true;
        }
      }
    }
  }
  if (!gotRec08) {
    uint8_t unmasked512[512]{};
    if (readValidatedCim512BackupOver23(isotp, sleepFn, unmasked512, &r.error, nullptr)) {
      uint8_t actLen = 0U;
      gotRec08 = cim_nvm_read_record(unmasked512, CIM_NVM_REC_ID_08, rec08, sizeof(rec08), &actLen) && (actLen >= 10U);
    }
  }
  if (!gotRec08) {
    r.error = "Could not read Donor Car immobilizer key record — keep Donor Key in ON and retry.";
    return r;
  }

  uint8_t liveIde[4]{};
  if (!readLiveIsmCoilIde4(isotp, liveIde, nullptr, nullptr)) {
    std::memcpy(liveIde, &rec08[6], 4U);
  }

  gd_studio::SavedSharedKeyProfile prof{};
  prof.magic    = 0x4B53U;
  prof.version  = 1U;
  prof.slotHint = 2U;
  std::strncpy(prof.donorVin, gateState.profile_vin, 17U);
  prof.donorVin[17] = '\0';
  std::memcpy(prof.ide, liveIde, 4U);
  std::memcpy(prof.isk, &rec08[0], 6U);
  prof.crc16 = gd_studio::computeRegCrc16Ccitt(reinterpret_cast<const uint8_t *>(&prof), 32U);

  if (!validateSavedDonorKeyProfile(prof)) {
    r.error = "Donor Car returned blank key credentials — verify a working key is turned to ON.";
    return r;
  }

  std::memcpy(r.detected_ide, liveIde, 4U);
  r.saved_donor = prof;
  r.ok          = true;
  const char *vinTail4 = (std::strlen(prof.donorVin) >= 17U) ? (prof.donorVin + 13) : "CAR1";
  r.ui_prompt   = std::string("Copied Saved Key (VIN ...") + vinTail4 + ") — connect to Target Car to pair.";
  return r;
}

GuidedKeyWizardResult executeShareKeyStep2PrepareTargetSwap(const LiveVehicleGateState &gateState,
                                                            const IsotpTransceiveFn &isotp,
                                                            const SeedKeySolverFn &keySolver,
                                                            const SleepMsFn &sleepFn,
                                                            const SaveCimBackupFn &saveBackupFn,
                                                            const gd_studio::SavedSharedKeyProfile &donorKey) {
  GuidedKeyWizardResult r{};
  if (!validateSavedDonorKeyProfile(donorKey)) {
    r.error = "No Saved Donor Key found — run 'Step 1: Copy Key From Donor Car' first.";
    return r;
  }

  LiveVehicleGateReq gateReq{};
  gateReq.target_bus       = 0U;
  gateReq.target_tx_id     = 0x245U;
  gateReq.target_rx_id     = 0x645U;
  gateReq.require_ign_on   = true;
  gateReq.require_car_read = true;

  const LiveVehicleGateVerdict gv = evaluateLiveVehicleReady(gateReq, gateState, isotp);
  if (!gv.ok) {
    r.error = gv.ui_message;
    return r;
  }

  {
    const uint8_t qF7[2] = { 0x1AU, gd_studio::kGunkOptDid };
    std::vector<uint8_t> rx;
    uint8_t nrc = 0U;
    if (!isotp(0U, 0x245U, 0x645U, qF7, 2U, rx, &nrc, 550U) ||
        rx.size() < (2U + sizeof(gd_studio::GunkModOptionBlock)) ||
        !gd_studio::validateGunkOptionBlock(&rx[2], rx.size() - 2U, nullptr)) {
      r.error = "Install Custom Upgrade on Target Car's Steering Lock & Keys (CIM) first to enable 5-Car Key Sharing.";
      return r;
    }
  }

  bool ignOn = false, keyMarried = false;
  (void)probeCimKeyAndIgnLive(isotp, ignOn, keyMarried);
  if (!ignOn || !keyMarried) {
    r.error = "Insert Target Car's working Key #1 and turn to ON first.";
    return r;
  }

  uint8_t raw512[512]{};
  std::string bakErr;
  if (!readValidatedCim512BackupOver23(isotp, sleepFn, raw512, &bakErr, keySolver)) {
    r.error = bakErr.empty() ? "Failed reading Target Car Key & Immobilizer Backup." : bakErr;
    return r;
  }
  if (!saveBackupFn || !saveBackupFn(raw512, gateState.profile_vin, r.backup_note)) {
    r.error = "Could not save Target Car Key & Immobilizer Backup to internal vault.";
    return r;
  }
  r.backup_saved  = true;
  r.ism_gate_held = sendCimKeySwapHoldCmd(isotp, true, 90U);
  if (!r.ism_gate_held) {
    r.error = "Target CIM did not enter Key-Swap Gate Hold mode — keep Key #1 in ON and retry.";
    return r;
  }

  const char *vinTail4 = (std::strlen(donorKey.donorVin) >= 17U) ? (donorKey.donorVin + 13) : "CAR1";
  r.saved_donor = donorKey;
  r.ok          = true;
  r.ui_prompt   = std::string("Remove Target Key #1. Insert Saved Key (VIN ...") + vinTail4 +
                  ") and turn to ON (Starter is safely disabled), then tap PAIR KEY.";
  return r;
}

GuidedKeyWizardResult executeShareKeyStep3CommitSwappedDonorKey(const LiveVehicleGateState &gateState,
                                                                const IsotpTransceiveFn &isotp,
                                                                const SeedKeySolverFn &keySolver,
                                                                const SleepMsFn &sleepFn,
                                                                const gd_studio::SavedSharedKeyProfile &donorKey,
                                                                uint8_t preferredSlot2To5) {
  GuidedKeyWizardResult r{};
  if (!validateSavedDonorKeyProfile(donorKey)) {
    (void)sendCimKeySwapHoldCmd(isotp, false, 0U);
    r.error = "Invalid Saved Donor Key profile — copy Donor Key again in Step 1.";
    return r;
  }

  LiveVehicleGateReq gateReq{};
  gateReq.target_bus       = 0U;
  gateReq.target_tx_id     = 0x245U;
  gateReq.target_rx_id     = 0x645U;
  gateReq.require_ign_on   = true;
  gateReq.require_car_read = true;

  const LiveVehicleGateVerdict gv = evaluateLiveVehicleReady(gateReq, gateState, isotp);
  if (!gv.ok) {
    (void)sendCimKeySwapHoldCmd(isotp, false, 0U);
    r.error = gv.ui_message;
    return r;
  }

  if (!unlockGmlan27WithDelay37(0U, 0x245U, 0x645U, 0x0365U, 0U, isotp, keySolver, sleepFn, &r.error)) {
    (void)sendCimKeySwapHoldCmd(isotp, false, 0U);
    return r;
  }
  if (sleepFn) sleepFn(12U);

  if (!readLiveIsmCoilIde4(isotp, r.detected_ide, nullptr, nullptr) ||
      std::memcmp(r.detected_ide, donorKey.ide, 4U) != 0) {
    const char *vinTail4 = (std::strlen(donorKey.donorVin) >= 17U) ? (donorKey.donorVin + 13) : "CAR1";
    r.error = std::string("Inserted key does not match Saved Key (VIN ...") + vinTail4 +
              ") — swap in the Donor Key, turn to ON, and tap PAIR KEY.";
    return r;
  }

  gd_studio::Cim5IskSlot slots4[4];
  gd_studio::initEmptyCim5IskSlots(slots4);
  {
    std::vector<uint8_t> rx;
    uint8_t nrc = 0U;
    const uint8_t qF9[2] = { 0x1AU, gd_studio::kGunk5IskDidLo };
    if (isotp(0U, 0x245U, 0x645U, qF9, 2U, rx, &nrc, 600U) && rx.size() >= 22U && rx[0] == 0x5AU) {
      std::memcpy(&slots4[0], &rx[2], 20U);
    }
    if (sleepFn) sleepFn(12U);
    const uint8_t qFa[2] = { 0x1AU, gd_studio::kGunk5IskDidHi };
    if (isotp(0U, 0x245U, 0x645U, qFa, 2U, rx, &nrc, 600U) && rx.size() >= 22U && rx[0] == 0x5AU) {
      std::memcpy(&slots4[2], &rx[2], 20U);
    }
  }

  int chosenIdx = -1;
  for (int i = 0; i < 4; ++i) {
    if (gd_studio::isCim5IskSlotPopulated(slots4[i]) &&
        std::memcmp(slots4[i].ide, donorKey.ide, 4U) == 0) {
      chosenIdx = i;
      break;
    }
  }
  if (chosenIdx < 0 && preferredSlot2To5 >= 2U && preferredSlot2To5 <= 5U) {
    chosenIdx = static_cast<int>(preferredSlot2To5) - 2;
  }
  if (chosenIdx < 0) {
    for (int i = 0; i < 4; ++i) {
      if (!gd_studio::isCim5IskSlotPopulated(slots4[i])) {
        chosenIdx = i;
        break;
      }
    }
  }
  if (chosenIdx < 0) chosenIdx = 0;

  std::memcpy(slots4[chosenIdx].ide, donorKey.ide, 4U);
  std::memcpy(slots4[chosenIdx].isk, donorKey.isk, 6U);

  const bool isHiBank   = (chosenIdx >= 2);
  const uint8_t targetDid = isHiBank ? gd_studio::kGunk5IskDidHi : gd_studio::kGunk5IskDidLo;
  uint8_t wrPdu[22]{};
  wrPdu[0] = 0x3BU;
  wrPdu[1] = targetDid;
  std::memcpy(&wrPdu[2], isHiBank ? &slots4[2] : &slots4[0], 20U);

  std::vector<uint8_t> wrRx;
  uint8_t wrNrc = 0U;
  const bool wrOk = isotp(0U, 0x245U, 0x645U, wrPdu, sizeof(wrPdu), wrRx, &wrNrc, 900U) &&
                    wrRx.size() >= 2U && wrRx[0] == 0x7BU && wrRx[1] == targetDid;
  if (!wrOk) {
    (void)sendCimKeySwapHoldCmd(isotp, false, 0U);
    r.error = "Target CIM rejected Shared Key slot write.";
    return r;
  }

  if (sleepFn) sleepFn(12U);
  const uint8_t rdChk[2] = { 0x1AU, targetDid };
  std::vector<uint8_t> chkRx;
  if (!isotp(0U, 0x245U, 0x645U, rdChk, 2U, chkRx, &wrNrc, 600U) ||
      chkRx.size() < 22U || chkRx[0] != 0x5AU ||
      std::memcmp(&chkRx[2], &wrPdu[2], 20U) != 0) {
    (void)sendCimKeySwapHoldCmd(isotp, false, 0U);
    r.error = "Shared Key slot readback verification failed.";
    return r;
  }

  (void)sendCimKeySwapHoldCmd(isotp, false, 0U);

  (void)gunkFastReadCarAndManifest(nullptr, isotp, keySolver, sleepFn, gateState.live_vbat_mv, false, true);

  r.ok            = true;
  r.assigned_slot = static_cast<uint8_t>(chosenIdx + 2);
  r.saved_donor   = donorKey;
  const char *vinTail4 = (std::strlen(donorKey.donorVin) >= 17U) ? (donorKey.donorVin + 13) : "CAR1";
  char pbuf[160];
  std::snprintf(pbuf, sizeof(pbuf),
                "Shared Key (VIN ...%s) Paired to Slot #%u & Verified! Works on both cars.",
                vinTail4, static_cast<unsigned>(r.assigned_slot));
  r.ui_prompt = pbuf;
  return r;
}

#if defined(_WIN32)
std::string wideToUtf8Str(const std::wstring &w) {
  if (w.empty()) return {};
  const int need = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                                       nullptr, 0, nullptr, nullptr);
  if (need <= 0) return {};
  std::string out(static_cast<size_t>(need), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                      out.data(), need, nullptr, nullptr);
  return out;
}

std::wstring utf8ToWideStr(const std::string &s) {
  if (s.empty()) return {};
  const int need = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  if (need <= 0) return {};
  std::wstring out(static_cast<size_t>(need), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), need);
  return out;
}

static void createDirRecursiveW(const std::wstring &dir) {
  if (dir.empty()) return;
  const int rc = SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
  if (rc == ERROR_SUCCESS || rc == ERROR_ALREADY_EXISTS) return;
  size_t pos = 0U;
  while ((pos = dir.find_first_of(L"\\/", pos + 1U)) != std::wstring::npos) {
    const std::wstring sub = dir.substr(0U, pos);
    if (sub.size() > 2U) CreateDirectoryW(sub.c_str(), nullptr);
  }
  CreateDirectoryW(dir.c_str(), nullptr);
}

std::wstring getWindowsExeDirW() {
  wchar_t modPath[MAX_PATH]{};
  const DWORD n = GetModuleFileNameW(nullptr, modPath, MAX_PATH);
  if (n == 0U || n >= MAX_PATH) return L".";
  std::wstring dir(modPath, n);
  const size_t sl = dir.find_last_of(L"\\/");
  if (sl != std::wstring::npos) dir.resize(sl);
  return dir;
}

bool isWindowsPortableModeActive(std::wstring *outPortableDir) {
  const std::wstring pdir = getWindowsExeDirW() + L"\\portable_data";
  const DWORD attr = GetFileAttributesW(pdir.c_str());
  if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0U) {
    if (outPortableDir) *outPortableDir = pdir;
    return true;
  }
  return false;
}

std::wstring getWindowsGunkSuiteRootDir(bool createDirs) {
  wchar_t envRoot[MAX_PATH]{};
  if (GetEnvironmentVariableW(L"GUNKSUITE_ROOT", envRoot, MAX_PATH) > 0 && envRoot[0] != L'\0') {
    std::wstring er(envRoot);
    while (!er.empty() && (er.back() == L'\\' || er.back() == L'/')) er.pop_back();
    if (createDirs) createDirRecursiveW(er);
    return er;
  }
  std::wstring portableDir;
  if (isWindowsPortableModeActive(&portableDir)) {
    if (createDirs) createDirRecursiveW(portableDir);
    return portableDir;
  }
  wchar_t localApp[MAX_PATH]{};
  if (!SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, localApp)) ||
      localApp[0] == L'\0') {
    GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, MAX_PATH);
  }
  if (localApp[0] == L'\0') {
    std::wstring fallback = getWindowsExeDirW() + L"\\GunkSuite";
    if (createDirs) createDirRecursiveW(fallback);
    return fallback;
  }
  std::wstring root = std::wstring(localApp) + L"\\GunkSuite";
  if (createDirs) createDirRecursiveW(root);
  return root;
}

std::wstring getWindowsVaultOriginalsDir(bool createDirs) {
  std::wstring d = getWindowsGunkSuiteRootDir(createDirs) + L"\\vault_originals";
  if (createDirs) createDirRecursiveW(d);
  return d;
}

std::wstring getWindowsVaultOriginalsCardDir(bool createDirs) {
  std::wstring d = getWindowsVaultOriginalsDir(createDirs) + L"\\card";
  if (createDirs) createDirRecursiveW(d);
  return d;
}

std::wstring getWindowsVaultOriginalsCalDir(bool createDirs) {
  std::wstring d = getWindowsVaultOriginalsDir(createDirs) + L"\\calibrations";
  if (createDirs) createDirRecursiveW(d);
  return d;
}

std::wstring getWindowsVaultOriginalsSecDir(bool createDirs) {
  std::wstring d = getWindowsVaultOriginalsDir(createDirs) + L"\\security";
  if (createDirs) createDirRecursiveW(d);
  return d;
}

std::wstring getWindowsWorkingTech2Dir(bool createDirs) {
  std::wstring d = getWindowsGunkSuiteRootDir(createDirs) + L"\\tech2_work";
  if (createDirs) createDirRecursiveW(d);
  return d;
}

std::wstring getWindowsWorkingTech2BinPath(bool createDirs) {
  return getWindowsWorkingTech2Dir(createDirs) + L"\\gunk_tech2_work.bin";
}

std::wstring getWindowsWorkingTech2CowPath(bool createDirs) {
  return getWindowsWorkingTech2Dir(createDirs) + L"\\gunk_tech2_work.cow";
}

std::wstring getWindowsWorkingTech2Boot256kPath(bool createDirs) {
  return getWindowsWorkingTech2Dir(createDirs) + L"\\boot256k_work.bin";
}

std::wstring getWindowsGunkSuiteVaultDir(bool createDirs) {
  std::wstring d = getWindowsGunkSuiteRootDir(createDirs) + L"\\vault";
  if (createDirs) createDirRecursiveW(d);
  return d;
}

std::wstring getWindowsGunkSuiteSpsCacheDir(bool createDirs) {
  std::wstring d = getWindowsGunkSuiteRootDir(createDirs) + L"\\sps_cache";
  if (createDirs) createDirRecursiveW(d);
  return d;
}

std::wstring getWindowsGunkSuiteBackupsDir(bool createDirs) {
  std::wstring d = getWindowsGunkSuiteRootDir(createDirs) + L"\\backups";
  if (createDirs) createDirRecursiveW(d);
  return d;
}

std::wstring getWindowsGunkSuiteFirmwareDir(bool createDirs) {
  std::wstring d = getWindowsGunkSuiteRootDir(createDirs) + L"\\firmware";
  if (createDirs) createDirRecursiveW(d);
  return d;
}

namespace {

struct ZipEntryMeta {
  std::string arcName;
  uint32_t    crc32       = 0U;
  uint32_t    size        = 0U;
  uint32_t    localOffset = 0U;
  bool        isDir       = false;
};

static inline void zipWriteLe16(FILE *fp, uint16_t v) {
  const uint8_t b[2] = { static_cast<uint8_t>(v & 0xFFU), static_cast<uint8_t>((v >> 8U) & 0xFFU) };
  std::fwrite(b, 1U, 2U, fp);
}

static inline void zipWriteLe32(FILE *fp, uint32_t v) {
  const uint8_t b[4] = {
    static_cast<uint8_t>(v & 0xFFU),
    static_cast<uint8_t>((v >> 8U) & 0xFFU),
    static_cast<uint8_t>((v >> 16U) & 0xFFU),
    static_cast<uint8_t>((v >> 24U) & 0xFFU)
  };
  std::fwrite(b, 1U, 4U, fp);
}

static bool zipAddBufferEntry(FILE *fp, std::vector<ZipEntryMeta> &entries,
                              const std::string &arcName, const uint8_t *data, uint32_t len, bool isDir) {
  const long off = std::ftell(fp);
  if (off < 0L) return false;
  const uint32_t crc = (data && len > 0U) ? crc32Ieee(data, len) : 0U;

  // Local file header (0x04034B50, store method 0)
  zipWriteLe32(fp, 0x04034B50UL);
  zipWriteLe16(fp, 20U);
  zipWriteLe16(fp, 0x0800U); // UTF-8 filename bit
  zipWriteLe16(fp, 0U);      // STORE
  zipWriteLe16(fp, 0x0000U);
  zipWriteLe16(fp, 0x599FU); // 2026-12-31
  zipWriteLe32(fp, crc);
  zipWriteLe32(fp, len);
  zipWriteLe32(fp, len);
  zipWriteLe16(fp, static_cast<uint16_t>(arcName.size()));
  zipWriteLe16(fp, 0U);
  std::fwrite(arcName.data(), 1U, arcName.size(), fp);
  if (data && len > 0U) {
    if (std::fwrite(data, 1U, len, fp) != len) return false;
  }

  ZipEntryMeta m{};
  m.arcName     = arcName;
  m.crc32       = crc;
  m.size        = len;
  m.localOffset = static_cast<uint32_t>(off);
  m.isDir       = isDir;
  entries.push_back(std::move(m));
  return true;
}

static bool zipAddDiskFileEntry(FILE *fp, std::vector<ZipEntryMeta> &entries,
                                const std::wstring &diskPath, const std::string &arcName) {
  FILE *in = _wfopen(diskPath.c_str(), L"rb");
  if (!in) return false;
  if (std::fseek(in, 0, SEEK_END) != 0) { std::fclose(in); return false; }
  const long sz = std::ftell(in);
  if (sz < 0L || sz > 64L * 1024L * 1024L) { std::fclose(in); return false; }
  std::fseek(in, 0, SEEK_SET);
  std::vector<uint8_t> buf(static_cast<size_t>(sz));
  if (sz > 0L && std::fread(buf.data(), 1U, buf.size(), in) != buf.size()) {
    std::fclose(in);
    return false;
  }
  std::fclose(in);
  return zipAddBufferEntry(fp, entries, arcName, buf.empty() ? nullptr : buf.data(),
                           static_cast<uint32_t>(buf.size()), false);
}

static bool zipFinalizeArchive(FILE *fp, const std::vector<ZipEntryMeta> &entries) {
  const long cdStart = std::ftell(fp);
  if (cdStart < 0L) return false;
  for (const auto &e : entries) {
    zipWriteLe32(fp, 0x02014B50UL);
    zipWriteLe16(fp, 20U);
    zipWriteLe16(fp, 20U);
    zipWriteLe16(fp, 0x0800U);
    zipWriteLe16(fp, 0U);
    zipWriteLe16(fp, 0x0000U);
    zipWriteLe16(fp, 0x599FU);
    zipWriteLe32(fp, e.crc32);
    zipWriteLe32(fp, e.size);
    zipWriteLe32(fp, e.size);
    zipWriteLe16(fp, static_cast<uint16_t>(e.arcName.size()));
    zipWriteLe16(fp, 0U);
    zipWriteLe16(fp, 0U);
    zipWriteLe16(fp, 0U);
    zipWriteLe16(fp, 0U);
    zipWriteLe32(fp, e.isDir ? 0x10UL : 0x20UL);
    zipWriteLe32(fp, e.localOffset);
    std::fwrite(e.arcName.data(), 1U, e.arcName.size(), fp);
  }
  const long cdEnd = std::ftell(fp);
  if (cdEnd < cdStart) return false;
  zipWriteLe32(fp, 0x06054B50UL);
  zipWriteLe16(fp, 0U);
  zipWriteLe16(fp, 0U);
  zipWriteLe16(fp, static_cast<uint16_t>(entries.size()));
  zipWriteLe16(fp, static_cast<uint16_t>(entries.size()));
  zipWriteLe32(fp, static_cast<uint32_t>(cdEnd - cdStart));
  zipWriteLe32(fp, static_cast<uint32_t>(cdStart));
  zipWriteLe16(fp, 0U);
  return true;
}

static bool fileExistsW(const std::wstring &p) {
  const DWORD a = GetFileAttributesW(p.c_str());
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0U;
}

static bool isForbiddenCleanShareableAsset(const std::wstring &fnLower) {
  if (fnLower.find(L".gbf") != std::wstring::npos ||
      fnLower.find(L".gpack") != std::wstring::npos ||
      fnLower.find(L".cow") != std::wstring::npos ||
      fnLower.find(L"tech2") != std::wstring::npos ||
      fnLower.find(L"93lc66a") != std::wstring::npos ||
      fnLower.find(L"sec_vault") != std::wstring::npos ||
      fnLower.find(L"sec_tables") != std::wstring::npos ||
      fnLower.find(L"known_isks") != std::wstring::npos) {
    return true;
  }
  return false;
}

} // namespace

bool buildPortableSuiteZip(const std::wstring &outZipPath, bool cleanShareable, std::wstring &outSummary) {
  if (outZipPath.empty()) {
    outSummary = L"Missing target .zip output path.";
    return false;
  }
  const size_t sl = outZipPath.find_last_of(L"\\/");
  if (sl != std::wstring::npos) createDirRecursiveW(outZipPath.substr(0, sl));

  FILE *fp = _wfopen(outZipPath.c_str(), L"wb");
  if (!fp) {
    outSummary = L"Could not open output .zip file for writing: " + outZipPath;
    return false;
  }

  std::vector<ZipEntryMeta> entries;
  const std::wstring exeDir = getWindowsExeDirW();

  auto findCompanion = [&](const wchar_t *primaryName, const wchar_t *fallbackName) -> std::wstring {
    const std::wstring cands[] = {
      exeDir + L"\\" + primaryName,
      exeDir + L"\\..\\build\\" + primaryName,
      exeDir + L"\\..\\dist\\" + primaryName,
      fallbackName ? (exeDir + L"\\" + fallbackName) : L"",
      fallbackName ? (exeDir + L"\\..\\build\\" + fallbackName) : L"",
    };
    for (const auto &c : cands) {
      if (!c.empty() && fileExistsW(c)) return c;
    }
    return {};
  };

  const std::wstring suiteExe = findCompanion(L"GunkDongleSuite_9440.exe", L"DongleSuite93BLS.exe");
  if (suiteExe.empty() || !zipAddDiskFileEntry(fp, entries, suiteExe, "GunkDongleSuite_9440.exe")) {
    std::fclose(fp);
    outSummary = L"GunkDongleSuite_9440.exe not found alongside build/dist folder.";
    return false;
  }

  const std::wstring g68Exe = findCompanion(L"Gunk68K.exe", nullptr);
  if (!g68Exe.empty()) {
    (void)zipAddDiskFileEntry(fp, entries, g68Exe, "Gunk68K.exe");
  }
  const std::wstring j2534Dll = findCompanion(L"GunkDongleJ2534.dll", nullptr);
  if (!j2534Dll.empty()) {
    (void)zipAddDiskFileEntry(fp, entries, j2534Dll, "GunkDongleJ2534.dll");
  }
  const std::wstring dpduDll = findCompanion(L"GunkDongleDPDU.dll", nullptr);
  if (!dpduDll.empty()) {
    (void)zipAddDiskFileEntry(fp, entries, dpduDll, "GunkDongleDPDU.dll");
  }

  // Always create portable_data/ directory skeleton so unzipping enables Portable Mode automatically!
  static const char *const kDirs[] = {
    "portable_data/",
    "portable_data/sps_cache/",
    "portable_data/tech2/",
    "portable_data/vault/",
    "portable_data/backups/",
    "portable_data/firmware/",
  };
  for (const char *d : kDirs) {
    (void)zipAddBufferEntry(fp, entries, d, nullptr, 0U, true);
  }

  static constexpr char kPortableNote[] =
      "Gunk Dongle Suite (9440 & 9460 Platform Edition) — Portable Mode Active\r\n"
      "Because 'portable_data/' sits beside GunkDongleSuite_9440.exe and Gunk68K.exe,\r\n"
      "all Background Calibrator calibration caches, working 68K .cow overlays, offline $27\r\n"
      "security vaults, and 512 B 93LC66A EEPROM backups stay inside this folder.\r\n";
  (void)zipAddBufferEntry(fp, entries, "portable_data/PORTABLE_README.txt",
                          reinterpret_cast<const uint8_t *>(kPortableNote),
                          static_cast<uint32_t>(sizeof(kPortableNote) - 1U), false);

  // Bundle clean-room ESP32-C6 / ESP32-P4 .bin firmware images if available locally
  const std::wstring fwDirs[] = {
    getWindowsGunkSuiteFirmwareDir(false),
    exeDir + L"\\firmware",
    exeDir + L"\\..\\..\\GunkDong\\binaries",
    exeDir + L"\\..\\..\\GunkDiag\\binaries",
  };
  std::vector<std::string> addedArcNames;
  auto addDirMatching = [&](const std::wstring &dirW, const std::string &arcPrefix, bool filterClean) {
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dirW + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
      if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U) continue;
      std::wstring fn(fd.cFileName);
      std::wstring fnLo = fn;
      std::transform(fnLo.begin(), fnLo.end(), fnLo.begin(), ::towlower);
      if (filterClean && isForbiddenCleanShareableAsset(fnLo)) continue;
      const std::string arc = arcPrefix + wideToUtf8Str(fn);
      if (std::find(addedArcNames.begin(), addedArcNames.end(), arc) != addedArcNames.end()) continue;
      if (zipAddDiskFileEntry(fp, entries, dirW + L"\\" + fn, arc)) {
        addedArcNames.push_back(arc);
      }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
  };

  for (const auto &fd : fwDirs) {
    addDirMatching(fd, "portable_data/firmware/", true);
  }

  // Personal Full Portable USB mode: optionally bundle user's local imported GBFs, working tech2, and vault
  if (!cleanShareable) {
    addDirMatching(getWindowsGunkSuiteSpsCacheDir(false), "portable_data/sps_cache/", false);
    addDirMatching(getWindowsWorkingTech2Dir(false),      "portable_data/tech2/",     false);
    addDirMatching(getWindowsGunkSuiteVaultDir(false),    "portable_data/vault/",     false);
    addDirMatching(getWindowsGunkSuiteBackupsDir(false),  "portable_data/backups/",   false);
  }

  const bool ok = zipFinalizeArchive(fp, entries);
  std::fclose(fp);
  if (!ok) {
    outSummary = L"Failed finalizing PKZIP central directory.";
    return false;
  }

  wchar_t sbuf[256];
  swprintf(sbuf, 256, L"Created %ls portable bundle (%zu entries) -> %ls",
           cleanShareable ? L"Clean Shareable" : L"Personal Full USB",
           entries.size(), outZipPath.c_str());
  outSummary = sbuf;
  return true;
}
#endif

// ============================================================================
// 8. Brick-Proof Dual-OTA Firmware Image Validator & Host COBS Updater
// ============================================================================
bool validateEspFirmwareImage(const uint8_t *fwBytes,
                              size_t fwLen,
                              uint16_t expectedChipId,
                              std::string *outErr) {
  auto fail = [&](const char *msg) -> bool {
    if (outErr) *outErr = msg;
    return false;
  };
  if (!fwBytes || fwLen < 4096U) {
    return fail("Firmware image is empty or smaller than 4 KB.");
  }
  const size_t maxAllowed = (expectedChipId == GD_ESP_CHIP_ID_C6) ? 1376256U : 6553600U;
  if (fwLen > maxAllowed) {
    return fail((expectedChipId == GD_ESP_CHIP_ID_C6)
                  ? "Firmware exceeds 1.31 MB ESP32-C6 Dual-OTA slot capacity (use GunkDong.ino.bin / Update.bin, not FullFlash_0x0.bin)."
                  : "Firmware exceeds 6.25 MB ESP32-P4 Dual-OTA slot capacity (use GunkDiag.ino.bin / Update.bin, not FullFlash_0x0.bin).");
  }
  if (fwBytes[0] != GD_ESP_IMAGE_MAGIC) {
    return fail("Invalid ESP firmware header magic (expected 0xE9).");
  }
  const uint8_t segCount = fwBytes[1];
  if (segCount == 0U || segCount > 16U) {
    return fail("Invalid ESP firmware segment count (expected 1..16).");
  }
  const uint16_t chipId = static_cast<uint16_t>(fwBytes[12]) |
                          (static_cast<uint16_t>(fwBytes[13]) << 8U);
  if (chipId != expectedChipId) {
    if (chipId == GD_ESP_CHIP_ID_P4 && expectedChipId == GD_ESP_CHIP_ID_C6) {
      return fail("Wrong target MCU: selected file is an ESP32-P4 Handheld binary, not an ESP32-C6 Dongle binary.");
    }
    if (chipId == GD_ESP_CHIP_ID_C6 && expectedChipId == GD_ESP_CHIP_ID_P4) {
      return fail("Wrong target MCU: selected file is an ESP32-C6 Dongle binary, not an ESP32-P4 Handheld binary.");
    }
    return fail("Firmware MCU chip_id does not match target hardware.");
  }
  const uint8_t hashAppended = fwBytes[23];
  if (hashAppended > 1U) {
    return fail("Malformed ESP image header (hash_appended flag invalid).");
  }
  if (hashAppended == 1U) {
    if (fwLen <= 64U) {
      return fail("Truncated ESP image (missing appended SHA-256).");
    }
    uint8_t calcSha[32]{};
    sha256Compute(fwBytes, fwLen - 32U, calcSha);
    if (std::memcmp(calcSha, fwBytes + (fwLen - 32U), 32U) != 0) {
      return fail("Corrupt or merged firmware file: ESP-IDF trailing SHA-256 check failed.");
    }
  }
  return true;
}

bool runHostDongleFwOtaCobs(const CobsRpcExchangeFn &rpc,
                            const CobsSendNoReplyFn &sendNoReply,
                            bool isBleLink,
                            uint16_t bleMtu,
                            const uint8_t *fwBytes,
                            uint32_t fwLen,
                            uint8_t commitFlags,
                            const SpsProgressFn &progressFn,
                            HostFwOtaStats &outStats) {
  outStats = {};
  if (!rpc) {
    outStats.error = "No active USB or Bluetooth connection to GunkDong.";
    return false;
  }
  if (!validateEspFirmwareImage(fwBytes, fwLen, GD_ESP_CHIP_ID_C6, &outStats.error)) {
    outStats.final_status = GD_OTA_ERR_BAD_HDR;
    return false;
  }

  outStats.image_crc32 = crc32Ieee(fwBytes, fwLen);
  sha256Compute(fwBytes, fwLen, outStats.image_sha256);

  // 1. Query Dual-OTA partition readiness & active boot slot
  {
    uint8_t rspCmd = 0U;
    std::vector<uint8_t> rsp;
    if (!rpc(GD_CMD_FW_OTA_QUERY, nullptr, 0U, rspCmd, rsp, 2000U) ||
        rspCmd != GD_RSP_FW_OTA || rsp.size() < sizeof(GdFwOtaRsp)) {
      outStats.error = "Connected GunkDong does not support Dual-OTA yet (flash Dual-OTA v3.0.0 once over USB).";
      return false;
    }
    GdFwOtaRsp qr{};
    std::memcpy(&qr, rsp.data(), sizeof(qr));
    outStats.prev_slot     = qr.running_slot;
    outStats.target_slot   = qr.target_slot;
    outStats.slot_capacity = qr.slot_capacity;
    if (qr.slot_capacity < fwLen || qr.target_slot == 0xFFU) {
      outStats.final_status = GD_OTA_ERR_NO_PART;
      outStats.error        = "GunkDong lacks inactive Dual-OTA slot capacity (requires custom 4 MB Dual-OTA partition table).";
      return false;
    }
  }

  if (progressFn) {
    progressFn(2, isBleLink ? "Preparing Dongle Bluetooth Firmware Update..."
                            : "Preparing Dongle USB Firmware Update...");
  }

  // 2. Begin OTA session on inactive slot
  static uint8_t s_otaSessSeq = 0x20U;
  const uint8_t sessId = ++s_otaSessSeq ? s_otaSessSeq : (++s_otaSessSeq);
  {
    GdFwOtaBeginReq breq{};
    breq.session_id     = sessId;
    breq.flags          = 0U;
    breq.target_chip_id = GD_ESP_CHIP_ID_C6;
    breq.total_bytes    = fwLen;
    breq.image_crc32    = outStats.image_crc32;
    std::memcpy(breq.image_sha256, outStats.image_sha256, 32U);

    uint8_t rspCmd = 0U;
    std::vector<uint8_t> rsp;
    if (!rpc(GD_CMD_FW_OTA_BEGIN, &breq, sizeof(breq), rspCmd, rsp, 4000U) ||
        rspCmd != GD_RSP_FW_OTA || rsp.size() < sizeof(GdFwOtaRsp)) {
      outStats.error = "Dongle did not acknowledge Firmware OTA start.";
      return false;
    }
    GdFwOtaRsp br{};
    std::memcpy(&br, rsp.data(), sizeof(br));
    if (br.status != GD_OTA_OK) {
      outStats.final_status = br.status;
      outStats.final_state  = br.state;
      outStats.error = (br.status == GD_OTA_ERR_CAN_BUSY)
                         ? "Cannot update dongle while a vehicle diagnostic or flash session is active."
                         : (std::string("Dongle rejected OTA start: ") + br.msg);
      return false;
    }
  }

  // 3. Stream firmware chunks (1024 B over USB; up to 480 B w/ 8-chunk sliding window over BLE 5.0)
  uint16_t chunkMax = 1024U;
  if (isBleLink) {
    if (bleMtu == 0U || bleMtu >= 512U) {
      chunkMax = 480U;
    } else {
      const uint16_t safeMtu = (bleMtu >= 128U) ? bleMtu : 128U;
      chunkMax = static_cast<uint16_t>((safeMtu - 32U) & ~15U);
      if (chunkMax < 64U) chunkMax = 64U;
      if (chunkMax > 480U) chunkMax = 480U;
    }
  }
  const uint8_t winMax = (isBleLink && sendNoReply) ? GD_BLKX_STAGE_BLE_WINDOW : 1U;

  uint32_t offset      = 0UL;
  uint16_t seq16       = 0U;
  uint8_t  inWin       = 0U;
  uint8_t  rewindTries = 0U;
  int      lastPct     = -1;

  std::vector<uint8_t> pkt(sizeof(GdFwOtaDataHdr) + chunkMax);
  while (offset < fwLen) {
    const uint16_t step   = static_cast<uint16_t>(std::min<uint32_t>(chunkMax, fwLen - offset));
    const bool     isZero = (offset == 0UL);
    const bool     isLast = ((offset + step) >= fwLen);
    ++inWin;
    const bool     needAck = isZero || isLast || (inWin >= winMax);

    GdFwOtaDataHdr dh{};
    dh.session_id = sessId;
    dh.flags      = needAck ? GD_OTA_DATA_FLG_ACK_NOW : 0U;
    dh.chunk_len  = step;
    dh.offset     = offset;
    dh.crc16      = crc16CcittFalse(fwBytes + offset, step);
    dh.seq16      = seq16++;
    std::memcpy(pkt.data(), &dh, sizeof(dh));
    std::memcpy(pkt.data() + sizeof(dh), fwBytes + offset, step);
    const uint16_t pktLen = static_cast<uint16_t>(sizeof(dh) + step);

    if (!needAck) {
      if (!sendNoReply(GD_CMD_FW_OTA_DATA, pkt.data(), pktLen)) {
        outStats.error = "Bluetooth transmit error during Dongle firmware stream.";
        return false;
      }
      offset += step;
      ++outStats.chunks_sent;
      outStats.bytes_staged = offset;
      continue;
    }

    inWin = 0U;
    uint8_t rspCmd = 0U;
    std::vector<uint8_t> rsp;
    if (!rpc(GD_CMD_FW_OTA_DATA, pkt.data(), pktLen, rspCmd, rsp, 3500U) ||
        rspCmd != GD_RSP_FW_OTA || rsp.size() < sizeof(GdFwOtaRsp)) {
      if (rewindTries < 6U) {
        ++rewindTries;
        // Query dongle's last contiguous written offset and resume cleanly
        if (rpc(GD_CMD_FW_OTA_QUERY, nullptr, 0U, rspCmd, rsp, 2000U) &&
            rspCmd == GD_RSP_FW_OTA && rsp.size() >= sizeof(GdFwOtaRsp)) {
          GdFwOtaRsp qr{};
          std::memcpy(&qr, rsp.data(), sizeof(qr));
          if (qr.state == GD_OTA_STATE_RECEIVING && qr.staged_bytes <= fwLen) {
            offset = qr.staged_bytes;
            continue;
          }
        }
      }
      outStats.error = "Timed out waiting for Dongle firmware chunk acknowledgment.";
      return false;
    }

    GdFwOtaRsp dr{};
    std::memcpy(&dr, rsp.data(), sizeof(dr));
    if (dr.status == GD_OTA_ERR_SEQ_OFFSET) {
      if (++rewindTries > 8U) {
        outStats.final_status = dr.status;
        outStats.error        = "Repeated packet loss during Dongle firmware stream — aborted safely (active firmware untouched).";
        return false;
      }
      offset = dr.staged_bytes;
      continue;
    }
    if (dr.status != GD_OTA_OK) {
      outStats.final_status = dr.status;
      outStats.final_state  = dr.state;
      outStats.error        = std::string("Dongle rejected firmware chunk: ") + dr.msg;
      return false;
    }

    rewindTries = 0U;
    offset += step;
    ++outStats.chunks_sent;
    outStats.bytes_staged = offset;

    if (progressFn) {
      const int pct = 5 + static_cast<int>((static_cast<uint64_t>(offset) * 85ULL) / fwLen);
      if (pct != lastPct) {
        lastPct = pct;
        const int streamPct = static_cast<int>((static_cast<uint64_t>(offset) * 100ULL) / fwLen);
        char msg[80];
        std::snprintf(msg, sizeof(msg), "Sending Dongle Firmware (%d%% — %lu / %lu KB)...",
                      streamPct,
                      static_cast<unsigned long>(offset / 1024UL),
                      static_cast<unsigned long>(fwLen / 1024UL));
        progressFn(pct, msg);
      }
    }
  }

  // 4. Commit: full physical NOR readback CRC-32 + SHA-256 verification BEFORE switching boot slots
  if (progressFn) {
    progressFn(93, "Verifying Dongle Flash Memory (SHA-256)...");
  }
  {
    GdFwOtaCommitReq creq{};
    creq.session_id     = sessId;
    creq.flags          = commitFlags;
    creq.expected_crc32 = outStats.image_crc32;
    std::memcpy(creq.expected_sha256, outStats.image_sha256, 32U);

    uint8_t rspCmd = 0U;
    std::vector<uint8_t> rsp;
    if (!rpc(GD_CMD_FW_OTA_COMMIT, &creq, sizeof(creq), rspCmd, rsp, 8000U) ||
        rspCmd != GD_RSP_FW_OTA || rsp.size() < sizeof(GdFwOtaRsp)) {
      outStats.error = "Timed out waiting for Dongle SHA-256 commit confirmation.";
      return false;
    }
    GdFwOtaRsp cr{};
    std::memcpy(&cr, rsp.data(), sizeof(cr));
    outStats.final_status = cr.status;
    outStats.final_state  = cr.state;
    if (cr.status != GD_OTA_OK) {
      outStats.error = std::string("Dongle SHA-256 verification failed (previous firmware kept safe): ") + cr.msg;
      return false;
    }
  }

  if (progressFn) {
    progressFn(100, "Dongle Firmware Verified & Updated!");
  }
  outStats.ok = true;
  return true;
}

} // namespace gunk_vtis
