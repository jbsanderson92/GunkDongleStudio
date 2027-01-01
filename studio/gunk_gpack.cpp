/*
 * GunkSuite(TM) v3.0.0 — Portable Multi-Year Onboard Calibration Container (.gpack)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "gunk_gpack.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>

#include "cim_12842079_gunk_patches.h"
#include "gunk_boot_crc_guard.h"
#include "gunk_fw_patches.h"

#if defined(_WIN32)
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
  #include <filesystem>
#elif defined(__has_include)
  #if __has_include(<filesystem>) && !defined(ARDUINO)
    #include <filesystem>
    #define GPACK_HAS_STD_FS 1
  #endif
#endif
#if defined(_WIN32)
  #define GPACK_HAS_STD_FS 1
#endif

namespace gunk_gpack {

namespace {

static FILE *gpFopenUtf8(const char *pathUtf8, const char *mode) {
  if (!pathUtf8 || !mode) return nullptr;
#if defined(_WIN32)
  const int n = MultiByteToWideChar(CP_UTF8, 0, pathUtf8, -1, nullptr, 0);
  if (n <= 0) return nullptr;
  std::wstring wpath(static_cast<size_t>(n - 1), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, pathUtf8, -1, wpath.data(), n);
  wchar_t wmode[8]{};
  for (int i = 0; mode[i] != '\0' && i < 7; ++i) {
    wmode[i] = static_cast<wchar_t>(static_cast<unsigned char>(mode[i]));
  }
  return _wfopen(wpath.c_str(), wmode);
#else
  return std::fopen(pathUtf8, mode);
#endif
}

inline uint16_t rdLe16(const uint8_t *p) {
  return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8U));
}
inline uint32_t rdLe32(const uint8_t *p) {
  return static_cast<uint32_t>(p[0]) |
         (static_cast<uint32_t>(p[1]) << 8U) |
         (static_cast<uint32_t>(p[2]) << 16U) |
         (static_cast<uint32_t>(p[3]) << 24U);
}
inline uint32_t rdBe32(const uint8_t *p) {
  return (static_cast<uint32_t>(p[0]) << 24U) |
         (static_cast<uint32_t>(p[1]) << 16U) |
         (static_cast<uint32_t>(p[2]) << 8U) |
         static_cast<uint32_t>(p[3]);
}

// ============================================================================
// Clean-Room RFC-1951 Raw Deflate Decompressor (Stored / Fixed / Dynamic)
// ============================================================================
struct BitReader {
  const uint8_t *data = nullptr;
  size_t         len  = 0U;
  size_t         pos  = 0U;
  uint32_t       bitbuf = 0U;
  uint8_t        bitcnt = 0U;

  bool ensureBits(uint8_t n) {
    while (bitcnt < n) {
      if (pos >= len) return false;
      bitbuf |= (static_cast<uint32_t>(data[pos++]) << bitcnt);
      bitcnt = static_cast<uint8_t>(bitcnt + 8U);
    }
    return true;
  }

  bool readBits(uint8_t n, uint32_t &out) {
    if (n == 0U) { out = 0U; return true; }
    if (!ensureBits(n)) return false;
    out = bitbuf & ((1UL << n) - 1UL);
    bitbuf >>= n;
    bitcnt = static_cast<uint8_t>(bitcnt - n);
    return true;
  }

  void alignToByte() {
    const uint8_t drop = static_cast<uint8_t>(bitcnt & 7U);
    bitbuf >>= drop;
    bitcnt = static_cast<uint8_t>(bitcnt - drop);
  }

  bool readAlignedByte(uint8_t &out) {
    if (bitcnt >= 8U) {
      out = static_cast<uint8_t>(bitbuf & 0xFFU);
      bitbuf >>= 8U;
      bitcnt = static_cast<uint8_t>(bitcnt - 8U);
      return true;
    }
    if (pos >= len) return false;
    out = data[pos++];
    return true;
  }
};

struct HuffTable {
  static constexpr int kMaxBits = 15;
  static constexpr int kMaxSyms = 288;
  uint16_t count[kMaxBits + 1]{};
  uint16_t symbol[kMaxSyms]{};

  bool build(const uint8_t *lengths, int numSyms) {
    std::memset(count, 0, sizeof(count));
    std::memset(symbol, 0, sizeof(symbol));
    if (numSyms <= 0 || numSyms > kMaxSyms) return false;
    for (int i = 0; i < numSyms; ++i) {
      if (lengths[i] > kMaxBits) return false;
      count[lengths[i]]++;
    }
    if (count[0] == static_cast<uint16_t>(numSyms)) {
      return true;
    }
    int left = 1;
    for (int len = 1; len <= kMaxBits; ++len) {
      left <<= 1;
      left -= count[len];
      if (left < 0) return false; // Over-subscribed tree
    }
    uint16_t offs[kMaxBits + 1]{};
    offs[1] = 0U;
    for (int len = 1; len < kMaxBits; ++len) {
      offs[len + 1] = static_cast<uint16_t>(offs[len] + count[len]);
    }
    for (int sym = 0; sym < numSyms; ++sym) {
      if (lengths[sym] != 0U) {
        symbol[offs[lengths[sym]]++] = static_cast<uint16_t>(sym);
      }
    }
    return true;
  }

  bool decode(BitReader &br, int &outSym) const {
    int code = 0;
    int first = 0;
    int index = 0;
    for (int len = 1; len <= kMaxBits; ++len) {
      uint32_t bit = 0U;
      if (!br.readBits(1U, bit)) return false;
      code |= static_cast<int>(bit);
      const int c = count[len];
      if (code - c < first) {
        outSym = symbol[index + (code - first)];
        return true;
      }
      index += c;
      first += c;
      first <<= 1;
      code <<= 1;
    }
    return false;
  }
};

// Clean-Room LZ77 + RFC-1951 Fixed-Huffman / Stored-Block Raw Deflate Compressor
struct BitWriter {
  std::vector<uint8_t> out;
  uint32_t             bitbuf = 0U;
  uint8_t              bitcnt = 0U;

  void putBits(uint32_t val, uint8_t n) {
    bitbuf |= (val << bitcnt);
    bitcnt = static_cast<uint8_t>(bitcnt + n);
    while (bitcnt >= 8U) {
      out.push_back(static_cast<uint8_t>(bitbuf & 0xFFU));
      bitbuf >>= 8U;
      bitcnt = static_cast<uint8_t>(bitcnt - 8U);
    }
  }

  void putHuffMsb(uint16_t code, uint8_t n) {
    for (int i = static_cast<int>(n) - 1; i >= 0; --i) {
      putBits((code >> i) & 1U, 1U);
    }
  }

  void flushByteAlign() {
    if (bitcnt > 0U) {
      out.push_back(static_cast<uint8_t>(bitbuf & 0xFFU));
      bitbuf = 0U;
      bitcnt = 0U;
    }
  }
};

void emitFixedLit(BitWriter &bw, uint16_t sym) {
  if (sym <= 143U) {
    bw.putHuffMsb(static_cast<uint16_t>(0x30U + sym), 8U);
  } else if (sym <= 255U) {
    bw.putHuffMsb(static_cast<uint16_t>(0x190U + (sym - 144U)), 9U);
  } else if (sym <= 279U) {
    bw.putHuffMsb(static_cast<uint16_t>(sym - 256U), 7U);
  } else {
    bw.putHuffMsb(static_cast<uint16_t>(0xC0U + (sym - 280U)), 8U);
  }
}

void emitFixedMatch(BitWriter &bw, uint16_t len, uint16_t dist) {
  static constexpr uint16_t kLenBase[29] = {
    3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258
  };
  static constexpr uint8_t kLenExtra[29] = {
    0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0
  };
  static constexpr uint16_t kDistBase[30] = {
    1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,
    1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
  };
  static constexpr uint8_t kDistExtra[30] = {
    0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13
  };

  int lCode = 28;
  for (int i = 0; i < 28; ++i) {
    if (len >= kLenBase[i] && len < kLenBase[i + 1]) { lCode = i; break; }
  }
  emitFixedLit(bw, static_cast<uint16_t>(257 + lCode));
  if (kLenExtra[lCode] > 0U) {
    bw.putBits(static_cast<uint32_t>(len - kLenBase[lCode]), kLenExtra[lCode]);
  }

  int dCode = 29;
  for (int i = 0; i < 29; ++i) {
    if (dist >= kDistBase[i] && dist < kDistBase[i + 1]) { dCode = i; break; }
  }
  bw.putHuffMsb(static_cast<uint16_t>(dCode), 5U);
  if (kDistExtra[dCode] > 0U) {
    bw.putBits(static_cast<uint32_t>(dist - kDistBase[dCode]), kDistExtra[dCode]);
  }
}

bool arrayHasPn(const uint32_t *arr, size_t cap, uint32_t pn) {
  if (pn == 0UL) return false;
  for (size_t i = 0U; i < cap; ++i) {
    if (arr[i] == 0UL) break;
    if (arr[i] == pn) return true;
  }
  return false;
}

void pushPnUnique(uint32_t *arr, size_t cap, uint32_t pn) {
  if (pn == 0UL) return;
  for (size_t i = 0U; i < cap; ++i) {
    if (arr[i] == pn) return;
    if (arr[i] == 0UL) {
      arr[i] = pn;
      return;
    }
  }
}

uint32_t extractPnFromFilename(const std::string &name) {
  size_t run = 0U;
  uint32_t val = 0UL;
  for (char ch : name) {
    if (ch >= '0' && ch <= '9') {
      val = val * 10UL + static_cast<uint32_t>(ch - '0');
      ++run;
      if (run == 8U && val >= 10000000UL && val <= 99999999UL) {
        return val;
      }
    } else {
      run = 0U;
      val = 0UL;
    }
  }
  return 0UL;
}

void extractAlphaFromFilenameOrHdr(const std::string &name, const uint8_t *rawGbf, size_t rawLen, char outAlpha[4]) {
  std::memset(outAlpha, 0, 4U);
  if (rawGbf && rawLen >= 12U &&
      std::isupper(static_cast<unsigned char>(rawGbf[9])) &&
      std::isalnum(static_cast<unsigned char>(rawGbf[10]))) {
    outAlpha[0] = static_cast<char>(rawGbf[9]);
    outAlpha[1] = static_cast<char>(rawGbf[10]);
    return;
  }
  for (size_t i = 0U; i + 10U <= name.size(); ++i) {
    bool eightDigits = true;
    for (size_t k = 0U; k < 8U; ++k) {
      if (name[i + k] < '0' || name[i + k] > '9') { eightDigits = false; break; }
    }
    if (!eightDigits) continue;
    size_t p = i + 8U;
    if (p < name.size() && name[p] == '_') ++p;
    if (p + 2U <= name.size() &&
        std::isalpha(static_cast<unsigned char>(name[p])) &&
        std::isalpha(static_cast<unsigned char>(name[p + 1U]))) {
      outAlpha[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[p])));
      outAlpha[1] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[p + 1U])));
      return;
    }
  }
  outAlpha[0] = 'A';
  outAlpha[1] = 'A';
}

} // namespace

bool gpackInflateRaw(const uint8_t *src, size_t srcLen, std::vector<uint8_t> &outRaw, size_t expectedHint) {
  outRaw.clear();
  if (!src || srcLen == 0U) return false;
  if (expectedHint > 0U && expectedHint <= kGpackMaxSingleBlob) {
    outRaw.reserve(expectedHint);
  }

  static constexpr uint16_t kLenBase[29] = {
    3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258
  };
  static constexpr uint8_t kLenExtra[29] = {
    0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0
  };
  static constexpr uint16_t kDistBase[30] = {
    1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,
    1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
  };
  static constexpr uint8_t kDistExtra[30] = {
    0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13
  };
  static constexpr uint8_t kOrder[19] = {
    16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
  };

  BitReader br{src, srcLen, 0U, 0U, 0U};
  uint32_t bfinal = 0U;
  do {
    if (!br.readBits(1U, bfinal)) return false;
    uint32_t btype = 0U;
    if (!br.readBits(2U, btype)) return false;
    if (btype == 3U) return false;

    if (btype == 0U) {
      br.alignToByte();
      uint8_t b0 = 0U, b1 = 0U, b2 = 0U, b3 = 0U;
      if (!br.readAlignedByte(b0) || !br.readAlignedByte(b1) ||
          !br.readAlignedByte(b2) || !br.readAlignedByte(b3)) {
        return false;
      }
      const uint16_t len  = static_cast<uint16_t>(b0 | (static_cast<uint16_t>(b1) << 8U));
      const uint16_t nlen = static_cast<uint16_t>(b2 | (static_cast<uint16_t>(b3) << 8U));
      if (static_cast<uint16_t>(~nlen) != len) return false;
      if (outRaw.size() + len > kGpackMaxSingleBlob) return false;
      for (uint16_t i = 0U; i < len; ++i) {
        uint8_t v = 0U;
        if (!br.readAlignedByte(v)) return false;
        outRaw.push_back(v);
      }
      continue;
    }

    HuffTable litTab{}, distTab{};
    if (btype == 1U) {
      uint8_t litLens[288];
      for (int i = 0; i <= 143; ++i)   litLens[i] = 8U;
      for (int i = 144; i <= 255; ++i) litLens[i] = 9U;
      for (int i = 256; i <= 279; ++i) litLens[i] = 7U;
      for (int i = 280; i <= 287; ++i) litLens[i] = 8U;
      uint8_t distLens[30];
      std::memset(distLens, 5, sizeof(distLens));
      if (!litTab.build(litLens, 288) || !distTab.build(distLens, 30)) return false;
    } else {
      uint32_t hlit = 0U, hdist = 0U, hclen = 0U;
      if (!br.readBits(5U, hlit) || !br.readBits(5U, hdist) || !br.readBits(4U, hclen)) return false;
      const int nLit  = static_cast<int>(hlit) + 257;
      const int nDist = static_cast<int>(hdist) + 1;
      const int nClen = static_cast<int>(hclen) + 4;
      if (nLit > 286 || nDist > 30) return false;

      uint8_t codeLens[19]{};
      for (int i = 0; i < nClen; ++i) {
        uint32_t v = 0U;
        if (!br.readBits(3U, v)) return false;
        codeLens[kOrder[i]] = static_cast<uint8_t>(v);
      }
      HuffTable lenTab{};
      if (!lenTab.build(codeLens, 19)) return false;

      uint8_t lengths[316]{};
      int idx = 0;
      const int totalCodes = nLit + nDist;
      while (idx < totalCodes) {
        int sym = 0;
        if (!lenTab.decode(br, sym)) return false;
        if (sym < 16) {
          lengths[idx++] = static_cast<uint8_t>(sym);
        } else {
          uint8_t val = 0U;
          int rep = 0;
          if (sym == 16) {
            if (idx == 0) return false;
            uint32_t ex = 0U;
            if (!br.readBits(2U, ex)) return false;
            val = lengths[idx - 1];
            rep = 3 + static_cast<int>(ex);
          } else if (sym == 17) {
            uint32_t ex = 0U;
            if (!br.readBits(3U, ex)) return false;
            val = 0U;
            rep = 3 + static_cast<int>(ex);
          } else if (sym == 18) {
            uint32_t ex = 0U;
            if (!br.readBits(7U, ex)) return false;
            val = 0U;
            rep = 11 + static_cast<int>(ex);
          } else {
            return false;
          }
          if (idx + rep > totalCodes) return false;
          for (int k = 0; k < rep; ++k) lengths[idx++] = val;
        }
      }
      if (lengths[256] == 0U) return false;
      if (!litTab.build(lengths, nLit) || !distTab.build(lengths + nLit, nDist)) return false;
    }

    for (;;) {
      int sym = 0;
      if (!litTab.decode(br, sym)) return false;
      if (sym < 256) {
        if (outRaw.size() >= kGpackMaxSingleBlob) return false;
        outRaw.push_back(static_cast<uint8_t>(sym));
      } else if (sym == 256) {
        break;
      } else {
        sym -= 257;
        if (sym < 0 || sym >= 29) return false;
        uint32_t lex = 0U;
        if (!br.readBits(kLenExtra[sym], lex)) return false;
        const size_t copyLen = static_cast<size_t>(kLenBase[sym]) + lex;

        int dsym = 0;
        if (!distTab.decode(br, dsym) || dsym < 0 || dsym >= 30) return false;
        uint32_t dex = 0U;
        if (!br.readBits(kDistExtra[dsym], dex)) return false;
        const size_t dist = static_cast<size_t>(kDistBase[dsym]) + dex;
        if (dist == 0U || dist > outRaw.size()) return false;
        if (outRaw.size() + copyLen > kGpackMaxSingleBlob) return false;

        for (size_t k = 0U; k < copyLen; ++k) {
          outRaw.push_back(outRaw[outRaw.size() - dist]);
        }
      }
    }
  } while (bfinal == 0U);

  return true;
}

bool gpackDeflateRaw(const uint8_t *src, size_t srcLen, std::vector<uint8_t> &outDeflate) {
  outDeflate.clear();
  if (!src && srcLen > 0U) return false;
  if (srcLen == 0U) {
    outDeflate = {0x03U, 0x00U};
    return true;
  }

  BitWriter bw;
  bw.out.reserve(srcLen / 2U + 64U);
  bw.putBits(1U, 1U); // BFINAL = 1
  bw.putBits(1U, 2U); // BTYPE = 01 (Fixed Huffman)

  static constexpr size_t kHashBits = 14U;
  static constexpr size_t kHashSize = (1U << kHashBits);
  static constexpr size_t kWinMask  = 0x7FFFU;
  std::vector<int32_t> head(kHashSize, -1);
  std::vector<int32_t> prev(32768U, -1);

  auto hash3 = [&](size_t p) -> size_t {
    const uint32_t v = (static_cast<uint32_t>(src[p]) << 16U) |
                       (static_cast<uint32_t>(src[p + 1U]) << 8U) |
                       static_cast<uint32_t>(src[p + 2U]);
    return static_cast<size_t>((v * 2654435761UL) >> (32U - kHashBits));
  };

  size_t pos = 0U;
  while (pos < srcLen) {
    size_t bestLen  = 0U;
    size_t bestDist = 0U;
    if (pos + 3U <= srcLen) {
      const size_t h = hash3(pos);
      int32_t cand = head[h];
      prev[pos & kWinMask] = cand;
      head[h] = static_cast<int32_t>(pos);

      int chainBudget = 96;
      const size_t maxMatch = std::min<size_t>(258U, srcLen - pos);
      while (cand >= 0 && chainBudget-- > 0) {
        const size_t dist = pos - static_cast<size_t>(cand);
        if (dist == 0U || dist > 32768U) break;
        if (src[cand + bestLen] == src[pos + bestLen] && src[cand] == src[pos]) {
          size_t m = 0U;
          while (m < maxMatch && src[cand + m] == src[pos + m]) ++m;
          if (m >= 3U && m > bestLen) {
            bestLen  = m;
            bestDist = dist;
            if (m == maxMatch) break;
          }
        }
        cand = prev[static_cast<size_t>(cand) & kWinMask];
      }
    }

    if (bestLen >= 3U) {
      emitFixedMatch(bw, static_cast<uint16_t>(bestLen), static_cast<uint16_t>(bestDist));
      for (size_t step = 1U; step < bestLen; ++step) {
        const size_t p2 = pos + step;
        if (p2 + 3U <= srcLen) {
          const size_t h2 = hash3(p2);
          prev[p2 & kWinMask] = head[h2];
          head[h2] = static_cast<int32_t>(p2);
        }
      }
      pos += bestLen;
    } else {
      emitFixedLit(bw, src[pos]);
      ++pos;
    }
  }

  emitFixedLit(bw, 256U); // End-of-block
  bw.flushByteAlign();
  outDeflate = std::move(bw.out);
  return true;
}

bool gpackUnwrapGbfOrGzip(const uint8_t *fileBytes, size_t fileLen, std::vector<uint8_t> &outRawGbf) {
  outRawGbf.clear();
  if (!fileBytes || fileLen < 20U) return false;

  // Check RFC-1952 Gzip header (1F 8B 08) used by GlobalTIS modules/ folders
  if (fileBytes[0] == 0x1FU && fileBytes[1] == 0x8BU && fileBytes[2] == 0x08U) {
    if (fileLen < 18U) return false;
    const uint8_t flg = fileBytes[3];
    size_t hdrPos = 10U;
    if ((flg & 0x04U) != 0U) { // FEXTRA
      if (hdrPos + 2U > fileLen) return false;
      const uint16_t xlen = rdLe16(&fileBytes[hdrPos]);
      hdrPos += 2U + xlen;
    }
    if ((flg & 0x08U) != 0U) { // FNAME
      while (hdrPos < fileLen && fileBytes[hdrPos] != 0U) ++hdrPos;
      ++hdrPos;
    }
    if ((flg & 0x10U) != 0U) { // FCOMMENT
      while (hdrPos < fileLen && fileBytes[hdrPos] != 0U) ++hdrPos;
      ++hdrPos;
    }
    if ((flg & 0x02U) != 0U) hdrPos += 2U; // FHCRC
    if (hdrPos + 8U >= fileLen) return false;

    const uint32_t expCrc32 = rdLe32(&fileBytes[fileLen - 8U]);
    const uint32_t expIsize = rdLe32(&fileBytes[fileLen - 4U]);
    if (expIsize == 0UL || expIsize > kGpackMaxSingleBlob) return false;
    if (!gpackInflateRaw(&fileBytes[hdrPos], (fileLen - 8U) - hdrPos, outRawGbf, expIsize)) {
      return false;
    }
    if (outRawGbf.size() != expIsize) return false;
    if (gunk_vtis::crc32Ieee(outRawGbf.data(), outRawGbf.size()) != expCrc32) return false;
    return outRawGbf.size() >= 20U;
  }

  if (fileLen > kGpackMaxSingleBlob) return false;
  outRawGbf.assign(fileBytes, fileBytes + fileLen);
  return true;
}

// ============================================================================
// GpackReader Implementation
// ============================================================================
void GpackReader::close() {
  m_open    = false;
  m_hdr     = {};
  m_blobs.clear();
  m_cals.clear();
  m_memBase = nullptr;
  m_memLen  = 0U;
  m_readAt  = nullptr;
  m_sourceLabel.clear();
}

bool GpackReader::openMemory(const uint8_t *roData, size_t len, bool verifyPoolSha256, std::string *outErr) {
  close();
  if (!roData || len < sizeof(GpackHeader)) {
    if (outErr) *outErr = "Buffer shorter than 64-byte GPK1 header.";
    return false;
  }
  m_memBase = roData;
  m_memLen  = len;
  return openCustom(
      static_cast<uint32_t>(len),
      [roData, len](uint32_t off, uint8_t *dst, size_t n) -> bool {
        if (static_cast<uint64_t>(off) + n > len) return false;
        std::memcpy(dst, roData + off, n);
        return true;
      },
      "internal_flash_xip",
      verifyPoolSha256,
      outErr);
}

bool GpackReader::openStdioFile(const char *pathUtf8, bool verifyPoolSha256, std::string *outErr) {
  close();
  if (!pathUtf8 || !pathUtf8[0]) {
    if (outErr) *outErr = "Empty .gpack file path.";
    return false;
  }
  FILE *fp = gpFopenUtf8(pathUtf8, "rb");
  if (!fp) {
    if (outErr) *outErr = std::string("Cannot open .gpack file: ") + pathUtf8;
    return false;
  }
  if (std::fseek(fp, 0, SEEK_END) != 0) {
    std::fclose(fp);
    if (outErr) *outErr = "fseek failed on .gpack file.";
    return false;
  }
  const long sz = std::ftell(fp);
  std::fclose(fp);
  if (sz < static_cast<long>(sizeof(GpackHeader))) {
    if (outErr) *outErr = ".gpack file shorter than 64-byte GPK1 header.";
    return false;
  }

  const std::string savedPath(pathUtf8);
  return openCustom(
      static_cast<uint32_t>(sz),
      [savedPath](uint32_t off, uint8_t *dst, size_t n) -> bool {
        FILE *f = gpFopenUtf8(savedPath.c_str(), "rb");
        if (!f) return false;
        const bool ok = (std::fseek(f, static_cast<long>(off), SEEK_SET) == 0) &&
                        (std::fread(dst, 1U, n, f) == n);
        std::fclose(f);
        return ok;
      },
      pathUtf8,
      verifyPoolSha256,
      outErr);
}

bool GpackReader::openCustom(uint32_t totalBytes, ReadAtFn reader, const char *sourceLabel,
                             bool verifyPoolSha256, std::string *outErr) {
  const uint8_t *keepMem = m_memBase;
  const size_t   keepLen = m_memLen;
  close();
  m_memBase = keepMem;
  m_memLen  = keepLen;

  if (!reader || totalBytes < sizeof(GpackHeader)) {
    if (outErr) *outErr = "Invalid .gpack reader or truncated header.";
    return false;
  }
  m_readAt      = std::move(reader);
  m_sourceLabel = sourceLabel ? sourceLabel : "gpack";

  if (!m_readAt(0U, reinterpret_cast<uint8_t *>(&m_hdr), sizeof(GpackHeader))) {
    if (outErr) *outErr = "Failed reading 64-byte GPK1 header.";
    return false;
  }
  if (m_hdr.magic != kGpackMagic || m_hdr.version != kGpackVersion) {
    if (outErr) *outErr = "Invalid GPK1 magic or unsupported schema version.";
    return false;
  }
  if (m_hdr.total_file_bytes != totalBytes ||
      m_hdr.blob_count == 0U || m_hdr.blob_count > kGpackMaxBlobs ||
      m_hdr.cal_count == 0U  || m_hdr.cal_count > kGpackMaxCals) {
    if (outErr) *outErr = "GPK1 size or table count bounds check failed.";
    return false;
  }

  const uint32_t blobTblBytes = static_cast<uint32_t>(m_hdr.blob_count) * sizeof(GpackBlobDesc);
  const uint32_t calTblBytes  = static_cast<uint32_t>(m_hdr.cal_count)  * sizeof(GpackCalEntry);
  if (m_hdr.blob_table_off != sizeof(GpackHeader) ||
      m_hdr.cal_table_off  != m_hdr.blob_table_off + blobTblBytes ||
      m_hdr.data_pool_off  != m_hdr.cal_table_off  + calTblBytes ||
      m_hdr.data_pool_off  >= m_hdr.total_file_bytes) {
    if (outErr) *outErr = "GPK1 table offset layout mismatch.";
    return false;
  }

  m_blobs.resize(m_hdr.blob_count);
  m_cals.resize(m_hdr.cal_count);
  if (!m_readAt(m_hdr.blob_table_off, reinterpret_cast<uint8_t *>(m_blobs.data()), blobTblBytes) ||
      !m_readAt(m_hdr.cal_table_off,  reinterpret_cast<uint8_t *>(m_cals.data()),  calTblBytes)) {
    if (outErr) *outErr = "Failed reading GPK1 blob/calibration tables.";
    return false;
  }

  // Verify manifest IEEE CRC-32 over header[0..27] + blob table + cal table
  uint32_t crc = gunk_vtis::crc32Ieee(reinterpret_cast<const uint8_t *>(&m_hdr), 28U, 0UL);
  crc = gunk_vtis::crc32Ieee(reinterpret_cast<const uint8_t *>(m_blobs.data()), blobTblBytes, crc);
  crc = gunk_vtis::crc32Ieee(reinterpret_cast<const uint8_t *>(m_cals.data()),  calTblBytes,  crc);
  if (crc != m_hdr.manifest_crc32) {
    if (outErr) *outErr = "GPK1 manifest CRC-32 mismatch (corrupt manifest).";
    return false;
  }

  const uint32_t poolBytes = m_hdr.total_file_bytes - m_hdr.data_pool_off;
  for (size_t i = 0U; i < m_blobs.size(); ++i) {
    const auto &b = m_blobs[i];
    if (b.uncomp_size == 0UL || b.uncomp_size > kGpackMaxSingleBlob ||
        b.comp_size == 0UL   || static_cast<uint64_t>(b.comp_offset) + b.comp_size > poolBytes) {
      if (outErr) *outErr = "GPK1 blob descriptor exceeds data pool bounds.";
      return false;
    }
    if (b.codec == GPACK_CODEC_XOR_DEFLATE) {
      if (b.base_blob_idx >= m_blobs.size() || b.base_blob_idx == i ||
          m_blobs[b.base_blob_idx].codec == GPACK_CODEC_XOR_DEFLATE) {
        if (outErr) *outErr = "GPK1 invalid or chained XOR-delta base blob reference.";
        return false;
      }
    }
  }
  for (const auto &c : m_cals) {
    if (c.loader_blob_idx >= m_blobs.size() || c.app_blob_idx >= m_blobs.size()) {
      if (outErr) *outErr = "GPK1 calibration references out-of-range blob index.";
      return false;
    }
  }

  m_open = true;
  if (verifyPoolSha256 && !verifyFullPoolIntegrity(outErr)) {
    close();
    return false;
  }
  return true;
}

bool GpackReader::verifyFullPoolIntegrity(std::string *outErr) const {
  if (!m_open) return false;
  const uint32_t poolBytes = m_hdr.total_file_bytes - m_hdr.data_pool_off;
  uint8_t calcSha[32]{};
  if (m_memBase && m_memLen == m_hdr.total_file_bytes) {
    gunk_vtis::sha256Compute(m_memBase + m_hdr.data_pool_off, poolBytes, calcSha);
  } else {
    std::vector<uint8_t> pool(poolBytes);
    uint32_t off = 0UL;
    while (off < poolBytes) {
      const size_t step = std::min<size_t>(16384U, poolBytes - off);
      if (!m_readAt(m_hdr.data_pool_off + off, pool.data() + off, step)) {
        if (outErr) *outErr = "I/O read error while verifying GPK1 data pool.";
        return false;
      }
      off += static_cast<uint32_t>(step);
    }
    gunk_vtis::sha256Compute(pool.data(), pool.size(), calcSha);
  }
  if (std::memcmp(calcSha, m_hdr.pool_sha256, 32U) != 0) {
    if (outErr) *outErr = "GPK1 data pool SHA-256 verification failed!";
    return false;
  }
  return true;
}

bool GpackReader::extractBlob(uint16_t blobIdx, std::vector<uint8_t> &outRaw, std::string *outErr) const {
  return extractBlobDepth(blobIdx, 0U, outRaw, outErr);
}

bool GpackReader::extractBlobDepth(uint16_t blobIdx, uint8_t depth,
                                   std::vector<uint8_t> &outRaw, std::string *outErr) const {
  outRaw.clear();
  if (!m_open || depth > 1U || blobIdx >= m_blobs.size()) {
    if (outErr) *outErr = "Invalid GPK1 blob index or delta recursion.";
    return false;
  }
  const GpackBlobDesc &bd = m_blobs[blobIdx];
  const uint32_t absOff   = m_hdr.data_pool_off + bd.comp_offset;

  const uint8_t *compPtr = nullptr;
  std::vector<uint8_t> compBuf;
  if (m_memBase && static_cast<uint64_t>(absOff) + bd.comp_size <= m_memLen) {
    compPtr = m_memBase + absOff;
  } else {
    compBuf.resize(bd.comp_size);
    if (!m_readAt(absOff, compBuf.data(), bd.comp_size)) {
      if (outErr) *outErr = "Failed reading compressed blob bytes from GPK1 storage.";
      return false;
    }
    compPtr = compBuf.data();
  }

  if (bd.codec == GPACK_CODEC_STORE) {
    if (bd.comp_size != bd.uncomp_size) {
      if (outErr) *outErr = "GPK1 STORE blob size mismatch.";
      return false;
    }
    outRaw.assign(compPtr, compPtr + bd.comp_size);
  } else if (bd.codec == GPACK_CODEC_DEFLATE_RAW || bd.codec == GPACK_CODEC_XOR_DEFLATE) {
    if (!gpackInflateRaw(compPtr, bd.comp_size, outRaw, bd.uncomp_size) ||
        outRaw.size() != bd.uncomp_size) {
      if (outErr) *outErr = "GPK1 RFC-1951 raw Deflate decompression failed.";
      return false;
    }
    if (bd.codec == GPACK_CODEC_XOR_DEFLATE) {
      std::vector<uint8_t> baseRaw;
      if (!extractBlobDepth(bd.base_blob_idx, static_cast<uint8_t>(depth + 1U), baseRaw, outErr)) {
        return false;
      }
      const size_t n = std::min(outRaw.size(), baseRaw.size());
      for (size_t i = 0U; i < n; ++i) {
        outRaw[i] ^= baseRaw[i];
      }
    }
  } else {
    if (outErr) *outErr = "Unsupported GPK1 blob codec.";
    return false;
  }

  if (gunk_vtis::crc32Ieee(outRaw.data(), outRaw.size()) != bd.uncomp_crc32) {
    outRaw.clear();
    if (outErr) *outErr = "GPK1 extracted blob CRC-32 mismatch!";
    return false;
  }
  uint8_t sha[32]{};
  gunk_vtis::sha256Compute(outRaw.data(), outRaw.size(), sha);
  if (std::memcmp(sha, bd.uncomp_sha256, 32U) != 0) {
    outRaw.clear();
    if (outErr) *outErr = "GPK1 extracted blob SHA-256 mismatch!";
    return false;
  }
  return true;
}

int GpackReader::findMatchingCalForModule(uint8_t fmodIdx,
                                          uint8_t platformCode,
                                          uint16_t modelYear,
                                          bool isConvertible,
                                          uint32_t liveHwPn,
                                          uint32_t liveSwPn,
                                          uint8_t subUnit) const {
  if (!m_open) return -1;
  const uint8_t platBit  = (platformCode == 2U) ? GPACK_PLAT_9460 : GPACK_PLAT_9440;
  const uint8_t bodyNeed = isConvertible ? GPACK_BODY_CONVERT : GPACK_BODY_SEDAN_WAG;

  // Special precision resolver for 03_CIM using verified Multi-Era Hardware Shield
  uint32_t wantCimPn = 0UL;
  if (fmodIdx == GD_FMOD_CIM && (liveHwPn != 0UL || liveSwPn != 0UL || modelYear != 0U)) {
    gunk_vtis::LiveEcuSpsInfo info{};
    info.online     = true;
    info.model_year = modelYear;
    info.hw_pn      = liveHwPn;
    info.sw_pn      = liveSwPn;
    (void)gunk_vtis::classifyCimHardwareEra(info, &wantCimPn);
  }

  int bestIdx   = -1;
  int bestScore = -1;

  for (size_t i = 0U; i < m_cals.size(); ++i) {
    const GpackCalEntry &c = m_cals[i];
    if (c.fmod_idx != fmodIdx || c.sub_unit != subUnit) continue;
    if ((c.platform_mask & platBit) == 0U) continue;
    if ((c.body_mask & bodyNeed) == 0U) continue;

    if (fmodIdx == GD_FMOD_CIM && wantCimPn != 0UL && c.target_sw_pn != wantCimPn) {
      continue;
    }

    int score = 0;
    if (liveHwPn != 0UL && (c.target_sw_pn == liveHwPn || arrayHasPn(c.compat_hw_pns, 8U, liveHwPn))) {
      score += 120;
    }
    if (liveSwPn != 0UL && c.target_sw_pn == liveSwPn) {
      score += 100;
    } else if (liveSwPn != 0UL && arrayHasPn(c.older_sw_pns, 4U, liveSwPn)) {
      score += 95;
    } else if (liveSwPn != 0UL && arrayHasPn(c.compat_hw_pns, 8U, liveSwPn)) {
      score += 75;
    }

    // Enforce fail-closed matching for multi-architecture modules (BCM/MIU/ACC/CIM):
    // require either an explicit PN match or unambiguous single-family MY/platform match.
    const bool multiArchMod = (fmodIdx == GD_FMOD_BCM || fmodIdx == GD_FMOD_MIU || fmodIdx == GD_FMOD_ACC);
    if (multiArchMod && score == 0) {
      if (modelYear == 0U || modelYear < c.my_min || modelYear > c.my_max) {
        continue;
      }
      // BCM has multiple concurrent 2006 variants (MOD154 vs MOD2361): never guess BCM without PN match!
      if (fmodIdx == GD_FMOD_BCM) {
        continue;
      }
      score += 25;
    } else if (modelYear != 0U && modelYear >= c.my_min && modelYear <= c.my_max) {
      score += 20;
    } else if (score == 0 && (fmodIdx == GD_FMOD_UEC || fmodIdx == GD_FMOD_REC)) {
      score += 15;
    }

    if (score > bestScore) {
      bestScore = score;
      bestIdx   = static_cast<int>(i);
    }
  }
  return (bestScore > 0) ? bestIdx : -1;
}

bool GpackReader::resolveModuleCalibration(int calIdx,
                                           gunk_vtis::GunkSpsCalMode mode,
                                           const gd_studio::GunkModOptionBlock *optOverride,
                                           std::vector<uint8_t> &outLoaderGbf,
                                           std::vector<uint8_t> &outTargetAppGbf,
                                           gunk_vtis::ResolvedSpsCalibration *outCimOrIbusCal,
                                           std::string *outErr) const {
  outLoaderGbf.clear();
  outTargetAppGbf.clear();
  if (outCimOrIbusCal) *outCimOrIbusCal = {};

  if (!m_open || calIdx < 0 || static_cast<size_t>(calIdx) >= m_cals.size()) {
    if (outErr) *outErr = "Invalid GPK1 calibration index.";
    return false;
  }
  const GpackCalEntry &ce = m_cals[static_cast<size_t>(calIdx)];
  if (mode == gunk_vtis::GunkSpsCalMode::GUNK_ENHANCED && (ce.caps_flags & GPACK_CAP_GUNK_CUSTOM) == 0U) {
    if (outErr) *outErr = "Selected calibration supports Factory Stock Update/Restore only (use Change Module Settings for coding).";
    return false;
  }

  std::vector<uint8_t> rawLdr, rawStockApp;
  if (!extractBlob(ce.loader_blob_idx, rawLdr, outErr) ||
      !extractBlob(ce.app_blob_idx, rawStockApp, outErr)) {
    return false;
  }

  if (ce.fmod_idx == GD_FMOD_CIM) {
    gunk_vtis::ResolvedSpsCalibration cimCal{};
    if (!gunk_vtis::buildMultiEraCimSpsCalibration(rawLdr.data(), rawLdr.size(),
                                                   rawStockApp.data(), rawStockApp.size(),
                                                   mode, optOverride, cimCal)) {
      if (outErr) *outErr = cimCal.error.empty() ? "Failed building M16C CIM calibration from GPK1." : cimCal.error;
      return false;
    }
    outLoaderGbf    = std::move(rawLdr);
    outTargetAppGbf = cimCal.app_payload;
    if (outCimOrIbusCal) *outCimOrIbusCal = std::move(cimCal);
    return true;
  }

  std::vector<uint8_t> finalAppGbf;
  if (mode == gunk_vtis::GunkSpsCalMode::FACTORY_STOCK) {
    finalAppGbf = std::move(rawStockApp);
  } else {
    std::wstring wErr;
    bool patchOk = false;
    if (ce.fmod_idx == GD_FMOD_UEC) {
      const auto opt = optOverride ? *optOverride : gd_studio::gunk_fw::makeUecOptionBlock(true, 28U, true, 25U);
      patchOk = gd_studio::gunk_fw::buildPatchedUec12783250Be(rawStockApp, false, opt, finalAppGbf, wErr);
    } else if (ce.fmod_idx == GD_FMOD_REC) {
      const auto opt = optOverride ? *optOverride : gd_studio::gunk_fw::makeRecOptionBlock(true, 3U, 0U, 6U);
      patchOk = gd_studio::gunk_fw::buildPatchedAnyRecGbf(rawStockApp, false, opt, finalAppGbf, wErr);
    } else if (ce.fmod_idx == GD_FMOD_ACC) {
      const auto opt = optOverride ? *optOverride : gd_studio::gunk_fw::makeAccOptionBlock(true, 1U, 0x03U, 55U, true);
      patchOk = gd_studio::gunk_fw::buildPatchedAcc12758248Ca(rawStockApp, false, opt, finalAppGbf, wErr);
    }
    if (!patchOk) {
      if (outErr) *outErr = "Clean-room Gunk patch builder failed on GPK1 stock baseline.";
      return false;
    }
  }

  // Validate GM region table & MIU odometer protection before returning any I-Bus GBF
  gunk_vtis::ParsedGmRegTableGbf parsedApp{};
  if (!gunk_vtis::parseGmRegTableGbf(finalAppGbf.data(), finalAppGbf.size(), parsedApp)) {
    if (outErr) *outErr = parsedApp.error;
    return false;
  }
  if (ce.fmod_idx == GD_FMOD_MIU && !gunk_vtis::verifyMiuOdometerWriteProtection(parsedApp, outErr)) {
    return false;
  }

  if (outCimOrIbusCal) {
    static const char *const kTags[GD_FMOD_COUNT] = {
      "03_CIM", "04_UEC", "05_REC", "16_ACC", "06_BCM", "08_MIU", "17_DDM", "18_PDM", "01_ECM", "02_TCM"
    };
    outCimOrIbusCal->ready          = true;
    outCimOrIbusCal->mode           = mode;
    outCimOrIbusCal->target_tag     = (ce.fmod_idx < GD_FMOD_COUNT) ? kTags[ce.fmod_idx] : "IBUS";
    outCimOrIbusCal->target_app_pn  = ce.target_sw_pn;
    outCimOrIbusCal->alpha_code     = ce.alpha_code;
    outCimOrIbusCal->app_base_addr  = ce.arch_tag_addr;
    outCimOrIbusCal->loader_payload = rawLdr;
    outCimOrIbusCal->app_payload    = finalAppGbf;
    outCimOrIbusCal->app_crc32      = gunk_vtis::crc32Ieee(finalAppGbf.data(), finalAppGbf.size());
    gunk_vtis::sha256Compute(finalAppGbf.data(), finalAppGbf.size(), outCimOrIbusCal->app_sha256);
    outCimOrIbusCal->source_desc    = std::string("Onboard .gpack (") + ce.label + ")";
  }

  outLoaderGbf    = std::move(rawLdr);
  outTargetAppGbf = std::move(finalAppGbf);
  return true;
}

// ============================================================================
// READ CAR (GD_CMD_FAST_CAR_SCAN) Onboard Update & Gunk Upgrade Evaluator
// ============================================================================
GpackCarReadinessReport evaluateCarAgainstGpack(const GpackReader &pack,
                                                const GdFastCarScanRsp &scan) {
  GpackCarReadinessReport rep{};
  rep.pack_loaded = pack.isOpen();
  if (!rep.pack_loaded) {
    rep.headline = "No onboard .gpack calibration pack loaded.";
    return rep;
  }

  const uint8_t plat = (scan.platform_code == 2U)
                           ? 2U
                           : ((gunk_vtis::classifyVehiclePlatformFromVin(scan.vin) == 2U) ? 2U : 1U);
  const bool isConv = (std::strlen(scan.vin) >= 6U && (scan.vin[5] == '6'));

  for (uint8_t m = 0U; m <= GD_FMOD_PDM; ++m) {
    GpackModuleMatchStatus &ms = rep.mods[m];
    const GdFastModSlot    &sl = scan.mods[m];
    ms.online           = ((scan.live_online_mask16 & (1U << m)) != 0U) || ((sl.flags & GD_FMOD_FLG_ONLINE) != 0U);
    ms.currently_gunked = ((scan.live_gunked_mask16 & (1U << m)) != 0U) || ((sl.flags & GD_FMOD_FLG_GUNKED) != 0U);
    ms.live_hw_pn       = sl.hw_pn;
    ms.live_sw_pn       = sl.sw_pn;

    if (!ms.online) {
      std::snprintf(ms.mechanic_badge, sizeof(ms.mechanic_badge), "OFFLINE");
      continue;
    }

    const int idx = pack.findMatchingCalForModule(m, plat, scan.model_year, isConv, sl.hw_pn, sl.sw_pn, 0U);
    if (idx < 0) {
      std::snprintf(ms.mechanic_badge, sizeof(ms.mechanic_badge),
                    ms.currently_gunked ? "CUSTOM" : "STOCK");
      continue;
    }

    const GpackCalEntry &ce = pack.cals()[static_cast<size_t>(idx)];
    ms.onboard_cal_found = true;
    ms.matched_cal_idx   = idx;
    ms.target_sw_pn      = ce.target_sw_pn;
    std::memcpy(ms.target_alpha, ce.alpha_code, sizeof(ms.target_alpha));

    const bool hasCustomCap = (ce.caps_flags & GPACK_CAP_GUNK_CUSTOM) != 0U;
    if (ms.currently_gunked) {
      ms.restore_stock_available = true;
      rep.restores_ready_cnt++;
      std::snprintf(ms.mechanic_badge, sizeof(ms.mechanic_badge), "CUSTOM (STOCK READY)");
    } else {
      if (sl.sw_pn != 0UL && sl.sw_pn != ce.target_sw_pn) {
        ms.stock_update_available = true;
        rep.stock_updates_ready_cnt++;
      } else if (sl.sw_pn == ce.target_sw_pn) {
        ms.stock_already_latest = true;
      }
      if (hasCustomCap) {
        ms.gunk_upgrade_available = true;
        rep.gunk_upgrades_ready_cnt++;
      }

      if (ms.stock_update_available && ms.gunk_upgrade_available) {
        std::snprintf(ms.mechanic_badge, sizeof(ms.mechanic_badge), "UPDATE + CUSTOM READY");
      } else if (ms.stock_update_available) {
        std::snprintf(ms.mechanic_badge, sizeof(ms.mechanic_badge), "STOCK UPDATE READY");
      } else if (ms.gunk_upgrade_available) {
        std::snprintf(ms.mechanic_badge, sizeof(ms.mechanic_badge), "UPGRADE READY");
      } else {
        std::snprintf(ms.mechanic_badge, sizeof(ms.mechanic_badge), "LATEST STOCK");
      }
    }
  }

  char hbuf[160];
  std::snprintf(hbuf, sizeof(hbuf),
                "Onboard Pack Ready: %u Stock Update%s, %u Custom Upgrade%s, %u Stock Restore%s",
                static_cast<unsigned>(rep.stock_updates_ready_cnt),
                (rep.stock_updates_ready_cnt == 1U) ? "" : "s",
                static_cast<unsigned>(rep.gunk_upgrades_ready_cnt),
                (rep.gunk_upgrades_ready_cnt == 1U) ? "" : "s",
                static_cast<unsigned>(rep.restores_ready_cnt),
                (rep.restores_ready_cnt == 1U) ? "" : "s");
  rep.headline = hbuf;
  return rep;
}

// ============================================================================
// Clean-Room .gpack Container Builder & TIS Archive Compiler
// ============================================================================
bool buildGpackContainerBuffer(const std::vector<GpackBuildInputCal> &inputs,
                               bool enableXorDeltaDedup,
                               std::vector<uint8_t> &outGpackBytes,
                               std::string *outSummary,
                               std::string *outErr) {
  outGpackBytes.clear();
  if (inputs.empty() || inputs.size() > kGpackMaxCals) {
    if (outErr) *outErr = "Invalid calibration count for .gpack build.";
    return false;
  }

  struct WorkingBlob {
    std::vector<uint8_t> raw;
    std::vector<uint8_t> comp;
    GpackBlobDesc        desc{};
    std::string          shaHex;
  };
  std::vector<WorkingBlob> blobs;
  std::map<std::string, uint16_t> bySha;
  uint64_t totalRawUnique = 0ULL;
  uint16_t deltaHits      = 0U;

  auto internBlob = [&](const std::vector<uint8_t> &raw, GpackBlobRole role, uint16_t &outIdx) -> bool {
    if (raw.size() < 20U || raw.size() > kGpackMaxSingleBlob) {
      if (outErr) *outErr = "Invalid raw .gbf size while building .gpack.";
      return false;
    }
    char shaHex[65]{};
    gunk_vtis::sha256Hex(raw.data(), raw.size(), shaHex);
    const std::string key(shaHex);
    auto it = bySha.find(key);
    if (it != bySha.end()) {
      outIdx = it->second;
      return true;
    }
    if (blobs.size() >= kGpackMaxBlobs) {
      if (outErr) *outErr = "Exceeded maximum 256 unique blobs in .gpack.";
      return false;
    }

    WorkingBlob wb{};
    wb.raw    = raw;
    wb.shaHex = key;
    wb.desc.uncomp_size   = static_cast<uint32_t>(raw.size());
    wb.desc.uncomp_crc32  = gunk_vtis::crc32Ieee(raw.data(), raw.size());
    gunk_vtis::sha256Compute(raw.data(), raw.size(), wb.desc.uncomp_sha256);
    wb.desc.base_blob_idx = kGpackNoBlob;
    wb.desc.role          = static_cast<uint8_t>(role);

    std::vector<uint8_t> bestComp;
    if (!gpackDeflateRaw(raw.data(), raw.size(), bestComp)) {
      if (outErr) *outErr = "Raw Deflate compression failed.";
      return false;
    }
    uint8_t  bestCodec = GPACK_CODEC_DEFLATE_RAW;
    uint16_t bestBase  = kGpackNoBlob;
    if (bestComp.size() >= raw.size()) {
      bestComp  = raw;
      bestCodec = GPACK_CODEC_STORE;
    }

    if (enableXorDeltaDedup && role == GPACK_ROLE_APP_GBF && raw.size() >= 4096U) {
      for (size_t bIdx = 0U; bIdx < blobs.size(); ++bIdx) {
        const WorkingBlob &cand = blobs[bIdx];
        if (cand.desc.codec == GPACK_CODEC_XOR_DEFLATE) continue;
        if (cand.raw.size() != raw.size()) continue;
        std::vector<uint8_t> xbuf(raw.size());
        for (size_t k = 0U; k < raw.size(); ++k) {
          xbuf[k] = static_cast<uint8_t>(raw[k] ^ cand.raw[k]);
        }
        std::vector<uint8_t> dcomp;
        if (gpackDeflateRaw(xbuf.data(), xbuf.size(), dcomp) && (dcomp.size() + 64U) < bestComp.size()) {
          bestComp  = std::move(dcomp);
          bestCodec = GPACK_CODEC_XOR_DEFLATE;
          bestBase  = static_cast<uint16_t>(bIdx);
        }
      }
    }
    if (bestCodec == GPACK_CODEC_XOR_DEFLATE) ++deltaHits;

    wb.comp               = std::move(bestComp);
    wb.desc.comp_size     = static_cast<uint32_t>(wb.comp.size());
    wb.desc.codec         = bestCodec;
    wb.desc.base_blob_idx = bestBase;

    totalRawUnique += raw.size();
    outIdx = static_cast<uint16_t>(blobs.size());
    bySha[key] = outIdx;
    blobs.push_back(std::move(wb));
    return true;
  };

  std::vector<GpackCalEntry> calTable;
  calTable.reserve(inputs.size());
  uint16_t hdrFlags = 0U;

  for (const auto &in : inputs) {
    GpackCalEntry ce = in.meta;
    if (!internBlob(in.raw_loader_gbf, GPACK_ROLE_LOADER_GBF, ce.loader_blob_idx)) return false;
    if (!internBlob(in.raw_app_gbf,    GPACK_ROLE_APP_GBF,    ce.app_blob_idx))    return false;
    if ((ce.platform_mask & GPACK_PLAT_9440) != 0U) hdrFlags |= GPACK_HDR_HAS_9440;
    if ((ce.platform_mask & GPACK_PLAT_9460) != 0U) hdrFlags |= GPACK_HDR_HAS_9460;
    calTable.push_back(ce);
  }

  std::vector<GpackBlobDesc> blobTable;
  blobTable.reserve(blobs.size());
  uint32_t poolOffset = 0UL;
  for (auto &wb : blobs) {
    wb.desc.comp_offset = poolOffset;
    poolOffset += wb.desc.comp_size;
    blobTable.push_back(wb.desc);
  }

  const uint32_t blobTblBytes = static_cast<uint32_t>(blobTable.size() * sizeof(GpackBlobDesc));
  const uint32_t calTblBytes  = static_cast<uint32_t>(calTable.size()  * sizeof(GpackCalEntry));

  GpackHeader hdr{};
  hdr.magic            = kGpackMagic;
  hdr.version          = kGpackVersion;
  hdr.flags            = hdrFlags;
  hdr.blob_count       = static_cast<uint16_t>(blobTable.size());
  hdr.cal_count        = static_cast<uint16_t>(calTable.size());
  hdr.blob_table_off   = sizeof(GpackHeader);
  hdr.cal_table_off    = hdr.blob_table_off + blobTblBytes;
  hdr.data_pool_off    = hdr.cal_table_off  + calTblBytes;
  hdr.total_file_bytes = hdr.data_pool_off  + poolOffset;

  outGpackBytes.resize(hdr.total_file_bytes);
  std::memcpy(outGpackBytes.data() + hdr.blob_table_off, blobTable.data(), blobTblBytes);
  std::memcpy(outGpackBytes.data() + hdr.cal_table_off,  calTable.data(),  calTblBytes);
  for (const auto &wb : blobs) {
    std::memcpy(outGpackBytes.data() + hdr.data_pool_off + wb.desc.comp_offset,
                wb.comp.data(), wb.comp.size());
  }

  gunk_vtis::sha256Compute(outGpackBytes.data() + hdr.data_pool_off, poolOffset, hdr.pool_sha256);

  uint32_t mcrc = gunk_vtis::crc32Ieee(reinterpret_cast<const uint8_t *>(&hdr), 28U, 0UL);
  mcrc = gunk_vtis::crc32Ieee(reinterpret_cast<const uint8_t *>(blobTable.data()), blobTblBytes, mcrc);
  mcrc = gunk_vtis::crc32Ieee(reinterpret_cast<const uint8_t *>(calTable.data()),  calTblBytes,  mcrc);
  hdr.manifest_crc32 = mcrc;

  std::memcpy(outGpackBytes.data(), &hdr, sizeof(GpackHeader));

  // Self-verify newly built container before returning!
  GpackReader verifier;
  if (!verifier.openMemory(outGpackBytes.data(), outGpackBytes.size(), true, outErr)) {
    outGpackBytes.clear();
    return false;
  }

  if (outSummary) {
    char sbuf[200];
    std::snprintf(sbuf, sizeof(sbuf),
                  "Compiled %zu calibrations (%zu unique blobs, %u XOR-deltas): %llu B raw -> %zu B .gpack (%.2f MB)",
                  calTable.size(), blobTable.size(), static_cast<unsigned>(deltaHits),
                  static_cast<unsigned long long>(totalRawUnique),
                  outGpackBytes.size(),
                  static_cast<double>(outGpackBytes.size()) / 1048576.0);
    *outSummary = sbuf;
  }
  return true;
}

bool compileGpackFromLocalTisDirectory(const std::string &rootDirUtf8,
                                       std::vector<uint8_t> &outGpackBytes,
                                       std::string *outSummary,
                                       std::string *outErr) {
  outGpackBytes.clear();
#if !defined(GPACK_HAS_STD_FS)
  (void)rootDirUtf8;
  (void)outSummary;
  if (outErr) *outErr = "Directory TIS compiler is supported on host/Windows builds.";
  return false;
#else
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path rootPath = fs::u8path(rootDirUtf8);
  if (!fs::exists(rootPath, ec)) {
    if (outErr) *outErr = "TIS source folder does not exist: " + rootDirUtf8;
    return false;
  }

  struct RawGbfItem {
    std::string          relUpper;
    std::string          fileName;
    std::vector<uint8_t> raw;
    uint32_t             pn    = 0UL;
    uint32_t             addr0 = 0UL;
    uint32_t             len0  = 0UL;
    uint8_t              nreg  = 0U;
    char                 alpha[4]{};
  };

  std::map<std::string, RawGbfItem> uniqueGbfs;
  for (fs::recursive_directory_iterator it(rootPath, fs::directory_options::skip_permission_denied, ec), end;
       it != end; it.increment(ec)) {
    if (ec || !it->is_regular_file(ec)) continue;
    const std::string fn = it->path().filename().u8string();
    if (fn.size() < 5U) continue;
    std::string ext = it->path().extension().u8string();
    for (char &c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext != ".gbf") continue;

    std::string relUp = it->path().u8string();
    for (char &c : relUp) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (relUp.find("03_CIM") == std::string::npos &&
        relUp.find("04_UEC") == std::string::npos &&
        relUp.find("05_REC") == std::string::npos &&
        relUp.find("16_ACC") == std::string::npos &&
        relUp.find("06_BCM") == std::string::npos &&
        relUp.find("08_MIU") == std::string::npos &&
        relUp.find("17_DDM") == std::string::npos &&
        relUp.find("18_PDM") == std::string::npos &&
        relUp.find("19_RLDM") == std::string::npos &&
        relUp.find("20_RRDM") == std::string::npos) {
      continue;
    }

    FILE *fp = gpFopenUtf8(it->path().u8string().c_str(), "rb");
    if (!fp) continue;
    std::fseek(fp, 0, SEEK_END);
    const long fsz = std::ftell(fp);
    if (fsz < 20L || fsz > static_cast<long>(kGpackMaxSingleBlob)) { std::fclose(fp); continue; }
    std::fseek(fp, 0, SEEK_SET);
    std::vector<uint8_t> diskBuf(static_cast<size_t>(fsz));
    if (std::fread(diskBuf.data(), 1U, diskBuf.size(), fp) != diskBuf.size()) {
      std::fclose(fp);
      continue;
    }
    std::fclose(fp);

    RawGbfItem item{};
    if (!gpackUnwrapGbfOrGzip(diskBuf.data(), diskBuf.size(), item.raw)) continue;
    char shaHex[65]{};
    gunk_vtis::sha256Hex(item.raw.data(), item.raw.size(), shaHex);
    if (uniqueGbfs.find(shaHex) != uniqueGbfs.end()) continue;

    item.relUpper = relUp;
    item.fileName = fn;
    const uint32_t hdrPn = rdBe32(&item.raw[5]);
    const uint32_t fnPn  = extractPnFromFilename(fn);
    item.pn    = (hdrPn >= 10000000UL && hdrPn <= 99999999UL) ? hdrPn : fnPn;
    item.nreg  = item.raw[11];
    item.addr0 = rdBe32(&item.raw[12]);
    item.len0  = rdBe32(&item.raw[16]);
    extractAlphaFromFilenameOrHdr(fn, item.raw.data(), item.raw.size(), item.alpha);
    uniqueGbfs[shaHex] = std::move(item);
  }

  // Locate canonical shared RAM flash drivers first
  std::vector<uint8_t> ldrMod749, ldrMod2410, ldrMod1887, ldrMod122, ldrMod3262;
  std::vector<uint8_t> ldrMod154, ldrMod2361, ldrMod4116, ldrMod1872, ldrMod3271, ldrMod82;

  for (const auto &kv : uniqueGbfs) {
    const auto &g = kv.second;
    if (g.raw.size() <= 4096U) {
      if (g.addr0 == 0x0C0000UL && g.len0 == 0x0363UL) ldrMod749  = g.raw;
      else if (g.relUpper.find("04_UEC") != std::string::npos && g.addr0 == 0x00F000UL) ldrMod2410 = g.raw;
      else if (g.relUpper.find("05_REC") != std::string::npos && g.addr0 == 0x00F000UL) ldrMod1887 = g.raw;
      else if (g.relUpper.find("16_ACC") != std::string::npos && g.addr0 == 0x000500UL) ldrMod122  = g.raw;
      else if (g.relUpper.find("16_ACC") != std::string::npos && g.addr0 == 0x000190UL) ldrMod3262 = g.raw;
      else if (g.relUpper.find("06_BCM") != std::string::npos && g.addr0 == 0x000500UL) ldrMod154  = g.raw;
      else if (g.relUpper.find("06_BCM") != std::string::npos && g.addr0 == 0x002000UL) ldrMod2361 = g.raw;
      else if (g.relUpper.find("06_BCM") != std::string::npos && g.addr0 == 0x001000UL) ldrMod4116 = g.raw;
      else if (g.relUpper.find("08_MIU") != std::string::npos && g.len0 == 0x000676UL)  ldrMod1872 = g.raw;
      else if (g.relUpper.find("08_MIU") != std::string::npos && g.len0 == 0x0004F7UL)  ldrMod3271 = g.raw;
      else if (g.addr0 == 0x000A00UL && g.len0 == 0x000379UL)                           ldrMod82   = g.raw;
    }
  }

  std::vector<GpackBuildInputCal> cals;
  for (const auto &kv : uniqueGbfs) {
    const auto &g = kv.second;
    if (g.raw.size() <= 4096U) continue; // Skip standalone RAM drivers

    const bool isBlsPath = (g.relUpper.find("BLS") != std::string::npos || g.relUpper.find("9460") != std::string::npos);
    GpackBuildInputCal bc{};
    bc.raw_app_gbf         = g.raw;
    bc.meta.target_sw_pn   = g.pn;
    bc.meta.arch_tag_addr  = g.addr0;
    bc.meta.body_mask      = GPACK_BODY_ALL;
    bc.meta.caps_flags     = GPACK_CAP_FACTORY_STOCK;
    std::memcpy(bc.meta.alpha_code, g.alpha, 4U);
    pushPnUnique(bc.meta.compat_hw_pns, 8U, g.pn);
    const uint32_t fnPn = extractPnFromFilename(g.fileName);
    if (fnPn != 0UL) pushPnUnique(bc.meta.compat_hw_pns, 8U, fnPn);

    // 1. 03_CIM (M16C/6N4)
    if (g.addr0 == 0x0D0000UL && g.len0 == 0x02BE00UL && !ldrMod749.empty()) {
      bc.meta.fmod_idx       = GD_FMOD_CIM;
      bc.meta.primary_algo27 = 0x0365U;
      bc.meta.chunk_bytes    = 256U;
      bc.raw_loader_gbf      = ldrMod749;
      if (g.pn == 12805099UL) {
        bc.meta.platform_mask = GPACK_PLAT_9440; bc.meta.era_mask = GPACK_ERA_A_03_05;
        bc.meta.my_min = 2003U; bc.meta.my_max = 2004U;
        bc.meta.caps_flags |= GPACK_CAP_GUNK_CUSTOM;
        for (uint32_t h : {12787851UL, 12787852UL, 12805098UL, 12805099UL}) pushPnUnique(bc.meta.compat_hw_pns, 8U, h);
        for (uint32_t o : {12786575UL, 12800625UL, 12801147UL}) pushPnUnique(bc.meta.older_sw_pns, 4U, o);
        std::snprintf(bc.meta.label, sizeof(bc.meta.label), "CIM 03-04 12805099AD");
      } else if (g.pn == 12804200UL) {
        bc.meta.platform_mask = GPACK_PLAT_9440; bc.meta.era_mask = GPACK_ERA_A_03_05;
        bc.meta.my_min = 2004U; bc.meta.my_max = 2004U;
        bc.meta.caps_flags |= GPACK_CAP_GUNK_CUSTOM;
        for (uint32_t h : {12802313UL, 12802314UL, 12804199UL, 12804200UL}) pushPnUnique(bc.meta.compat_hw_pns, 8U, h);
        std::snprintf(bc.meta.label, sizeof(bc.meta.label), "CIM 2004 12804200AA");
      } else if (g.pn == 12805566UL) {
        bc.meta.platform_mask = GPACK_PLAT_9440; bc.meta.era_mask = GPACK_ERA_A_03_05;
        bc.meta.my_min = 2005U; bc.meta.my_max = 2005U;
        bc.meta.caps_flags |= GPACK_CAP_GUNK_CUSTOM;
        for (uint32_t h : {12802313UL, 12802314UL, 12805565UL, 12805566UL}) pushPnUnique(bc.meta.compat_hw_pns, 8U, h);
        for (uint32_t o : {12805154UL}) pushPnUnique(bc.meta.older_sw_pns, 4U, o);
        std::snprintf(bc.meta.label, sizeof(bc.meta.label), "CIM 2005 12805566AB");
      } else if (g.pn == 12842079UL) {
        bc.meta.platform_mask = GPACK_PLAT_BOTH; bc.meta.era_mask = GPACK_ERA_B_06_09;
        bc.meta.my_min = 2006U; bc.meta.my_max = 2009U;
        bc.meta.caps_flags |= GPACK_CAP_GUNK_CUSTOM;
        for (uint32_t h : {12803037UL, 12803038UL, 12771236UL, 12769716UL}) pushPnUnique(bc.meta.compat_hw_pns, 8U, h);
        for (uint32_t o : {12771229UL, 12772782UL, 12778246UL, 12785505UL}) pushPnUnique(bc.meta.older_sw_pns, 4U, o);
        std::snprintf(bc.meta.label, sizeof(bc.meta.label), "CIM 06-09 12842079AA");
      } else if (g.pn == 12821667UL) {
        bc.meta.platform_mask = GPACK_PLAT_BOTH; bc.meta.era_mask = GPACK_ERA_C_07_11;
        bc.meta.my_min = 2009U; bc.meta.my_max = 2014U;
        bc.meta.caps_flags |= GPACK_CAP_GUNK_CUSTOM;
        for (uint32_t h : {12803038UL, 12821666UL, 12821667UL}) pushPnUnique(bc.meta.compat_hw_pns, 8U, h);
        for (uint32_t o : {12778248UL, 12780542UL}) pushPnUnique(bc.meta.older_sw_pns, 4U, o);
        std::snprintf(bc.meta.label, sizeof(bc.meta.label), "CIM 10-11 12821667BA");
      } else {
        continue;
      }
      cals.push_back(std::move(bc));
      continue;
    }

    // 2. 04_UEC (NEC 78K0)
    if (g.relUpper.find("04_UEC") != std::string::npos && !ldrMod2410.empty()) {
      bc.meta.fmod_idx       = GD_FMOD_UEC;
      bc.meta.platform_mask  = GPACK_PLAT_BOTH;
      bc.meta.era_mask       = GPACK_ERA_ALL;
      bc.meta.my_min         = 2003U; bc.meta.my_max = 2014U;
      bc.meta.primary_algo27 = 0xFF00U;
      bc.meta.chunk_bytes    = 240U;
      bc.raw_loader_gbf      = ldrMod2410;
      if (g.pn == 12783250UL) {
        bc.meta.caps_flags |= GPACK_CAP_GUNK_CUSTOM;
        for (uint32_t o : {12756395UL, 12762285UL, 12771036UL}) pushPnUnique(bc.meta.older_sw_pns, 4U, o);
      }
      std::snprintf(bc.meta.label, sizeof(bc.meta.label), "UEC %lu%s", static_cast<unsigned long>(g.pn), bc.meta.alpha_code);
      cals.push_back(std::move(bc));
      continue;
    }

    // 3. 05_REC (NEC 78K0 — 9440 12772126AE & 9460 BLS 12764433AD)
    if (g.relUpper.find("05_REC") != std::string::npos && !ldrMod1887.empty()) {
      bc.meta.fmod_idx       = GD_FMOD_REC;
      bc.meta.platform_mask  = (g.pn == 12764433UL) ? GPACK_PLAT_9460 : GPACK_PLAT_BOTH;
      bc.meta.era_mask       = GPACK_ERA_ALL;
      bc.meta.my_min         = 2003U; bc.meta.my_max = 2014U;
      bc.meta.primary_algo27 = 0xFF00U;
      bc.meta.chunk_bytes    = 240U;
      bc.raw_loader_gbf      = ldrMod1887;
      if (g.pn == 12772126UL || g.pn == 12764433UL) {
        bc.meta.caps_flags |= GPACK_CAP_GUNK_CUSTOM;
        if (g.pn == 12772126UL) {
          for (uint32_t o : {12756398UL, 12762288UL, 12769850UL}) pushPnUnique(bc.meta.older_sw_pns, 4U, o);
        }
      }
      std::snprintf(bc.meta.label, sizeof(bc.meta.label), "REC %lu%s", static_cast<unsigned long>(g.pn), bc.meta.alpha_code);
      cals.push_back(std::move(bc));
      continue;
    }

    // 4. 16_ACC (MC9S12 Push-Button 122 KB vs Facelift/BLS 3-Knob 246 KB)
    if (g.relUpper.find("16_ACC") != std::string::npos) {
      bc.meta.fmod_idx       = GD_FMOD_ACC;
      bc.meta.primary_algo27 = 0xFF00U;
      bc.meta.chunk_bytes    = 512U;
      if (g.addr0 == 0x008000UL && !ldrMod122.empty()) {
        bc.raw_loader_gbf     = ldrMod122;
        bc.meta.platform_mask = GPACK_PLAT_9440;
        bc.meta.era_mask      = static_cast<uint8_t>(GPACK_ERA_A_03_05 | GPACK_ERA_B_06_09);
        bc.meta.my_min        = 2003U; bc.meta.my_max = 2006U;
        if (g.pn == 12758248UL) {
          bc.meta.caps_flags |= GPACK_CAP_GUNK_CUSTOM;
          for (uint32_t o : {12755670UL, 12803214UL}) pushPnUnique(bc.meta.older_sw_pns, 4U, o);
        }
      } else if (g.addr0 == 0xFC0000UL && !ldrMod3262.empty()) {
        bc.raw_loader_gbf     = ldrMod3262;
        bc.meta.platform_mask = isBlsPath ? GPACK_PLAT_9460 : GPACK_PLAT_BOTH;
        bc.meta.era_mask      = GPACK_ERA_C_07_11;
        bc.meta.my_min        = isBlsPath ? 2006U : 2007U;
        bc.meta.my_max        = 2014U;
        if (bc.meta.target_sw_pn == 0UL) bc.meta.target_sw_pn = fnPn ? fnPn : 12772896UL;
        pushPnUnique(bc.meta.compat_hw_pns, 8U, bc.meta.target_sw_pn);
      } else {
        continue;
      }
      std::snprintf(bc.meta.label, sizeof(bc.meta.label), "ACC %lu%s",
                    static_cast<unsigned long>(bc.meta.target_sw_pn), bc.meta.alpha_code);
      cals.push_back(std::move(bc));
      continue;
    }

    // 5. 06_BCM (0x4000/MOD154, 0xE0000/MOD2361, 0xC0000/MOD4116)
    if (g.relUpper.find("06_BCM") != std::string::npos) {
      bc.meta.fmod_idx       = GD_FMOD_BCM;
      bc.meta.platform_mask  = isBlsPath ? GPACK_PLAT_9460 : GPACK_PLAT_9440;
      bc.meta.primary_algo27 = 0x0342U;
      bc.meta.chunk_bytes    = 512U;
      if (g.addr0 == 0x004000UL && !ldrMod154.empty()) {
        bc.raw_loader_gbf = ldrMod154;
        bc.meta.era_mask  = GPACK_ERA_B_06_09;
        bc.meta.my_min    = 2006U; bc.meta.my_max = 2006U;
      } else if (g.addr0 == 0x0E0000UL && !ldrMod2361.empty()) {
        bc.raw_loader_gbf = ldrMod2361;
        bc.meta.era_mask  = static_cast<uint8_t>(GPACK_ERA_A_03_05 | GPACK_ERA_B_06_09);
        bc.meta.my_min    = 2003U; bc.meta.my_max = 2006U;
      } else if (g.addr0 == 0x0C0000UL && !ldrMod4116.empty()) {
        bc.raw_loader_gbf = ldrMod4116;
        bc.meta.era_mask  = GPACK_ERA_C_07_11;
        bc.meta.my_min    = 2007U; bc.meta.my_max = 2014U;
      } else {
        continue;
      }
      std::snprintf(bc.meta.label, sizeof(bc.meta.label), "BCM %lu%s", static_cast<unsigned long>(g.pn), bc.meta.alpha_code);
      cals.push_back(std::move(bc));
      continue;
    }

    // 6. 08_MIU / IPC (8-Region Pre-Facelift vs 17-Region Facelift — Enforces Odometer Protection!)
    if (g.relUpper.find("08_MIU") != std::string::npos) {
      gunk_vtis::ParsedGmRegTableGbf pMiu{};
      if (!gunk_vtis::parseGmRegTableGbf(g.raw.data(), g.raw.size(), pMiu) ||
          !gunk_vtis::verifyMiuOdometerWriteProtection(pMiu)) {
        continue;
      }
      bc.meta.fmod_idx       = GD_FMOD_MIU;
      bc.meta.primary_algo27 = 0xFF00U;
      bc.meta.chunk_bytes    = 512U;
      if (g.nreg == 8U && !ldrMod1872.empty()) {
        bc.raw_loader_gbf     = ldrMod1872;
        bc.meta.platform_mask = GPACK_PLAT_9440;
        bc.meta.era_mask      = static_cast<uint8_t>(GPACK_ERA_A_03_05 | GPACK_ERA_B_06_09);
        bc.meta.my_min        = (g.pn == 12759341UL) ? 2003U : 2006U;
        bc.meta.my_max        = (g.pn == 12759341UL) ? 2005U : 2006U;
      } else if (g.nreg == 17U && !ldrMod3271.empty()) {
        bc.raw_loader_gbf     = ldrMod3271;
        bc.meta.platform_mask = isBlsPath ? GPACK_PLAT_BOTH : GPACK_PLAT_9440;
        bc.meta.era_mask      = GPACK_ERA_C_07_11;
        bc.meta.my_min        = (g.pn == 12769701UL || g.pn == 12772431UL) ? 2006U : ((fnPn == 12824523UL) ? 2010U : 2007U);
        bc.meta.my_max        = (g.pn == 12784999UL) ? 2009U : 2014U;
        if (fnPn == 12824523UL) bc.meta.target_sw_pn = 12824523UL;
      } else {
        continue;
      }
      std::snprintf(bc.meta.label, sizeof(bc.meta.label), "IPC %lu%s",
                    static_cast<unsigned long>(bc.meta.target_sw_pn), bc.meta.alpha_code);
      cals.push_back(std::move(bc));
      continue;
    }

    // 7. 17_DDM / 18_PDM / 19_RLDM / 20_RRDM (MOD82 / MOD4224 @ 0x0A00)
    if (!ldrMod82.empty() && g.addr0 == 0x000E00UL) {
      if (g.relUpper.find("17_DDM") != std::string::npos)      { bc.meta.fmod_idx = GD_FMOD_DDM; bc.meta.sub_unit = 0U; }
      else if (g.relUpper.find("18_PDM") != std::string::npos) { bc.meta.fmod_idx = GD_FMOD_PDM; bc.meta.sub_unit = 0U; }
      else if (g.relUpper.find("19_RLDM") != std::string::npos){ bc.meta.fmod_idx = GD_FMOD_DDM; bc.meta.sub_unit = 1U; }
      else if (g.relUpper.find("20_RRDM") != std::string::npos){ bc.meta.fmod_idx = GD_FMOD_PDM; bc.meta.sub_unit = 2U; }
      else continue;

      bc.raw_loader_gbf      = ldrMod82;
      bc.meta.platform_mask  = isBlsPath ? GPACK_PLAT_9460 : GPACK_PLAT_9440;
      bc.meta.body_mask      = (g.relUpper.find("CONVERTIBLE") != std::string::npos) ? GPACK_BODY_CONVERT : GPACK_BODY_SEDAN_WAG;
      bc.meta.era_mask       = (g.relUpper.find("2010") != std::string::npos || g.relUpper.find("MOD42") != std::string::npos || g.relUpper.find("MOD43") != std::string::npos)
                                   ? GPACK_ERA_C_07_11
                                   : static_cast<uint8_t>(GPACK_ERA_A_03_05 | GPACK_ERA_B_06_09);
      bc.meta.my_min         = (bc.meta.era_mask == GPACK_ERA_C_07_11) ? 2007U : 2003U;
      bc.meta.my_max         = (bc.meta.era_mask == GPACK_ERA_C_07_11) ? 2014U : 2006U;
      bc.meta.primary_algo27 = 0x0339U;
      bc.meta.chunk_bytes    = 512U;
      std::snprintf(bc.meta.label, sizeof(bc.meta.label), "DOOR %lu%s", static_cast<unsigned long>(g.pn), bc.meta.alpha_code);
      cals.push_back(std::move(bc));
      continue;
    }
  }

  if (cals.empty()) {
    if (outErr) *outErr = "No recognized 9440 or 9460 .gbf calibrations found in: " + rootDirUtf8;
    return false;
  }

  return buildGpackContainerBuffer(cals, true, outGpackBytes, outSummary, outErr);
#endif
}

} // namespace gunk_gpack
