/*
 * GunkSuite(TM) - Shared Portable Offline Virtual TIS, Auto-SAS & Offline GunkSPS Engine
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
  v.reason = "Valid 32 MB Tech 2 PCMCIA image.";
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
    outSummary.detail = "Security Access Granted (Offline Virtual TIS)";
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
    outSummary.detail = "Working Tech 2 card overlay is not open or < 16 MB.";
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
// 3. Offline GunkSPS Catalog, Cross-Flash Shield & Direct BLKX Stage-to-Flash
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

  for (const std::string &dir : searchDirsUtf8) {
    if (dir.empty()) continue;
    std::string base = dir;
    while (!base.empty() && (base.back() == '/' || base.back() == '\\')) base.pop_back();

    const std::string pApp1 = base + "/01_MOD6186_12842079AA.gbf";
    const std::string pLdr1 = base + "/02_MOD749_12789509AA.gbf";
    if (mod749Bytes.empty()) (void)readEntireFileUtf8(pLdr1.c_str(), mod749Bytes, 65536U);
    if (appBytes.empty())    (void)readEntireFileUtf8(pApp1.c_str(), appBytes, 524288U);
    if (!mod749Bytes.empty() && !appBytes.empty()) {
      foundDir = base;
      break;
    }
  }

  if (mod749Bytes.empty() || appBytes.empty()) {
    outCal.error = "Could not locate 01_MOD6186_12842079AA.gbf and 02_MOD749_12789509AA.gbf in local SPS cache.";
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

  bool firstSlice = true;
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
      if (!firstSlice && sleepFn) {
        sleepFn(12U); // GMLAN P3_client >= 12 ms gap between $23 slices
      }
      firstSlice = false;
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
  // GM v0x21 GBF files pad the final transfer block with 0xFF (up to 2048 B) so payLen >= sumLen.
  if (sumLen == 0UL || sumLen > payLen || (payLen - sumLen) > 2048UL) {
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
    uint32_t    allowedPns[8];
  };
  static const KnownIbusFamily kFamilies[] = {
    { "04_UEC", { 12783250UL, 12798092UL, 12762247UL, 12771438UL, 12799145UL, 0, 0, 0 } },
    { "05_REC", { 12772126UL, 12802267UL, 12762250UL, 12758450UL, 12781982UL, 0, 0, 0 } },
    { "16_ACC", { 12758248UL, 12772896UL, 12794630UL, 12765115UL, 12780212UL, 12804462UL, 0, 0 } },
    { "06_BCM", { 12779986UL, 12779987UL, 12798235UL, 12769702UL, 12759876UL, 12771036UL, 12784122UL, 12803121UL } },
    { "08_MIU", { 12763132UL, 12784999UL, 12806076UL, 12758905UL, 12769508UL, 12778290UL, 12802590UL, 0 } },
    { "17_DDM", { 12805707UL, 12798800UL, 12777211UL, 12757913UL, 12765421UL, 12798490UL, 0, 0 } },
    { "18_PDM", { 12758528UL, 12798800UL, 12777212UL, 12757914UL, 12765422UL, 12798490UL, 0, 0 } },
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
      for (uint32_t lp : livePns) {
        if (lp == 0UL) continue;
        if (lp == expectedAppPn) {
          v.allowed = true;
          v.reason  = "Verified matching hardware family for " + formatMechanicModuleTitle(targetTag, false) + ".";
          return v;
        }
        for (uint32_t ap : fam.allowedPns) {
          if (ap != 0UL && lp == ap) {
            // Extra year/generation guard for 16_ACC: 2003-2006 12758248CA vs 2007+ 12772896AA
            if (std::strcmp(targetTag, "16_ACC") == 0 && expectedAppPn == 12758248UL && lp == 12772896UL) {
              v.reason = "BLOCKED: 2007+ Climate Unit (12772896) cannot be cross-flashed with 2003-2006 12758248 software.";
              return v;
            }
            if (std::strcmp(targetTag, "16_ACC") == 0 && expectedAppPn == 12772896UL && lp == 12758248UL) {
              v.reason = "BLOCKED: 2003-2006 Climate Unit (12758248) cannot be cross-flashed with 2007+ 12772896 software.";
              return v;
            }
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
  std::wstring root = std::wstring(localApp) + L"\\GunkSuite";
  if (createDirs) createDirRecursiveW(root);
  return root;
}

std::wstring getWindowsWorkingTech2Dir(bool createDirs) {
  std::wstring d = getWindowsGunkSuiteRootDir(createDirs) + L"\\tech2";
  if (createDirs) createDirRecursiveW(d);
  return d;
}

std::wstring getWindowsWorkingTech2BinPath(bool createDirs) {
  return getWindowsWorkingTech2Dir(createDirs) + L"\\gunk_tech2_work.bin";
}

std::wstring getWindowsWorkingTech2CowPath(bool createDirs) {
  return getWindowsWorkingTech2Dir(createDirs) + L"\\gunk_tech2_work.cow";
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

  const std::wstring suiteExe = findCompanion(L"DongleSuite93BLS.exe", L"GunkDongleStudio.exe");
  if (suiteExe.empty() || !zipAddDiskFileEntry(fp, entries, suiteExe, "DongleSuite93BLS.exe")) {
    std::fclose(fp);
    outSummary = L"DongleSuite93BLS.exe not found alongside build/dist folder.";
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
      "Gunk Dongle 9-3NG & BLS Suite — Portable Mode Active\r\n"
      "Because 'portable_data/' sits beside DongleSuite93BLS.exe and Gunk68K.exe,\r\n"
      "all GunkSPS calibration caches, working Tech 2 .cow overlays, offline $27\r\n"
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

} // namespace gunk_vtis
