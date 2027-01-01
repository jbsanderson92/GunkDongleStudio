/*
 * GunkDongleStudio(TM) v2.2 - Offline Local-Install Security Vault
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "studio_sec_local.h"
#include "gunk_virtual_tis.h"

#include <commdlg.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <mutex>
#include <vector>

namespace gd_studio {
namespace sec_local {

namespace {

static constexpr uint32_t kVaultMagic          = 0x31564353UL; // 'SCV1'
static constexpr uint16_t kVaultVersion        = 0x0001U;
static constexpr size_t   kExtTablesBytes      = 3U * 256U * 13U; // 9,984 B
static constexpr uint32_t kTech2CardExactBytes = 33554432UL;      // 32 MB PCMCIA image
static constexpr uint32_t kTech268kOffset      = 0x0050AD66UL;
static constexpr size_t   kTech268kLen         = 66U;
static constexpr uint32_t kTech2ChOffset       = 0x005D28FEUL;
static constexpr size_t   kTech2ChCount        = 193U;
static constexpr size_t   kTech2ChStride       = 52U;
static constexpr uint32_t kSsaOffset           = 0x00FE0000UL;
static constexpr size_t   kSsaLen              = 714U;

static constexpr uint16_t kVaultFlgAuthorized  = (1U << 0);
static constexpr uint16_t kVaultFlg68kOk       = (1U << 1);
static constexpr uint16_t kVaultFlgChOk        = (1U << 2);
static constexpr uint16_t kVaultFlgExtTables   = (1U << 3);
static constexpr uint16_t kVaultFlgOffline     = (1U << 4);
static constexpr uint16_t kVaultFlgRawPipe     = (1U << 5);

#pragma pack(push, 1)
struct VaultChannelRec {
  uint16_t reqId;
  uint16_t respId;
  uint16_t secAlgoId;
  uint8_t  reqLevel;
  uint8_t  keyLevel;
};
static_assert(sizeof(VaultChannelRec) == 8U, "VaultChannelRec must be 8 bytes");

struct VaultHeader {
  uint32_t magic;
  uint16_t version;
  uint16_t flags;
  uint32_t hwSalt;
  uint32_t payloadLen;
  char     activeVin[18];
  uint16_t modelYear;
  char     tisSerial[12];
  char     immoPin[5];
  char     infoPin[5];
  uint8_t  solvedCount;
  uint8_t  vinSlotCount;
  uint16_t channelCount;
  uint16_t xorConstFF01;
  uint8_t  reserved[16];
};
static_assert(sizeof(VaultHeader) == 80U, "VaultHeader must be 80 bytes");

struct VaultPayloadBase {
  uint8_t         ssaBlock[kSsaLen];
  uint8_t         solver68k[kTech268kLen];
  VaultChannelRec channels[kTech2ChCount];
};
#pragma pack(pop)

struct BuiltinChanDef {
  uint16_t reqId;
  uint16_t respId;
  uint16_t algoId;
  uint8_t  reqLvl;
  uint8_t  keyLvl;
};

constexpr BuiltinChanDef kDefaultChannels[] = {
  {0x07E1U, 0x07E9U, 0x032FU, 0x01U, 0x02U}, // AW55-50SN TCM primary
  {0x07E2U, 0x07EAU, 0x032FU, 0x01U, 0x02U}, // AW55-50SN TCM MY2003 fallback
  {0x0245U, 0x0645U, 0x0365U, 0x01U, 0x02U}, // CIM P-Bus (and 16_ACC on I-Bus fallback)
  {0x0241U, 0x0641U, 0x0365U, 0x01U, 0x02U}, // CIM / BCM I-Bus
  {0x07E0U, 0x07E8U, 0xFF11U, 0x01U, 0x02U}, // Trionic 8 ECM ($27 01)
  {0x07E0U, 0x07E8U, 0xFF12U, 0xFBU, 0xFCU}, // Trionic 8 ECM ($27 FB)
  {0x07E0U, 0x07E8U, 0xFF13U, 0xFDU, 0xFEU}, // Trionic 8 ECM & MCP ($27 FD)
  {0x0246U, 0x0646U, 0x0341U, 0x01U, 0x02U}, // MIU
  {0x0247U, 0x0647U, 0x0347U, 0x01U, 0x02U}, // ICM
  {0x0258U, 0x0658U, 0x0358U, 0x01U, 0x02U}, // EHU
  {0x024FU, 0x064FU, 0x034FU, 0x01U, 0x02U}, // 04_UEC 9440 I-Bus
  {0x0249U, 0x0649U, 0x0349U, 0x01U, 0x02U}, // 05_REC 9440 I-Bus
  {0x0242U, 0x0642U, 0x0342U, 0x01U, 0x02U}, // BCM
  {0x0243U, 0x0643U, 0x0343U, 0x01U, 0x02U}, // DDM alt
  {0x0248U, 0x0648U, 0x0348U, 0x01U, 0x02U}, // PDM / ACC I-Bus
  {0x0252U, 0x0652U, 0x0339U, 0x01U, 0x02U}, // DDM 9440 I-Bus
  {0x0253U, 0x0653U, 0x0339U, 0x01U, 0x02U}, // PDM 9440 I-Bus
  {0x0254U, 0x0654U, 0x0339U, 0x01U, 0x02U}, // RLDM 9440 I-Bus
  {0x0255U, 0x0655U, 0x0339U, 0x01U, 0x02U}, // RRDM 9440 I-Bus
};

struct VaultRuntime {
  bool             loaded       = false;
  bool             hasExtTables = false;
  bool             hasSsaAuth   = false;
  VaultHeader      hdr{};
  VaultPayloadBase base{};
  uint8_t          extTables[kExtTablesBytes]{};
  std::wstring     sourceNote;
};

std::mutex   g_secMtx;
VaultRuntime g_rt;
bool         g_autoDiscoverTried = false;

inline bool isStepTableOpcode(uint8_t op) {
  switch (op) {
    case 0x05U: case 0x14U: case 0x2AU: case 0x37U:
    case 0x4CU: case 0x52U: case 0x6BU: case 0x75U:
    case 0x7EU: case 0x98U: case 0xF8U:
      return true;
    default:
      return false;
  }
}

inline uint16_t rdLe16(const uint8_t *p) {
  return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

inline uint32_t rdLe32(const uint8_t *p) {
  return (uint32_t)p[0] |
         ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

inline bool isBuiltin68kAlgo(uint16_t algo) {
  return (algo == 0xFF01U) || (algo == 0xFF02U) || ((algo & 0xFFU) == 0U) ||
         (algo == kAlgoTrionic8Lvl01) || (algo == kAlgoTrionic8LvlFB) ||
         (algo == kAlgoTrionic8LvlFD) || (algo == kAlgoTrionic7M0)    ||
         (algo == kAlgoTrionic7M1)    || (algo == kAlgoCimSaabNative);
}

inline uint16_t calcTrionic8BaseSeed(uint16_t seed) {
  const uint16_t rot = (uint16_t)((seed >> 5U) | (seed << 11U));
  return (uint16_t)(rot + 0xB988U);
}

inline uint16_t calcBuiltin68kSeedKey(uint16_t seed, uint16_t algo, uint16_t extractedXor) {
  if (algo == kAlgoTrionic8Lvl01) {
    return calcTrionic8BaseSeed(seed);
  }
  if (algo == kAlgoTrionic8LvlFB) {
    uint16_t k = (uint16_t)(calcTrionic8BaseSeed(seed) ^ 0x8749U);
    k = (uint16_t)(k + 0x06D3U);
    return (uint16_t)(k ^ 0xCFDFU);
  }
  if (algo == kAlgoTrionic8LvlFD) {
    uint16_t k = (uint16_t)(calcTrionic8BaseSeed(seed) / 3U);
    k = (uint16_t)(k ^ 0x8749U);
    k = (uint16_t)(k + 0x0ACFU);
    return (uint16_t)(k ^ 0x81BFU);
  }
  if (algo == kAlgoTrionic7M0) {
    uint16_t k = (uint16_t)((seed << 2U) & 0xFFFFU);
    k = (uint16_t)(k ^ 0x8142U);
    return (uint16_t)(k - 0x2356U);
  }
  if (algo == kAlgoTrionic7M1) {
    uint16_t k = (uint16_t)((seed << 2U) & 0xFFFFU);
    k = (uint16_t)(k ^ 0x4081U);
    return (uint16_t)(k - 0x1F6FU);
  }
  if (algo == kAlgoCimSaabNative) {
    uint16_t k = (uint16_t)(seed + 0x9130U);
    k = (uint16_t)((k >> 8U) | (k << 8U));
    return (uint16_t)(0x3FC7U - k);
  }
  if (algo == 0xFF01U) return (extractedXor != 0U) ? (uint16_t)(~(seed ^ extractedXor)) : calcTrionic8BaseSeed(seed);
  if (algo == 0xFF02U) return seed;
  return (uint16_t)(~seed);
}

inline bool isBuiltin68kSolved(uint16_t seed, uint16_t algo, uint16_t key) {
  if (algo == 0xFF02U) return key == seed;
  if ((algo & 0xFFU) == 0U) return key == (uint16_t)(~seed);
  return (key != 0x0000U) && (key != 0xFFFFU);
}

uint16_t calcFourRoundFromTable(uint16_t seed, uint16_t algo,
                                const uint8_t *tbl0,
                                const uint8_t *tbl1,
                                const uint8_t *tbl2) {
  if (!tbl0 || !tbl1 || !tbl2) return 0U;
  if (algo == 0x03FCU) algo = 0x034FU;
  uint16_t val = seed;
  const uint8_t hiLo = (uint8_t)((algo >> 8) & 0x0FU);
  const uint8_t hiHi = (uint8_t)((algo >> 12) & 0x0FU);
  const uint8_t *tbl = (hiLo == 3U) ? ((hiHi == 1U) ? tbl2 : tbl1) : tbl0;
  const size_t off   = (size_t)(algo & 0xFFU) * 13U;

  for (uint8_t step = 0U; step < 4U; ++step) {
    const uint8_t  op   = tbl[off + 1U + step * 3U];
    const uint8_t  a0   = tbl[off + 2U + step * 3U];
    const uint8_t  a1   = tbl[off + 3U + step * 3U];
    const uint16_t be16 = (uint16_t)(((uint16_t)a0 << 8) | a1);
    const uint16_t le16 = (uint16_t)(a0 | ((uint16_t)a1 << 8));
    switch (op) {
      case 0x05U:
        val = (uint16_t)((val << 8) | (val >> 8));
        break;
      case 0x14U:
        val = (uint16_t)(val + be16);
        break;
      case 0x2AU:
        val = (uint16_t)(~val);
        if (a0 < a1) val++;
        break;
      case 0x37U:
        val &= le16;
        break;
      case 0x4CU: {
        const uint8_t s = (uint8_t)(a0 & 0x0FU);
        if (s != 0U) val = (uint16_t)((val << s) | (val >> (16U - s)));
        break;
      }
      case 0x52U:
        val |= le16;
        break;
      case 0x6BU: {
        const uint8_t s = (uint8_t)(a1 & 0x0FU);
        if (s != 0U) val = (uint16_t)((val >> s) | (val << (16U - s)));
        break;
      }
      case 0x75U:
        val = (uint16_t)(val + le16);
        break;
      case 0x7EU:
        val = (uint16_t)((val << 8) | (val >> 8));
        val = (uint16_t)(val + ((a0 < a1) ? le16 : be16));
        break;
      case 0x98U:
        val = (uint16_t)(val - be16);
        break;
      case 0xF8U:
        val = (uint16_t)(val - le16);
        break;
      default:
        break;
    }
  }
  return val;
}

bool parse68kSolverBlock(const uint8_t blk[kTech268kLen], uint16_t &outXorFF01) {
  const bool sigOk = (blk[0x0C] == 0x0CU && blk[0x0D] == 0x40U && blk[0x0E] == 0xFFU && blk[0x0F] == 0x00U) &&
                     (blk[0x12] == 0x0CU && blk[0x13] == 0x40U && blk[0x14] == 0xFFU && blk[0x15] == 0x01U) &&
                     (blk[0x18] == 0x0CU && blk[0x19] == 0x40U && blk[0x1A] == 0xFFU && blk[0x1B] == 0x02U) &&
                     (blk[0x26] == 0x30U && blk[0x27] == 0x3CU);
  if (!sigOk) {
    outXorFF01 = 0U;
    return false;
  }
  outXorFF01 = (uint16_t)(((uint16_t)blk[0x28] << 8) | blk[0x29]);
  return true;
}

bool isValidTisSerial(const uint8_t s10[10]) {
  if (!s10 || s10[0] != 'S') return false;
  bool nonZeroDigit = false;
  for (uint8_t i = 1U; i < 10U; ++i) {
    if (s10[i] < '0' || s10[i] > '9') return false;
    if (s10[i] != '0') nonZeroDigit = true;
  }
  return nonZeroDigit;
}

bool isValidVinSlot(const uint8_t *slot) {
  if (!slot || slot[0] == 0xFFU || slot[0] == 0x00U) return false;
  for (uint8_t i = 0U; i < 17U; ++i) {
    const uint8_t c = slot[i];
    if (c <= 0x20U || c >= 0x7FU) return false;
  }
  return true;
}

bool isValidSeedSlot(const uint8_t slot[8]) {
  if (!slot) return false;
  const uint32_t algo32 = ((uint32_t)slot[0] << 24) |
                          ((uint32_t)slot[1] << 16) |
                          ((uint32_t)slot[2] << 8)  |
                          (uint32_t)slot[3];
  if (algo32 == 0xFFFFFFFFUL || algo32 == 0x00000000UL) return false;
  if ((algo32 >> 16) == 0xFFFFU) return false;
  return true;
}

bool isSsaAuthorized(const uint8_t *ssa, uint8_t *outSolved = nullptr, uint8_t *outVinCnt = nullptr) {
  if (outSolved) *outSolved = 0U;
  if (outVinCnt) *outVinCnt = 0U;
  if (!ssa || ssa[0x00] != 0xB1U || ssa[0x01] != 0x00U) return false;
  if (!isValidTisSerial(ssa + 0x02U)) return false;

  uint8_t vinCnt = 0U;
  for (uint8_t i = 0U; i < 11U; ++i) {
    if (isValidVinSlot(ssa + 0x14U + (i * 26U))) vinCnt++;
  }
  if (vinCnt == 0U) return false;

  uint8_t solved = 0U;
  uint8_t pending = 0U;
  for (uint8_t i = 0U; i < 51U; ++i) {
    const uint8_t *st = ssa + 0x132U + (i * 8U);
    if (!isValidSeedSlot(st)) continue;
    const uint16_t algo16 = (uint16_t)(((uint16_t)st[2] << 8) | st[3]);
    const uint16_t seed16 = (uint16_t)(((uint16_t)st[4] << 8) | st[5]);
    const uint16_t key16  = (uint16_t)(((uint16_t)st[6] << 8) | st[7]);
    if (seed16 == 0x0000U || seed16 == 0xFFFFU || key16 == 0x0000U || key16 == 0xFFFFU) {
      pending++;
      continue;
    }
    if (isBuiltin68kAlgo(algo16) && !isBuiltin68kSolved(seed16, algo16, key16)) {
      pending++;
      continue;
    }
    solved++;
  }
  if (outSolved) *outSolved = solved;
  if (outVinCnt) *outVinCnt = vinCnt;
  return (solved > 0U) && (pending == 0U);
}

uint32_t computeWindowsMachineSalt() {
  std::wstring seedStr;
  HKEY hk = nullptr;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography",
                    0, KEY_READ | KEY_WOW64_64KEY, &hk) == ERROR_SUCCESS) {
    wchar_t guidBuf[128] = {};
    DWORD type = 0, cb = sizeof(guidBuf) - sizeof(wchar_t);
    if (RegQueryValueExW(hk, L"MachineGuid", nullptr, &type,
                         reinterpret_cast<LPBYTE>(guidBuf), &cb) == ERROR_SUCCESS &&
        type == REG_SZ && guidBuf[0] != L'\0') {
      seedStr = guidBuf;
    }
    RegCloseKey(hk);
  }
  if (seedStr.empty()) {
    DWORD volSer = 0;
    GetVolumeInformationW(L"C:\\", nullptr, 0, &volSer, nullptr, nullptr, nullptr, 0);
    wchar_t comp[MAX_COMPUTERNAME_LENGTH + 4] = {};
    DWORD cch = MAX_COMPUTERNAME_LENGTH + 1;
    GetComputerNameW(comp, &cch);
    seedStr = std::wstring(comp) + L"_" + std::to_wstring(volSer);
  }

  uint32_t h = 0x811C9DC5UL;
  for (wchar_t wc : seedStr) {
    const uint16_t u = (uint16_t)towupper(wc);
    h ^= (uint8_t)(u & 0xFFU);
    h *= 0x01000193UL;
    h ^= (uint8_t)((u >> 8) & 0xFFU);
    h *= 0x01000193UL;
  }
  h ^= 0x53414142UL;
  return (h != 0U) ? h : 0x53414142UL;
}

void xorObfuscateVaultPayload(uint8_t *buf, size_t len, uint32_t hwSalt) {
  uint32_t state = hwSalt ^ 0xA5C35A3CUL;
  if (state == 0U) state = 0x6D2B79F5UL;
  for (size_t i = 0U; i < len; ++i) {
    if ((i & 3U) == 0U) {
      state += 0x9E3779B9UL;
      uint32_t z = state;
      z = (z ^ (z >> 16U)) * 0x85EBCA6BUL;
      z = (z ^ (z >> 13U)) * 0xC2B2AE35UL;
      z = z ^ (z >> 16U);
      buf[i] ^= (uint8_t)(z & 0xFFU);
      if (i + 1U < len) buf[i + 1U] ^= (uint8_t)((z >> 8U) & 0xFFU);
      if (i + 2U < len) buf[i + 2U] ^= (uint8_t)((z >> 16U) & 0xFFU);
      if (i + 3U < len) buf[i + 3U] ^= (uint8_t)((z >> 24U) & 0xFFU);
      i += 3U;
    }
  }
}

// ============================================================================
// Clean-Room RFC 1951 DEFLATE & PKZIP (.jar) In-Memory Passive Reader
// ============================================================================
struct HuffTable {
  static constexpr int kMaxBits = 15;
  int                  counts[kMaxBits + 1]{};
  int                  symbols[320]{};

  bool build(const uint8_t *lengths, int numSyms) {
    memset(counts, 0, sizeof(counts));
    for (int i = 0; i < numSyms; ++i) {
      if (lengths[i] > kMaxBits) return false;
      counts[lengths[i]]++;
    }
    if (counts[0] == numSyms) {
      return true;
    }
    int left = 1;
    for (int len = 1; len <= kMaxBits; ++len) {
      left <<= 1;
      left -= counts[len];
      if (left < 0) return false;
    }
    int offs[kMaxBits + 1]{};
    for (int len = 1; len < kMaxBits; ++len) {
      offs[len + 1] = offs[len] + counts[len];
    }
    for (int sym = 0; sym < numSyms; ++sym) {
      if (lengths[sym] != 0U) {
        symbols[offs[lengths[sym]]++] = sym;
      }
    }
    return true;
  }
};

struct BitReader {
  const uint8_t *src  = nullptr;
  size_t         len  = 0;
  size_t         pos  = 0;
  uint32_t       bitbuf = 0;
  int            bitcnt = 0;

  bool ensureBits(int n) {
    while (bitcnt < n) {
      if (pos >= len) return false;
      bitbuf |= ((uint32_t)src[pos++]) << bitcnt;
      bitcnt += 8;
    }
    return true;
  }

  bool readBits(int n, uint32_t &out) {
    if (n == 0) { out = 0; return true; }
    if (!ensureBits(n)) return false;
    out = bitbuf & ((1UL << n) - 1UL);
    bitbuf >>= n;
    bitcnt -= n;
    return true;
  }

  void alignToByte() {
    const int drop = bitcnt & 7;
    bitbuf >>= drop;
    bitcnt -= drop;
  }

  bool decodeSym(const HuffTable &ht, int &outSym) {
    int code  = 0;
    int first = 0;
    int index = 0;
    for (int len = 1; len <= HuffTable::kMaxBits; ++len) {
      uint32_t bit = 0;
      if (!readBits(1, bit)) return false;
      code |= (int)bit;
      const int cnt = ht.counts[len];
      if ((code - cnt) < first) {
        outSym = ht.symbols[index + (code - first)];
        return true;
      }
      index += cnt;
      first += cnt;
      first <<= 1;
      code <<= 1;
    }
    return false;
  }
};

bool inflateDeflateRaw(const uint8_t *comp, size_t compLen, size_t maxOutBytes, std::vector<uint8_t> &out) {
  out.clear();
  if (!comp || compLen == 0U) return false;
  out.reserve(std::min<size_t>(maxOutBytes, compLen * 3U + 4096U));

  static constexpr uint16_t kLenBase[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
  };
  static constexpr uint8_t kLenExtra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
  };
  static constexpr uint16_t kDistBase[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
  };
  static constexpr uint8_t kDistExtra[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
  };
  static constexpr uint8_t kOrder[19] = {
    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
  };

  BitReader br{comp, compLen, 0U, 0U, 0};
  uint32_t bfinal = 0;
  do {
    uint32_t btype = 0;
    if (!br.readBits(1, bfinal) || !br.readBits(2, btype)) return false;

    if (btype == 0U) {
      br.alignToByte();
      uint32_t b0 = 0, b1 = 0, b2 = 0, b3 = 0;
      if (!br.readBits(8, b0) || !br.readBits(8, b1) || !br.readBits(8, b2) || !br.readBits(8, b3)) {
        return false;
      }
      const uint16_t blkLen  = (uint16_t)(b0 | (b1 << 8));
      const uint16_t blkNlen = (uint16_t)(b2 | (b3 << 8));
      if ((uint16_t)(~blkNlen) != blkLen) return false;
      if (out.size() + blkLen > maxOutBytes) return false;
      for (uint16_t i = 0; i < blkLen; ++i) {
        uint32_t byteVal = 0;
        if (!br.readBits(8, byteVal)) return false;
        out.push_back((uint8_t)byteVal);
      }
    } else if (btype == 1U || btype == 2U) {
      HuffTable litLenTbl, distTbl;
      if (btype == 1U) {
        uint8_t llLens[288];
        uint8_t dLens[30];
        for (int i = 0; i <= 143; ++i)   llLens[i] = 8;
        for (int i = 144; i <= 255; ++i) llLens[i] = 9;
        for (int i = 256; i <= 279; ++i) llLens[i] = 7;
        for (int i = 280; i <= 287; ++i) llLens[i] = 8;
        for (int i = 0; i < 30; ++i)     dLens[i]  = 5;
        if (!litLenTbl.build(llLens, 288) || !distTbl.build(dLens, 30)) return false;
      } else {
        uint32_t hlit = 0, hdist = 0, hclen = 0;
        if (!br.readBits(5, hlit) || !br.readBits(5, hdist) || !br.readBits(4, hclen)) return false;
        const int nLit  = (int)hlit + 257;
        const int nDist = (int)hdist + 1;
        const int nClen = (int)hclen + 4;
        if (nLit > 286 || nDist > 30) return false;

        uint8_t codeLens[19]{};
        for (int i = 0; i < nClen; ++i) {
          uint32_t v = 0;
          if (!br.readBits(3, v)) return false;
          codeLens[kOrder[i]] = (uint8_t)v;
        }
        HuffTable codeTbl;
        if (!codeTbl.build(codeLens, 19)) return false;

        uint8_t lens[320]{};
        int idx = 0;
        const int total = nLit + nDist;
        while (idx < total) {
          int sym = 0;
          if (!br.decodeSym(codeTbl, sym)) return false;
          if (sym < 16) {
            lens[idx++] = (uint8_t)sym;
          } else {
            uint32_t rep = 0;
            uint8_t  val = 0;
            if (sym == 16) {
              if (idx == 0 || !br.readBits(2, rep)) return false;
              val = lens[idx - 1];
              rep += 3U;
            } else if (sym == 17) {
              if (!br.readBits(3, rep)) return false;
              rep += 3U;
            } else {
              if (!br.readBits(7, rep)) return false;
              rep += 11U;
            }
            if (idx + (int)rep > total) return false;
            for (uint32_t k = 0; k < rep; ++k) lens[idx++] = val;
          }
        }
        if (lens[256] == 0U) return false;
        if (!litLenTbl.build(lens, nLit) || !distTbl.build(lens + nLit, nDist)) return false;
      }

      while (true) {
        int sym = 0;
        if (!br.decodeSym(litLenTbl, sym)) return false;
        if (sym < 256) {
          if (out.size() >= maxOutBytes) return false;
          out.push_back((uint8_t)sym);
        } else if (sym == 256) {
          break;
        } else {
          sym -= 257;
          if (sym < 0 || sym >= 29) return false;
          uint32_t extL = 0;
          if (!br.readBits(kLenExtra[sym], extL)) return false;
          const size_t matchLen = (size_t)kLenBase[sym] + extL;

          int dsym = 0;
          if (!br.decodeSym(distTbl, dsym) || dsym < 0 || dsym >= 30) return false;
          uint32_t extD = 0;
          if (!br.readBits(kDistExtra[dsym], extD)) return false;
          const size_t dist = (size_t)kDistBase[dsym] + extD;
          if (dist == 0U || dist > out.size() || (out.size() + matchLen) > maxOutBytes) return false;

          for (size_t k = 0; k < matchLen; ++k) {
            out.push_back(out[out.size() - dist]);
          }
        }
      }
    } else {
      return false;
    }
  } while (bfinal == 0U);

  return true;
}

bool asciiContainsIgnoreCase(const std::string &haystack, const char *needle) {
  std::string h = haystack;
  std::string n = needle ? needle : "";
  for (char &c : h) c = (char)tolower((unsigned char)c);
  for (char &c : n) c = (char)tolower((unsigned char)c);
  return !n.empty() && h.find(n) != std::string::npos;
}

bool asciiEndsWithIgnoreCase(const std::string &s, const char *suffix) {
  const size_t sl = suffix ? strlen(suffix) : 0U;
  if (s.size() < sl) return false;
  return _stricmp(s.c_str() + (s.size() - sl), suffix) == 0;
}

bool wideEndsWithIgnoreCase(const std::wstring &s, const wchar_t *suffix) {
  const size_t sl = suffix ? wcslen(suffix) : 0U;
  if (s.size() < sl) return false;
  return _wcsicmp(s.c_str() + (s.size() - sl), suffix) == 0;
}

// Passively scans a .jar / .zip buffer in memory for *security*.dll or sec_tables.bin and extracts 9,984 B step tables
bool extractStepTablesFromJarMemory(const uint8_t *jarBuf, size_t jarLen, uint8_t outTables9984[kExtTablesBytes]) {
  if (!jarBuf || jarLen < 30U) return false;

  auto tryLocalEntry = [&](size_t lfhOff, uint32_t cdCompSz, uint32_t cdUncompSz, uint32_t cdCrc) -> bool {
    if (lfhOff + 30U > jarLen) return false;
    if (rdLe32(jarBuf + lfhOff) != 0x04034B50UL) return false;
    const uint16_t method   = rdLe16(jarBuf + lfhOff + 8U);
    const uint32_t lfhCrc   = rdLe32(jarBuf + lfhOff + 14U);
    const uint32_t lfhComp  = rdLe32(jarBuf + lfhOff + 18U);
    const uint32_t lfhUncomp= rdLe32(jarBuf + lfhOff + 22U);
    const uint16_t fnLen    = rdLe16(jarBuf + lfhOff + 26U);
    const uint16_t exLen    = rdLe16(jarBuf + lfhOff + 28U);
    const size_t   dataOff  = lfhOff + 30U + fnLen + exLen;

    const uint32_t compSz   = (cdCompSz != 0U) ? cdCompSz : lfhComp;
    const uint32_t uncompSz = (cdUncompSz != 0U) ? cdUncompSz : lfhUncomp;
    const uint32_t expCrc   = (cdCrc != 0U) ? cdCrc : lfhCrc;

    if (fnLen == 0U || dataOff > jarLen || compSz == 0U || (dataOff + compSz) > jarLen) return false;
    std::string entryName(reinterpret_cast<const char *>(jarBuf + lfhOff + 30U), fnLen);
    const bool candidate = (asciiEndsWithIgnoreCase(entryName, ".dll") && asciiContainsIgnoreCase(entryName, "sec")) ||
                           asciiEndsWithIgnoreCase(entryName, "sec_tables.bin");
    if (!candidate) return false;
    if (uncompSz > 0U && (uncompSz < kExtTablesBytes || uncompSz > 8UL * 1024UL * 1024UL)) return false;

    std::vector<uint8_t> rawEntry;
    if (method == 0U) {
      rawEntry.assign(jarBuf + dataOff, jarBuf + dataOff + compSz);
    } else if (method == 8U) {
      if (!inflateDeflateRaw(jarBuf + dataOff, compSz, 8UL * 1024UL * 1024UL, rawEntry)) {
        return false;
      }
    } else {
      return false;
    }

    if (expCrc != 0U && !rawEntry.empty()) {
      const uint32_t calcCrc = gunkdong_crc32_ieee(rawEntry.data(), (uint32_t)rawEntry.size());
      if (calcCrc != expCrc) return false;
    }

    size_t tblOff = 0U;
    if (findContiguousStepTables9984(rawEntry.data(), rawEntry.size(), tblOff)) {
      memcpy(outTables9984, rawEntry.data() + tblOff, kExtTablesBytes);
      return true;
    }
    return false;
  };

  // 1. Central Directory walk from EOCD (handles data-descriptor JARs cleanly!)
  const size_t minSearch = (jarLen > 65558U) ? (jarLen - 65558U) : 0U;
  for (size_t pos = jarLen - 22U; pos >= minSearch; --pos) {
    if (rdLe32(jarBuf + pos) == 0x06054B50UL) {
      const uint16_t cdCount = rdLe16(jarBuf + pos + 10U);
      const uint32_t cdSize  = rdLe32(jarBuf + pos + 12U);
      const uint32_t cdOff   = rdLe32(jarBuf + pos + 16U);
      if ((size_t)cdOff + (size_t)cdSize <= jarLen) {
        size_t cur = cdOff;
        for (uint16_t idx = 0U; idx < cdCount && (cur + 46U) <= jarLen; ++idx) {
          if (rdLe32(jarBuf + cur) != 0x02014B50UL) break;
          const uint32_t crc     = rdLe32(jarBuf + cur + 16U);
          const uint32_t compSz  = rdLe32(jarBuf + cur + 20U);
          const uint32_t uncompSz= rdLe32(jarBuf + cur + 24U);
          const uint16_t fnLen   = rdLe16(jarBuf + cur + 28U);
          const uint16_t exLen   = rdLe16(jarBuf + cur + 30U);
          const uint16_t cmLen   = rdLe16(jarBuf + cur + 32U);
          const uint32_t lfhOff  = rdLe32(jarBuf + cur + 42U);
          if (tryLocalEntry(lfhOff, compSz, uncompSz, crc)) {
            return true;
          }
          cur += 46U + fnLen + exLen + cmLen;
        }
      }
      break;
    }
    if (pos == minSearch) break;
  }

  // 2. Fallback Local File Header linear scan
  size_t off = 0U;
  while (off + 30U <= jarLen) {
    if (rdLe32(jarBuf + off) == 0x04034B50UL) {
      if (tryLocalEntry(off, 0U, 0U, 0U)) return true;
      const uint32_t compSz = rdLe32(jarBuf + off + 18U);
      const uint16_t fnLen  = rdLe16(jarBuf + off + 26U);
      const uint16_t exLen  = rdLe16(jarBuf + off + 28U);
      const size_t nextOff  = off + 30U + fnLen + exLen + compSz;
      if (nextOff <= off) break;
      off = nextOff;
    } else {
      off++;
    }
  }
  return false;
}

bool readFileSlicePassive(const std::wstring &path, uint64_t offset, size_t len, uint8_t *dst) {
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ,
                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER pos = {};
  pos.QuadPart = (LONGLONG)offset;
  if (!SetFilePointerEx(hf, pos, nullptr, FILE_BEGIN)) {
    CloseHandle(hf);
    return false;
  }
  DWORD got = 0;
  const bool ok = ReadFile(hf, dst, (DWORD)len, &got, nullptr) && (got == (DWORD)len);
  CloseHandle(hf);
  return ok;
}

bool readEntireFilePassive(const std::wstring &path, size_t maxBytes, std::vector<uint8_t> &out) {
  out.clear();
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ,
                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER sz = {};
  if (!GetFileSizeEx(hf, &sz) || sz.QuadPart <= 0 || (uint64_t)sz.QuadPart > maxBytes) {
    CloseHandle(hf);
    return false;
  }
  out.resize((size_t)sz.QuadPart);
  DWORD got = 0;
  const bool ok = ReadFile(hf, out.data(), (DWORD)out.size(), &got, nullptr) && (got == (DWORD)out.size());
  CloseHandle(hf);
  if (!ok) out.clear();
  return ok;
}

bool getFileSizePassive(const std::wstring &path, uint64_t &outSize) {
  outSize = 0;
  WIN32_FILE_ATTRIBUTE_DATA fad = {};
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return false;
  if ((fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) return false;
  outSize = ((uint64_t)fad.nFileSizeHigh << 32) | (uint64_t)fad.nFileSizeLow;
  return true;
}

struct ExtractedParts {
  bool            haveExtTables = false;
  bool            haveSsa       = false;
  bool            have68k       = false;
  uint16_t        channelCount  = 0;
  uint8_t         extTables[kExtTablesBytes]{};
  uint8_t         ssaBlock[kSsaLen]{};
  uint8_t         solver68k[kTech268kLen]{};
  VaultChannelRec channels[kTech2ChCount]{};
  std::wstring    sourceDesc;
};

bool decodeVaultBlob(const std::vector<uint8_t> &blob, bool allowForeignSalt, VaultRuntime &outRt) {
  const size_t minSz = sizeof(VaultHeader) + sizeof(VaultPayloadBase) + sizeof(uint32_t);
  const size_t maxSz = minSz + kExtTablesBytes;
  if (blob.size() < minSz || blob.size() > maxSz) return false;

  VaultHeader hdr = {};
  memcpy(&hdr, blob.data(), sizeof(hdr));
  if (hdr.magic != kVaultMagic || hdr.version != kVaultVersion) return false;
  if ((hdr.flags & kVaultFlgAuthorized) == 0U) return false;

  const bool hasExt   = ((hdr.flags & kVaultFlgExtTables) != 0U);
  const bool isRawPipe= ((hdr.flags & kVaultFlgRawPipe) != 0U);
  const size_t expPay = sizeof(VaultPayloadBase) + (hasExt ? kExtTablesBytes : 0U);
  if (hdr.payloadLen != expPay || (sizeof(VaultHeader) + expPay + sizeof(uint32_t)) != blob.size()) {
    return false;
  }

  uint32_t storedCrc = 0;
  memcpy(&storedCrc, blob.data() + blob.size() - sizeof(uint32_t), sizeof(uint32_t));
  const uint32_t calcCrc = gunkdong_crc32_ieee(blob.data(), (uint32_t)(blob.size() - sizeof(uint32_t)));
  if (storedCrc != calcCrc) return false;

  const uint32_t localSalt = computeWindowsMachineSalt();
  if (!allowForeignSalt && (isRawPipe || hdr.hwSalt != localSalt)) {
    return false;
  }

  std::vector<uint8_t> pay(blob.begin() + sizeof(VaultHeader), blob.end() - sizeof(uint32_t));
  if (!isRawPipe) {
    xorObfuscateVaultPayload(pay.data(), pay.size(), hdr.hwSalt);
  }

  VaultPayloadBase base = {};
  memcpy(&base, pay.data(), sizeof(base));
  const bool ssaOk = isSsaAuthorized(base.ssaBlock);
  if (!hasExt && !ssaOk) return false;

  if (hasExt) {
    size_t tblOff = 0U;
    if (!findContiguousStepTables9984(pay.data() + sizeof(VaultPayloadBase), kExtTablesBytes, tblOff) ||
        tblOff != 0U) {
      return false;
    }
  }

  outRt = VaultRuntime{};
  outRt.loaded       = true;
  outRt.hasExtTables = hasExt;
  outRt.hasSsaAuth   = ssaOk;
  outRt.hdr          = hdr;
  outRt.hdr.hwSalt   = localSalt;
  outRt.hdr.flags   &= (uint16_t)~kVaultFlgRawPipe;
  outRt.base         = base;
  if (hasExt) {
    memcpy(outRt.extTables, pay.data() + sizeof(VaultPayloadBase), kExtTablesBytes);
  }
  return true;
}

bool saveRuntimeToSpecificVaultFileLocked(const VaultRuntime &rt, const std::wstring &vaultPath) {
  if (vaultPath.empty()) return false;

  VaultHeader hdr = rt.hdr;
  hdr.magic      = kVaultMagic;
  hdr.version    = kVaultVersion;
  hdr.flags     &= (uint16_t)~kVaultFlgRawPipe;
  hdr.flags     |= kVaultFlgAuthorized;
  if (rt.hasExtTables) hdr.flags |= (kVaultFlgExtTables | kVaultFlgOffline);
  hdr.hwSalt     = computeWindowsMachineSalt();
  hdr.payloadLen = (uint32_t)(sizeof(VaultPayloadBase) + (rt.hasExtTables ? kExtTablesBytes : 0U));

  std::vector<uint8_t> blob(sizeof(VaultHeader) + hdr.payloadLen + sizeof(uint32_t));
  memcpy(blob.data(), &hdr, sizeof(hdr));
  uint8_t *pay = blob.data() + sizeof(VaultHeader);
  memcpy(pay, &rt.base, sizeof(rt.base));
  if (rt.hasExtTables) {
    memcpy(pay + sizeof(rt.base), rt.extTables, kExtTablesBytes);
  }
  xorObfuscateVaultPayload(pay, hdr.payloadLen, hdr.hwSalt);
  const uint32_t crc = gunkdong_crc32_ieee(blob.data(), (uint32_t)(sizeof(VaultHeader) + hdr.payloadLen));
  memcpy(blob.data() + sizeof(VaultHeader) + hdr.payloadLen, &crc, sizeof(uint32_t));

  HANDLE hf = CreateFileW(vaultPath.c_str(), GENERIC_WRITE, 0, nullptr,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  DWORD wr = 0;
  const bool ok = WriteFile(hf, blob.data(), (DWORD)blob.size(), &wr, nullptr) && (wr == (DWORD)blob.size());
  CloseHandle(hf);
  return ok;
}

bool saveRuntimeToLocalVaultLocked(const VaultRuntime &rt) {
  bool okAny = false;
  const std::wstring origPath = gunk_vtis::getWindowsVaultOriginalsSecDir(true) + L"\\sec_vault_original.bin";
  if (saveRuntimeToSpecificVaultFileLocked(rt, origPath)) okAny = true;
  wchar_t isolateOnly[16]{};
  if (GetEnvironmentVariableW(L"GUNKSUITE_ISOLATED_ONLY", isolateOnly, 16) == 0 || isolateOnly[0] != L'1') {
    const std::wstring legacyPath = getLocalVaultFilePath(true);
    if (!legacyPath.empty() && _wcsicmp(legacyPath.c_str(), origPath.c_str()) != 0) {
      if (saveRuntimeToSpecificVaultFileLocked(rt, legacyPath)) okAny = true;
    }
  }
  return okAny;
}

bool assemblePartsIntoRuntimeLocked(const ExtractedParts &parts, std::wstring *outMsg) {
  uint8_t solvedCnt = 0U, vinCnt = 0U;
  const bool ssaOk = parts.haveSsa && isSsaAuthorized(parts.ssaBlock, &solvedCnt, &vinCnt);
  if (!parts.haveExtTables && !ssaOk) {
    if (outMsg) {
      *outMsg = L"Selected file did not contain valid 11-opcode security tables or an authorized Tech2 SAS record.";
    }
    return false;
  }

  // Merge with any previously loaded runtime parts (e.g. combining Tech2 card channels + TIS step tables)
  VaultRuntime next = g_rt;
  if (parts.haveExtTables) {
    memcpy(next.extTables, parts.extTables, kExtTablesBytes);
    next.hasExtTables = true;
  }
  if (ssaOk) {
    memcpy(next.base.ssaBlock, parts.ssaBlock, kSsaLen);
    next.hasSsaAuth        = true;
    next.hdr.solvedCount   = solvedCnt;
    next.hdr.vinSlotCount  = vinCnt;
  } else if (!next.hasSsaAuth) {
    memset(next.base.ssaBlock, 0xFF, kSsaLen);
  }

  if (parts.have68k) {
    uint16_t parsedXor = 0U;
    if (parse68kSolverBlock(parts.solver68k, parsedXor)) {
      memcpy(next.base.solver68k, parts.solver68k, kTech268kLen);
      next.hdr.xorConstFF01 = parsedXor;
      next.hdr.flags |= kVaultFlg68kOk;
    }
  } else if ((next.hdr.flags & kVaultFlg68kOk) == 0U && next.hdr.xorConstFF01 == 0U) {
    next.hdr.xorConstFF01 = 0x5429U;
  }

  if (parts.channelCount > 0U) {
    const uint16_t cnt = std::min<uint16_t>(parts.channelCount, (uint16_t)kTech2ChCount);
    memcpy(next.base.channels, parts.channels, (size_t)cnt * sizeof(VaultChannelRec));
    next.hdr.channelCount = cnt;
    if (cnt >= kTech2ChCount) next.hdr.flags |= kVaultFlgChOk;
  } else if (next.hdr.channelCount == 0U) {
    constexpr uint16_t kDefCnt = (uint16_t)(sizeof(kDefaultChannels) / sizeof(kDefaultChannels[0]));
    for (uint16_t i = 0; i < kDefCnt; ++i) {
      next.base.channels[i].reqId     = kDefaultChannels[i].reqId;
      next.base.channels[i].respId    = kDefaultChannels[i].respId;
      next.base.channels[i].secAlgoId = kDefaultChannels[i].algoId;
      next.base.channels[i].reqLevel  = kDefaultChannels[i].reqLvl;
      next.base.channels[i].keyLevel  = kDefaultChannels[i].keyLvl;
    }
    next.hdr.channelCount = kDefCnt;
  }

  next.hdr.magic   = kVaultMagic;
  next.hdr.version = kVaultVersion;
  next.hdr.flags  |= kVaultFlgAuthorized;
  if (next.hasExtTables) {
    next.hdr.flags |= (kVaultFlgExtTables | kVaultFlgOffline);
  }
  strncpy(next.hdr.activeVin, "LOCAL-VAULT", sizeof(next.hdr.activeVin) - 1U);
  strncpy(next.hdr.tisSerial, "OFFLINE-PC", sizeof(next.hdr.tisSerial) - 1U);
  next.loaded     = true;
  next.sourceNote = parts.sourceDesc;

  g_rt = next;
  (void)saveRuntimeToLocalVaultLocked(g_rt);

  if (outMsg) {
    *outMsg = L"Offline Security Vault ready (cached machine-salted vault from " +
              (parts.sourceDesc.empty() ? L"local install" : parts.sourceDesc) + L").";
  }
  return true;
}

std::wstring baseNameOf(const std::wstring &p) {
  const size_t sl = p.find_last_of(L"\\/");
  return (sl != std::wstring::npos) ? p.substr(sl + 1U) : p;
}

// Passively inspects a single candidate file on disk (NEVER LoadLibrary!)
bool inspectSingleCandidateFile(const std::wstring &filePath, ExtractedParts &inoutParts, bool *outImportedDirectVault = nullptr) {
  if (outImportedDirectVault) *outImportedDirectVault = false;
  uint64_t fsz = 0;
  if (!getFileSizePassive(filePath, fsz) || fsz == 0U) return false;
  const std::wstring bn = baseNameOf(filePath);

  // 1. 33,554,432 B (32 MB) Tech2 PCMCIA Card .bin (passive slice reads only!)
  if (fsz == kTech2CardExactBytes || (fsz >= (kSsaOffset + kSsaLen) && fsz <= 36000000ULL && wideEndsWithIgnoreCase(bn, L".bin"))) {
    bool anyFromCard = false;
    uint8_t cand68k[kTech268kLen]{};
    uint16_t xorVal = 0U;
    if (!inoutParts.have68k &&
        readFileSlicePassive(filePath, kTech268kOffset, kTech268kLen, cand68k) &&
        parse68kSolverBlock(cand68k, xorVal)) {
      memcpy(inoutParts.solver68k, cand68k, kTech268kLen);
      inoutParts.have68k = true;
      anyFromCard = true;
    }

    std::vector<uint8_t> rawChBuf(kTech2ChCount * kTech2ChStride);
    if (inoutParts.channelCount < kTech2ChCount &&
        readFileSlicePassive(filePath, kTech2ChOffset, rawChBuf.size(), rawChBuf.data())) {
      for (size_t i = 0; i < kTech2ChCount; ++i) {
        const uint8_t *rc = rawChBuf.data() + i * kTech2ChStride;
        inoutParts.channels[i].reqId     = (uint16_t)(((uint16_t)rc[0x12] << 8) | rc[0x13]);
        inoutParts.channels[i].respId    = (uint16_t)(((uint16_t)rc[0x1A] << 8) | rc[0x1B]);
        inoutParts.channels[i].reqLevel  = rc[0x1D];
        inoutParts.channels[i].keyLevel  = rc[0x1E];
        inoutParts.channels[i].secAlgoId = (uint16_t)(((uint16_t)rc[0x24] << 8) | rc[0x25]);
      }
      inoutParts.channelCount = (uint16_t)kTech2ChCount;
      anyFromCard = true;
    }

    uint8_t candSsa[kSsaLen]{};
    if (!inoutParts.haveSsa &&
        readFileSlicePassive(filePath, kSsaOffset, kSsaLen, candSsa) &&
        isSsaAuthorized(candSsa)) {
      memcpy(inoutParts.ssaBlock, candSsa, kSsaLen);
      inoutParts.haveSsa = true;
      if (inoutParts.sourceDesc.empty()) inoutParts.sourceDesc = bn;
      return true;
    }
    if (anyFromCard && inoutParts.sourceDesc.empty()) {
      inoutParts.sourceDesc = bn;
    }
    return inoutParts.haveSsa;
  }

  // 2. Standalone 714-byte .ssa record
  if (fsz == kSsaLen) {
    std::vector<uint8_t> buf;
    if (readEntireFilePassive(filePath, kSsaLen, buf) && isSsaAuthorized(buf.data())) {
      memcpy(inoutParts.ssaBlock, buf.data(), kSsaLen);
      inoutParts.haveSsa = true;
      inoutParts.sourceDesc = bn;
      return true;
    }
    return false;
  }

  // 3. TIS / GlobalTIS .jar archive -> clean-room in-memory DEFLATE extraction
  if (wideEndsWithIgnoreCase(bn, L".jar") && fsz >= 4096ULL && fsz <= 24ULL * 1024ULL * 1024ULL) {
    if (inoutParts.haveExtTables) return true;
    std::vector<uint8_t> jarBytes;
    if (readEntireFilePassive(filePath, 24ULL * 1024ULL * 1024ULL, jarBytes)) {
      if (extractStepTablesFromJarMemory(jarBytes.data(), jarBytes.size(), inoutParts.extTables)) {
        inoutParts.haveExtTables = true;
        inoutParts.sourceDesc    = bn;
        return true;
      }
    }
    return false;
  }

  // 4. Existing SCV1 vault or dllsecurity.dll / sec_tables.bin passive binary scan
  if (fsz >= sizeof(VaultHeader) && fsz <= 8ULL * 1024ULL * 1024ULL) {
    std::vector<uint8_t> raw;
    if (!readEntireFilePassive(filePath, 8ULL * 1024ULL * 1024ULL, raw)) return false;

    if (raw.size() >= sizeof(VaultHeader) && raw.size() <= 24000U && rdLe32(raw.data()) == kVaultMagic) {
      VaultRuntime imported;
      if (decodeVaultBlob(raw, true, imported)) {
        imported.sourceNote = bn;
        g_rt = imported;
        (void)saveRuntimeToLocalVaultLocked(g_rt);
        if (outImportedDirectVault) *outImportedDirectVault = true;
        return true;
      }
    }

    if (!inoutParts.haveExtTables && raw.size() >= kExtTablesBytes) {
      size_t tblOff = 0U;
      if (findContiguousStepTables9984(raw.data(), raw.size(), tblOff)) {
        memcpy(inoutParts.extTables, raw.data() + tblOff, kExtTablesBytes);
        inoutParts.haveExtTables = true;
        inoutParts.sourceDesc    = bn;
        return true;
      }
    }
  }
  return false;
}

bool isCandidateFilenameForAutoScan(const std::wstring &fileName, uint64_t fsz) {
  if (fsz == kTech2CardExactBytes && wideEndsWithIgnoreCase(fileName, L".bin")) {
    return true;
  }
  if (fsz == kSsaLen && wideEndsWithIgnoreCase(fileName, L".ssa")) {
    return true;
  }
  std::wstring low = fileName;
  for (wchar_t &c : low) c = (wchar_t)towlower(c);

  if (low == L"dllsecurity.dll" || low == L"sec_tables.bin" || low == L"sec_vault.bin" ||
      low == L"sec_vault_original.bin" ||
      (wideEndsWithIgnoreCase(low, L".dll") && low.find(L"security") != std::wstring::npos)) {
    return fsz >= sizeof(VaultHeader) && fsz <= 8ULL * 1024ULL * 1024ULL;
  }
  if (wideEndsWithIgnoreCase(low, L".jar") &&
      (low.find(L"sas") != std::wstring::npos ||
       low.find(L"sps") != std::wstring::npos ||
       low.find(L"swdl") != std::wstring::npos ||
       low.find(L"sec") != std::wstring::npos ||
       low.find(L"native") != std::wstring::npos)) {
    return fsz >= 4096ULL && fsz <= 24ULL * 1024ULL * 1024ULL;
  }
  return false;
}

void scanDirectoryTreePassive(const std::wstring &dir, int depth, int maxDepth, ExtractedParts &parts, int &filesVisited) {
  if (depth > maxDepth || filesVisited > 3500 || (parts.haveExtTables && parts.channelCount >= kTech2ChCount)) {
    return;
  }
  DWORD attr = GetFileAttributesW(dir.c_str());
  if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY) == 0) {
    return;
  }

  std::wstring pattern = dir;
  if (!pattern.empty() && pattern.back() != L'\\' && pattern.back() != L'/') pattern += L'\\';
  const std::wstring baseDir = pattern;
  pattern += L"*";

  WIN32_FIND_DATAW ffd = {};
  HANDLE hFind = FindFirstFileW(pattern.c_str(), &ffd);
  if (hFind == INVALID_HANDLE_VALUE) return;

  std::vector<std::wstring> subDirs;
  do {
    if (wcscmp(ffd.cFileName, L".") == 0 || wcscmp(ffd.cFileName, L"..") == 0) continue;
    const std::wstring full = baseDir + ffd.cFileName;
    if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
      if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0 && depth < maxDepth) {
        subDirs.push_back(full);
      }
    } else {
      filesVisited++;
      const uint64_t fsz = ((uint64_t)ffd.nFileSizeHigh << 32) | (uint64_t)ffd.nFileSizeLow;
      if (isCandidateFilenameForAutoScan(ffd.cFileName, fsz)) {
        inspectSingleCandidateFile(full, parts, nullptr);
      }
    }
  } while (FindNextFileW(hFind, &ffd));
  FindClose(hFind);

  for (const auto &sd : subDirs) {
    if (parts.haveExtTables && parts.channelCount >= kTech2ChCount) break;
    scanDirectoryTreePassive(sd, depth + 1, maxDepth, parts, filesVisited);
  }
}

std::wstring getLocalAppDataStudioRoot(bool createDirs) {
  std::wstring portableDir;
  if (gunk_vtis::isWindowsPortableModeActive(&portableDir)) {
    if (createDirs) CreateDirectoryW(portableDir.c_str(), nullptr);
    return portableDir;
  }
  wchar_t buf[MAX_PATH] = {};
  if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, buf)) || buf[0] == L'\0') {
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH) == 0) {
      return L"";
    }
  }
  std::wstring root = std::wstring(buf) + L"\\GunkDongleStudio";
  if (createDirs) {
    CreateDirectoryW(root.c_str(), nullptr);
  }
  return root;
}

bool loadCachedLocalVaultLocked() {
  // 1. Primary self-contained backup inside %LOCALAPPDATA%\GunkSuite\vault_originals\security\sec_vault_original.bin
  const std::wstring origVp = gunk_vtis::getWindowsVaultOriginalsSecDir(false) + L"\\sec_vault_original.bin";
  std::vector<uint8_t> blob;
  if (readEntireFilePassive(origVp, 24000U, blob)) {
    VaultRuntime loaded;
    if (decodeVaultBlob(blob, true, loaded)) {
      loaded.sourceNote = L"vault_originals\\security\\sec_vault_original.bin";
      g_rt = loaded;
      return true;
    }
  }

  // 2. Fallback to %LOCALAPPDATA%\GunkSuite\vault\sec_vault.bin
  const std::wstring suiteVp = gunk_vtis::getWindowsGunkSuiteVaultDir(false) + L"\\sec_vault.bin";
  if (readEntireFilePassive(suiteVp, 24000U, blob)) {
    VaultRuntime loaded;
    if (decodeVaultBlob(blob, true, loaded)) {
      loaded.sourceNote = L"GunkSuite\\vault\\sec_vault.bin";
      g_rt = loaded;
      (void)saveRuntimeToSpecificVaultFileLocked(g_rt, gunk_vtis::getWindowsVaultOriginalsSecDir(true) + L"\\sec_vault_original.bin");
      return true;
    }
  }

  // 3. Unless strictly isolated for standalone testing, check legacy %LOCALAPPDATA%\GunkDongleStudio\Vault\sec_vault.bin
  wchar_t isolateOnly[16]{};
  if (GetEnvironmentVariableW(L"GUNKSUITE_ISOLATED_ONLY", isolateOnly, 16) > 0 && isolateOnly[0] == L'1') {
    return false;
  }
  std::wstring vp = getLocalVaultFilePath(false);
  if (vp.empty()) return false;
  if (!readEntireFilePassive(vp, 24000U, blob)) return false;
  VaultRuntime loaded;
  if (!decodeVaultBlob(blob, true, loaded)) return false;
  loaded.sourceNote = L"sec_vault.bin";
  g_rt = loaded;
  (void)saveRuntimeToSpecificVaultFileLocked(g_rt, gunk_vtis::getWindowsVaultOriginalsSecDir(true) + L"\\sec_vault_original.bin");
  return true;
}

bool runAutoDiscoveryLocked(std::wstring *outMsg) {
  ExtractedParts parts;

  // 1. Fast direct checks for well-known GlobalTIS / TIS2000 native JARs & DLLs
  const wchar_t *kKnownFiles[] = {
    L"C:\\TIS2000\\dllsecurity.dll",
    L"C:\\GlobalTIS\\tomcat\\webapps\\tis2web\\sas\\client\\sas-nativelibs.jar",
    L"C:\\GlobalTIS\\tomcat\\webapps\\tis2web\\sps\\download\\sps-nativelibs.jar",
    L"C:\\GlobalTIS\\tomcat\\webapps\\tis2web\\swdl\\download\\swdl-nativelibs.jar",
    L"C:\\Program Files (x86)\\GlobalTIS\\tomcat\\webapps\\tis2web\\sas\\client\\sas-nativelibs.jar",
    L"C:\\Program Files (x86)\\GlobalTIS\\tomcat\\webapps\\tis2web\\sps\\download\\sps-nativelibs.jar",
    L"C:\\Program Files (x86)\\GlobalTIS\\tomcat\\webapps\\tis2web\\swdl\\download\\swdl-nativelibs.jar",
    L"C:\\Program Files\\GlobalTIS\\tomcat\\webapps\\tis2web\\sas\\client\\sas-nativelibs.jar",
  };
  for (const wchar_t *kp : kKnownFiles) {
    if (!parts.haveExtTables) {
      inspectSingleCandidateFile(kp, parts, nullptr);
    }
  }

  // 2. Bounded scan across standard Windows TIS2000 / GlobalTIS / Tech2Win / Desktop roots
  wchar_t userProf[MAX_PATH] = {};
  GetEnvironmentVariableW(L"USERPROFILE", userProf, MAX_PATH);
  std::wstring up(userProf);

  struct ScanRoot {
    std::wstring path;
    int          maxDepth;
  };
  std::vector<ScanRoot> roots = {
    {L"C:\\Program Files (x86)\\GM\\Tech2Win", 4},
    {L"C:\\Program Files (x86)\\Tech2Win",     4},
    {L"C:\\Tech2Win",                          4},
    {L"C:\\ProgramData\\GM",                   5},
    {L"C:\\TIS2000",                           4},
    {L"C:\\GlobalTIS",                         5},
    {L"C:\\Program Files (x86)\\GlobalTIS",    5},
    {L"C:\\Program Files\\GlobalTIS",          5},
    {L"C:\\Program Files (x86)\\COSIDS",       4},
  };
  if (!up.empty()) {
    roots.push_back({up + L"\\spsCache", 3});
    roots.push_back({up + L"\\Documents\\GM", 3});
    roots.push_back({up + L"\\Desktop", 2});
  }

  int visited = 0;
  for (const auto &r : roots) {
    scanDirectoryTreePassive(r.path, 0, r.maxDepth, parts, visited);
  }

  if (!parts.haveExtTables && !parts.haveSsa) {
    if (outMsg) {
      *outMsg = L"No local TIS2000 / GlobalTIS / Tech2Win security files auto-detected. Click [LOCATE INSTALLED TIS / TECH2WIN...] to select.";
    }
    return false;
  }
  return assemblePartsIntoRuntimeLocked(parts, outMsg);
}

bool computeSeedKeyLocked(uint16_t seed, uint16_t algoId, uint16_t &outKey, std::wstring *outErrReason) {
  outKey = 0U;
  if (seed == 0x0000U) {
    outKey = 0x0000U;
    return true;
  }
  if (!g_rt.loaded) {
    if (outErrReason) {
      *outErrReason = L"Offline Security Vault not provisioned \u2014 click [LOCATE INSTALLED TIS / TECH2WIN...].";
    }
    return false;
  }

  if (isBuiltin68kAlgo(algoId)) {
    outKey = calcBuiltin68kSeedKey(seed, algoId, g_rt.hdr.xorConstFF01);
    return true;
  }

  if (g_rt.hasExtTables) {
    const uint8_t *t0 = g_rt.extTables;
    const uint8_t *t1 = g_rt.extTables + 3328U;
    const uint8_t *t2 = g_rt.extTables + 6656U;
    outKey = calcFourRoundFromTable(seed, algoId, t0, t1, t2);
    return true;
  }

  if (g_rt.hasSsaAuth) {
    const uint8_t *ssa = g_rt.base.ssaBlock;
    for (uint8_t i = 0U; i < 51U; ++i) {
      const uint8_t *st = ssa + 0x132U + (i * 8U);
      if (!isValidSeedSlot(st)) continue;
      const uint16_t slotAlgo = (uint16_t)(((uint16_t)st[2] << 8) | st[3]);
      const uint16_t slotSeed = (uint16_t)(((uint16_t)st[4] << 8) | st[5]);
      const uint16_t slotKey  = (uint16_t)(((uint16_t)st[6] << 8) | st[7]);
      if (slotAlgo == algoId && slotSeed == seed && slotKey != 0x0000U && slotKey != 0xFFFFU) {
        outKey = slotKey;
        return true;
      }
    }
  }

  if (outErrReason) {
    *outErrReason = L"Active Tech2 SAS card lacks multi-VIN step tables for this ECU challenge \u2014 locate installed TIS2000 / GlobalTIS (dllsecurity.dll or .jar).";
  }
  return false;
}

} // namespace

bool findContiguousStepTables9984(const uint8_t *buf, size_t len, size_t &outOffset) {
  outOffset = 0U;
  if (!buf || len < kExtTablesBytes) return false;
  const size_t limit = len - kExtTablesBytes;
  for (size_t off = 0U; off <= limit; ++off) {
    uint8_t pre = 0U;
    for (uint8_t r = 0U; r < 6U; ++r) {
      const size_t b = off + (size_t)r * 13U;
      if (isStepTableOpcode(buf[b + 1U]))  pre++;
      if (isStepTableOpcode(buf[b + 4U]))  pre++;
      if (isStepTableOpcode(buf[b + 7U]))  pre++;
      if (isStepTableOpcode(buf[b + 10U])) pre++;
    }
    if (pre < 18U) continue;

    bool allThree = true;
    for (uint8_t tbl = 0U; tbl < 3U; ++tbl) {
      const size_t tOff = off + (size_t)tbl * 3328U;
      uint16_t hits = 0U;
      for (uint16_t r = 0U; r < 256U; ++r) {
        const size_t b = tOff + (size_t)r * 13U;
        if (isStepTableOpcode(buf[b + 1U]))  hits++;
        if (isStepTableOpcode(buf[b + 4U]))  hits++;
        if (isStepTableOpcode(buf[b + 7U]))  hits++;
        if (isStepTableOpcode(buf[b + 10U])) hits++;
      }
      if (hits < 700U) {
        allThree = false;
        break;
      }
    }
    if (allThree) {
      outOffset = off;
      return true;
    }
  }
  return false;
}

std::wstring getVaultOriginalsSecurityFilePath(bool createDirs) {
  return gunk_vtis::getWindowsVaultOriginalsSecDir(createDirs) + L"\\sec_vault_original.bin";
}

bool saveVaultBackupToFile(const std::wstring &dstPath) {
  std::lock_guard<std::mutex> lk(g_secMtx);
  if (!g_rt.loaded && !loadCachedLocalVaultLocked()) return false;
  return saveRuntimeToSpecificVaultFileLocked(g_rt, dstPath);
}

std::wstring getLocalVaultFilePath(bool createDirs) {
  if (gunk_vtis::isWindowsPortableModeActive(nullptr)) {
    return gunk_vtis::getWindowsGunkSuiteVaultDir(createDirs) + L"\\sec_vault.bin";
  }
  std::wstring root = getLocalAppDataStudioRoot(createDirs);
  if (root.empty()) return L"";
  std::wstring vdir = root + L"\\Vault";
  if (createDirs) {
    CreateDirectoryW(vdir.c_str(), nullptr);
  }
  return vdir + L"\\sec_vault.bin";
}

std::wstring getLocalBackupsDir(bool createDirs) {
  if (gunk_vtis::isWindowsPortableModeActive(nullptr)) {
    return gunk_vtis::getWindowsGunkSuiteBackupsDir(createDirs);
  }
  std::wstring root = getLocalAppDataStudioRoot(createDirs);
  if (root.empty()) return L"";
  std::wstring bdir = root + L"\\Backups";
  if (createDirs) {
    CreateDirectoryW(bdir.c_str(), nullptr);
  }
  return bdir;
}

bool ensureLocalVaultReady(bool allowAutoDiscover, std::wstring *outMsg) {
  std::lock_guard<std::mutex> lk(g_secMtx);
  if (g_rt.loaded) {
    if (outMsg) *outMsg = L"Offline Security Vault ready.";
    return true;
  }
  if (loadCachedLocalVaultLocked()) {
    if (outMsg) *outMsg = L"Loaded cached machine-bound Offline Security Vault.";
    return true;
  }
  if (allowAutoDiscover && !g_autoDiscoverTried) {
    g_autoDiscoverTried = true;
    return runAutoDiscoveryLocked(outMsg);
  }
  if (outMsg) {
    *outMsg = L"Offline Security Vault not configured. Click [LOCATE INSTALLED TIS / TECH2WIN...].";
  }
  return false;
}

bool autoDiscoverLocalInstall(std::wstring *outMsg) {
  std::lock_guard<std::mutex> lk(g_secMtx);
  g_autoDiscoverTried = true;
  if (!g_rt.loaded) {
    (void)loadCachedLocalVaultLocked();
  }
  return runAutoDiscoveryLocked(outMsg);
}

bool ingestLocalSourcePath(const std::wstring &fileOrDirPath, std::wstring *outMsg) {
  std::lock_guard<std::mutex> lk(g_secMtx);
  if (!g_rt.loaded) {
    (void)loadCachedLocalVaultLocked();
  }

  DWORD attr = GetFileAttributesW(fileOrDirPath.c_str());
  if (attr == INVALID_FILE_ATTRIBUTES) {
    if (outMsg) *outMsg = L"Selected file or folder does not exist.";
    return false;
  }

  ExtractedParts parts;
  if ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0) {
    int visited = 0;
    scanDirectoryTreePassive(fileOrDirPath, 0, 4, parts, visited);
  } else {
    bool directVault = false;
    if (inspectSingleCandidateFile(fileOrDirPath, parts, &directVault) && directVault) {
      if (outMsg) *outMsg = L"Imported & re-salted Offline Security Vault to %LOCALAPPDATA%\\GunkDongleStudio\\Vault\\sec_vault.bin.";
      return true;
    }
    // If user picked another file inside an installed TIS/Tech2Win folder (e.g. tech2win.exe),
    // passively inspect its parent folder too for dllsecurity.dll / *nativelibs*.jar / 32MB .bin!
    if (!parts.haveExtTables && !parts.haveSsa) {
      const size_t sl = fileOrDirPath.find_last_of(L"\\/");
      if (sl != std::wstring::npos) {
        int visited = 0;
        scanDirectoryTreePassive(fileOrDirPath.substr(0, sl), 0, 3, parts, visited);
      }
    }
  }
  return assemblePartsIntoRuntimeLocked(parts, outMsg);
}

bool locateInstalledTisInteractive(HWND hwndOwner, std::wstring &outMsg) {
  wchar_t fileBuf[MAX_PATH] = {};
  OPENFILENAMEW ofn = {};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = hwndOwner;
  ofn.lpstrFilter =
      L"Local Security & Card Archive Files (dllsecurity.dll; *.jar; *.bin; *.ssa)\0"
      L"dllsecurity.dll;*security*.dll;*.jar;*.bin;*.ssa\0"
      L"All Files (*.*)\0*.*\0";
  ofn.lpstrFile   = fileBuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.lpstrTitle  = L"Locate Local Security or 32 MB Card File (Passive Offline Read Only)";
  ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  if (!GetOpenFileNameW(&ofn)) {
    outMsg = L"Offline security file selection cancelled.";
    return false;
  }
  return ingestLocalSourcePath(fileBuf, &outMsg);
}

SecVaultSummary queryVaultSummary() {
  std::lock_guard<std::mutex> lk(g_secMtx);
  SecVaultSummary s;
  s.vault_path = getLocalVaultFilePath(false);
  if (!g_rt.loaded) {
    (void)loadCachedLocalVaultLocked();
  }
  if (!g_rt.loaded) {
    s.ready        = false;
    s.status_badge = L"VAULT NOT PROVISIONED";
    s.detail_text  = L"Locate local calibration/security archive to cache offline $27 vault.";
    return s;
  }

  s.ready            = true;
  s.has_step_tables  = g_rt.hasExtTables;
  s.has_sas_record   = g_rt.hasSsaAuth;
  s.has_68k_const    = ((g_rt.hdr.flags & kVaultFlg68kOk) != 0U);
  s.channel_count    = g_rt.hdr.channelCount;
  s.sas_solved_count = g_rt.hdr.solvedCount;

  if (g_rt.hasExtTables) {
    s.status_badge = L"OFFLINE VAULT READY (MULTI-VIN 3x256)";
    wchar_t buf[160];
    swprintf(buf, 160, L"Machine-salted SCV1 cached (%u GMLAN ch%ls)",
             (unsigned)s.channel_count,
             s.has_sas_record ? L" + 68K Access" : L", 11-opcode tables verified");
    s.detail_text = buf;
  } else {
    s.status_badge = L"OFFLINE VAULT READY (68K ACCESS)";
    wchar_t buf[160];
    swprintf(buf, 160, L"Authorized 68K card access cached (%u solved slots, %u GMLAN ch)",
             (unsigned)s.sas_solved_count, (unsigned)s.channel_count);
    s.detail_text = buf;
  }
  return s;
}

bool exportRawPipeVaultForHandheld(std::vector<uint8_t> &outPipeBlob, std::wstring *outErr) {
  outPipeBlob.clear();
  std::lock_guard<std::mutex> lk(g_secMtx);
  if (!g_rt.loaded) {
    (void)loadCachedLocalVaultLocked();
  }
  if (!g_rt.loaded) {
    if (outErr) *outErr = L"Offline Security Vault is not ready yet \u2014 run Auto-Scan or locate your local archive first.";
    return false;
  }

  VaultHeader hdr = g_rt.hdr;
  hdr.magic      = kVaultMagic;
  hdr.version    = kVaultVersion;
  hdr.flags     |= (kVaultFlgAuthorized | kVaultFlgRawPipe);
  if (g_rt.hasExtTables) hdr.flags |= (kVaultFlgExtTables | kVaultFlgOffline);
  hdr.hwSalt     = 0UL;
  hdr.payloadLen = (uint32_t)(sizeof(VaultPayloadBase) + (g_rt.hasExtTables ? kExtTablesBytes : 0U));

  outPipeBlob.resize(sizeof(VaultHeader) + hdr.payloadLen + sizeof(uint32_t));
  memcpy(outPipeBlob.data(), &hdr, sizeof(hdr));
  uint8_t *pay = outPipeBlob.data() + sizeof(VaultHeader);
  memcpy(pay, &g_rt.base, sizeof(g_rt.base));
  if (g_rt.hasExtTables) {
    memcpy(pay + sizeof(g_rt.base), g_rt.extTables, kExtTablesBytes);
  }
  const uint32_t crc = gunkdong_crc32_ieee(outPipeBlob.data(), (uint32_t)(sizeof(VaultHeader) + hdr.payloadLen));
  memcpy(outPipeBlob.data() + sizeof(VaultHeader) + hdr.payloadLen, &crc, sizeof(uint32_t));
  return true;
}

uint16_t lookupChannelAlgo(uint16_t reqCanId, uint16_t respCanId, uint8_t reqLevel) {
  if ((reqCanId == 0x07E1U && respCanId == 0x07E9U) ||
      (reqCanId == 0x07E2U && respCanId == 0x07EAU)) {
    return kAlgoAw55Tcm;
  }
  if (reqCanId == 0x07E0U && respCanId == 0x07E8U) {
    if (reqLevel == 0xFDU) return kAlgoTrionic8LvlFD;
    if (reqLevel == 0xFBU) return kAlgoTrionic8LvlFB;
    return kAlgoTrionic8Lvl01;
  }

  std::lock_guard<std::mutex> lk(g_secMtx);
  if (g_rt.loaded) {
    uint16_t fallback = 0U;
    const uint16_t limit = std::min<uint16_t>(g_rt.hdr.channelCount, (uint16_t)kTech2ChCount);
    for (uint16_t i = 0; i < limit; ++i) {
      const auto &ch = g_rt.base.channels[i];
      if (ch.reqId == reqCanId && ch.respId == respCanId && ch.secAlgoId != 0U) {
        if (ch.reqLevel == reqLevel) return ch.secAlgoId;
        if (fallback == 0U) fallback = ch.secAlgoId;
      }
    }
    if (fallback != 0U) return fallback;
  }

  uint16_t defFallback = 0U;
  for (const auto &d : kDefaultChannels) {
    if (d.reqId == reqCanId && d.respId == respCanId) {
      if (d.reqLvl == reqLevel) return d.algoId;
      if (defFallback == 0U) defFallback = d.algoId;
    }
  }
  return defFallback;
}

bool computeSeedKey16Internal(uint16_t seed, uint16_t algoId, uint16_t &outKey,
                              std::wstring *outErrReason) {
  (void)ensureLocalVaultReady(true, outErrReason);
  std::lock_guard<std::mutex> lk(g_secMtx);
  return computeSeedKeyLocked(seed, algoId, outKey, outErrReason);
}

bool unlockModule27(DongleSession &session,
                    uint8_t bus,
                    uint32_t txId,
                    uint32_t rxId,
                    uint16_t algoId,
                    uint8_t reqLevel,
                    uint8_t maxNrc37Retries,
                    const std::atomic<bool> *abortFlag,
                    std::function<void(const std::wstring &)> onStageNote,
                    std::wstring &outErr) {
  outErr.clear();
  if (!ensureLocalVaultReady(true, &outErr)) {
    return false;
  }

  const uint8_t seedReq[2] = {0x27U, reqLevel};
  std::vector<uint8_t> rx;
  uint8_t lastNrc = 0U;

  bool gotSeed = false;
  for (uint8_t attempt = 0U; attempt <= maxNrc37Retries; ++attempt) {
    if (abortFlag && abortFlag->load()) {
      outErr = L"Security unlock cancelled by user.";
      return false;
    }
    lastNrc = 0U;
    if (!session.transceiveHwIsotp(bus, txId, rxId, seedReq, sizeof(seedReq), rx, 1500U, true, &lastNrc)) {
      outErr = session.hasLinkDropped()
                   ? L"USB-C connection dropped during $27 challenge."
                   : L"No ECU response to $27 SecurityAccess challenge.";
      return false;
    }
    if (rx.size() >= 3U && rx[0] == 0x7FU && rx[1] == 0x27U) {
      const uint8_t nrc = rx[2];
      if (nrc == 0x37U && attempt < maxNrc37Retries) {
        if (onStageNote) {
          wchar_t wmsg[112];
          swprintf(wmsg, 112, L"Security Wait Timer \u2014 Keep Key ON (10.5s, retry %u/%u)...",
                   (unsigned)(attempt + 1U), (unsigned)maxNrc37Retries);
          onStageNote(wmsg);
        }
        // Hold GMLAN S3 session alive with $3E 00 every 1.8s across full 10,500 ms NRC 0x37 delay
        for (int slice = 0; slice < 105; ++slice) {
          if (abortFlag && abortFlag->load()) {
            outErr = L"Security unlock cancelled by user.";
            return false;
          }
          if ((slice % 18) == 9) {
            const uint8_t tp[8] = {0x02U, 0x3EU, 0x00U, 0, 0, 0, 0, 0};
            (void)session.sendRawCan(bus, txId, tp, 8U, false);
          }
          Sleep(100);
        }
        continue;
      }
      wchar_t nbuf[96];
      swprintf(nbuf, 96, L"ECU rejected $27 challenge (NRC 0x%02X).", (unsigned)nrc);
      outErr = nbuf;
      return false;
    }
    if (rx.size() >= 4U && rx[0] == 0x67U && rx[1] == reqLevel) {
      gotSeed = true;
      break;
    }
    outErr = L"Unexpected $27 challenge response frame length.";
    return false;
  }

  if (!gotSeed) {
    outErr = L"ECU security delay (NRC 0x37) did not clear after retries.";
    return false;
  }

  uint16_t seedVal = (uint16_t)(((uint16_t)rx[2] << 8) | rx[3]);
  SecureZeroMemory(rx.data(), rx.size());

  // Seed == 0x0000 indicates module is already unlocked in current session
  if (seedVal == 0x0000U) {
    return true;
  }

  uint16_t keyVal = 0U;
  const bool calcOk = computeSeedKey16Internal(seedVal, algoId, keyVal, &outErr);
  SecureZeroMemory(&seedVal, sizeof(seedVal));
  if (!calcOk || keyVal == 0x0000U) {
    SecureZeroMemory(&keyVal, sizeof(keyVal));
    if (outErr.empty()) {
      outErr = L"SEC VAULT NOT LOADED - CHECK SECURITY ACCESS";
    }
    return false;
  }

  uint8_t keyReq[4] = {
    0x27U,
    (uint8_t)(reqLevel + 1U),
    (uint8_t)((keyVal >> 8) & 0xFFU),
    (uint8_t)(keyVal & 0xFFU)
  };
  SecureZeroMemory(&keyVal, sizeof(keyVal));

  lastNrc = 0U;
  const bool txOk = session.transceiveHwIsotp(bus, txId, rxId, keyReq, sizeof(keyReq), rx, 1500U, true, &lastNrc);
  SecureZeroMemory(keyReq, sizeof(keyReq));

  if (!txOk) {
    if (!rx.empty()) SecureZeroMemory(rx.data(), rx.size());
    outErr = session.hasLinkDropped()
                 ? L"USB-C connection dropped during $27 response."
                 : L"No ECU response to $27 SecurityAccess verification.";
    return false;
  }

  const bool unlocked = (rx.size() >= 2U && rx[0] == 0x67U && rx[1] == (uint8_t)(reqLevel + 1U));
  uint8_t rejNrc = (rx.size() >= 3U && rx[0] == 0x7FU) ? rx[2] : lastNrc;
  if (!rx.empty()) SecureZeroMemory(rx.data(), rx.size());

  if (!unlocked) {
    wchar_t nbuf[96];
    swprintf(nbuf, 96, L"ECU rejected $27 SecurityAccess verification (NRC 0x%02X).", (unsigned)rejNrc);
    outErr = nbuf;
    return false;
  }
  return true;
}

bool extractZipArchiveEntries(const std::wstring &zipPath,
                              std::vector<SecZipExtractedEntry> &outEntries,
                              std::wstring *outErr) {
  outEntries.clear();
  std::vector<uint8_t> zipBuf;
  if (!readEntireFilePassive(zipPath, 64UL * 1024UL * 1024UL, zipBuf) || zipBuf.size() < 30U) {
    if (outErr) *outErr = L"Could not read .zip archive (empty or >64 MB).";
    return false;
  }
  const size_t zipLen = zipBuf.size();

  auto unpackAt = [&](size_t lfhOff, uint32_t cdCompSz, uint32_t cdUncompSz, uint32_t cdCrc) -> bool {
    if (lfhOff + 30U > zipLen) return false;
    if (rdLe32(zipBuf.data() + lfhOff) != 0x04034B50UL) return false;
    const uint16_t method   = rdLe16(zipBuf.data() + lfhOff + 8U);
    const uint32_t lfhCrc   = rdLe32(zipBuf.data() + lfhOff + 14U);
    const uint32_t lfhComp  = rdLe32(zipBuf.data() + lfhOff + 18U);
    const uint16_t fnLen    = rdLe16(zipBuf.data() + lfhOff + 26U);
    const uint16_t exLen    = rdLe16(zipBuf.data() + lfhOff + 28U);
    const size_t   dataOff  = lfhOff + 30U + fnLen + exLen;
    const uint32_t compSz   = (cdCompSz != 0U) ? cdCompSz : lfhComp;
    const uint32_t expCrc   = (cdCrc != 0U) ? cdCrc : lfhCrc;
    (void)cdUncompSz;
    if (fnLen == 0U || dataOff > zipLen || (dataOff + compSz) > zipLen) return false;
    std::string rawName(reinterpret_cast<const char *>(zipBuf.data() + lfhOff + 30U), fnLen);
    if (!rawName.empty() && (rawName.back() == '/' || rawName.back() == '\\')) return true;
    if (compSz == 0U) return true;

    SecZipExtractedEntry ent;
    ent.entryName = utf8ToWide(rawName.c_str(), rawName.size());
    if (method == 0U) {
      ent.bytes.assign(zipBuf.data() + dataOff, zipBuf.data() + dataOff + compSz);
    } else if (method == 8U) {
      if (!inflateDeflateRaw(zipBuf.data() + dataOff, compSz, 16UL * 1024UL * 1024UL, ent.bytes)) {
        return false;
      }
    } else {
      return false;
    }
    if (expCrc != 0U && !ent.bytes.empty()) {
      if (gunkdong_crc32_ieee(ent.bytes.data(), (uint32_t)ent.bytes.size()) != expCrc) {
        return false;
      }
    }
    outEntries.push_back(std::move(ent));
    return true;
  };

  bool parsedCd = false;
  const size_t minSearch = (zipLen > 65558U) ? (zipLen - 65558U) : 0U;
  for (size_t pos = zipLen - 22U;; --pos) {
    if (rdLe32(zipBuf.data() + pos) == 0x06054B50UL) {
      const uint16_t cdCount = rdLe16(zipBuf.data() + pos + 10U);
      const uint32_t cdSize  = rdLe32(zipBuf.data() + pos + 12U);
      const uint32_t cdOff   = rdLe32(zipBuf.data() + pos + 16U);
      if ((size_t)cdOff + (size_t)cdSize <= zipLen) {
        size_t cur = cdOff;
        for (uint16_t idx = 0U; idx < cdCount && (cur + 46U) <= zipLen; ++idx) {
          if (rdLe32(zipBuf.data() + cur) != 0x02014B50UL) break;
          const uint32_t crc     = rdLe32(zipBuf.data() + cur + 16U);
          const uint32_t compSz  = rdLe32(zipBuf.data() + cur + 20U);
          const uint32_t uncompSz= rdLe32(zipBuf.data() + cur + 24U);
          const uint16_t fnLen   = rdLe16(zipBuf.data() + cur + 28U);
          const uint16_t exLen   = rdLe16(zipBuf.data() + cur + 30U);
          const uint16_t cmLen   = rdLe16(zipBuf.data() + cur + 32U);
          const uint32_t lfhOff  = rdLe32(zipBuf.data() + cur + 42U);
          (void)unpackAt(lfhOff, compSz, uncompSz, crc);
          cur += 46U + fnLen + exLen + cmLen;
        }
        parsedCd = !outEntries.empty();
      }
      break;
    }
    if (pos <= minSearch) break;
  }

  if (!parsedCd) {
    size_t off = 0U;
    while (off + 30U <= zipLen) {
      if (rdLe32(zipBuf.data() + off) == 0x04034B50UL) {
        const uint32_t compSz = rdLe32(zipBuf.data() + off + 18U);
        const uint16_t fnLen  = rdLe16(zipBuf.data() + off + 26U);
        const uint16_t exLen  = rdLe16(zipBuf.data() + off + 28U);
        (void)unpackAt(off, compSz, 0U, 0U);
        const size_t nextOff = off + 30U + fnLen + exLen + compSz;
        if (nextOff <= off) break;
        off = nextOff;
      } else {
        off++;
      }
    }
  }

  if (outEntries.empty()) {
    if (outErr) *outErr = L"No valid STORED or DEFLATE entries found in .zip archive.";
    return false;
  }
  return true;
}

bool sweepPostFlashTransientUCodes(DongleSession &session,
                                   uint32_t settleMs,
                                   std::wstring *outSummary) {
  if (!session.isConnected()) {
    if (outSummary) *outSummary = L"Skipped U-code sweep (dongle disconnected).";
    return false;
  }

  // Gate strictly on Engine OFF (RPM == 0) before sending $20 / $14 across buses
  GunkHelloInfoRsp h{};
  GunkDongTelemetryRsp tel{};
  if (session.pollTelemetry(&h, &tel) && tel.rpm > 50U) {
    if (outSummary) *outSummary = L"Skipped U-code sweep (RPM > 0 safety interlock).";
    return false;
  }

  // Broadcast $20 ReturnToNormalMode on both 500k P-Bus and 33.3k I-Bus, then settle 1,500 ms
  session.setIsotpTesterPresentDefault(false, 2000U);
  const uint8_t func20[8] = {0xFEU, 0x01U, 0x20U, 0, 0, 0, 0, 0};
  (void)session.configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);
  for (int i = 0; i < 3; ++i) {
    (void)session.sendRawCan(GD_BUS_PBUS_500K, 0x101U, func20, 8U, false);
    Sleep(60);
  }
  (void)session.setSwcanMode(3U, false);
  (void)session.configureCanBus(GD_BUS_IBUS_33K3, 33333UL, true, false, true);
  for (int i = 0; i < 3; ++i) {
    (void)session.sendRawCan(GD_BUS_IBUS_33K3, 0x101U, func20, 8U, false);
    Sleep(60);
  }
  if (settleMs > 0U) Sleep(settleMs);

  struct NeighborNode {
    uint8_t  bus;
    uint16_t txId;
    uint16_t rxId;
    uint16_t uudtId;
    const wchar_t *name;
  };
  static constexpr NeighborNode kNodes[] = {
    {GD_BUS_PBUS_500K, 0x7E0U, 0x7E8U, 0x5E8U, L"ECM"},
    {GD_BUS_PBUS_500K, 0x7E1U, 0x7E9U, 0x5E9U, L"TCM"},
    {GD_BUS_PBUS_500K, 0x243U, 0x643U, 0x543U, L"ESP"},
    {GD_BUS_PBUS_500K, 0x245U, 0x645U, 0x545U, L"CIM"},
    {GD_BUS_IBUS_33K3, 0x242U, 0x642U, 0x542U, L"BCM"},
    {GD_BUS_IBUS_33K3, 0x245U, 0x645U, 0x545U, L"ACC"},
    {GD_BUS_IBUS_33K3, 0x246U, 0x646U, 0x546U, L"MIU"},
    {GD_BUS_IBUS_33K3, 0x247U, 0x647U, 0x547U, L"ICM"},
    {GD_BUS_IBUS_33K3, 0x249U, 0x649U, 0x549U, L"REC"},
    {GD_BUS_IBUS_33K3, 0x24FU, 0x64FU, 0x54FU, L"UEC"},
    {GD_BUS_IBUS_33K3, 0x243U, 0x643U, 0x543U, L"DDM"},
    {GD_BUS_IBUS_33K3, 0x248U, 0x648U, 0x548U, L"PDM"},
  };

  uint32_t clearedModules = 0U;
  uint32_t activeNonUCodes = 0U;
  uint8_t  curBus = 0xFFU;
  std::vector<uint8_t> crx;

  auto queryNodeA9 = [&](const NeighborNode &n, bool &hasTransientU, bool &hasOtherActive) -> bool {
    hasTransientU = false;
    hasOtherActive = false;
    bool gotAny = false;
    std::mutex cbMtx;
    session.setRawCanCallback([&](const GunkRawCanFrame &f) {
      if (f.bus == n.bus && (f.can_id & 0x7FFUL) == n.uudtId && f.dlc >= 5U && f.data[0] == 0x81U) {
        std::lock_guard<std::mutex> lk(cbMtx);
        gotAny = true;
        const uint16_t code = (uint16_t)(((uint16_t)f.data[1] << 8) | f.data[2]);
        const uint8_t  st   = f.data[4];
        if (code == 0x0000U) return;
        if (code >= 0xE105U && code <= 0xE14FU) {
          hasTransientU = true;
        } else if ((st & 0x81U) != 0U) {
          hasOtherActive = true;
        }
      }
    });
    const uint8_t a9Sf[8] = {0x03U, 0xA9U, 0x81U, 0x10U, 0, 0, 0, 0};
    (void)session.sendRawCan(n.bus, n.txId, a9Sf, 8U, false);
    Sleep(120);
    session.setRawCanCallback(nullptr);
    return gotAny;
  };

  for (const auto &n : kNodes) {
    if (n.bus != curBus) {
      curBus = n.bus;
      if (curBus == GD_BUS_PBUS_500K) {
        (void)session.configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);
      } else {
        (void)session.configureCanBus(GD_BUS_IBUS_33K3, 33333UL, true, false, true);
      }
    }
    bool hasU = false, hasOther = false;
    if (!queryNodeA9(n, hasU, hasOther)) continue;
    if (hasU && !hasOther) {
      const uint8_t clr04[1] = {0x04U};
      const uint8_t clr14[1] = {0x14U};
      bool clrSent = session.transceiveHwIsotp(n.bus, n.txId, n.rxId, clr04, 1U, crx, 450U) &&
                     !crx.empty() && crx[0] == 0x44U;
      if (!clrSent) {
        clrSent = session.transceiveHwIsotp(n.bus, n.txId, n.rxId, clr14, 1U, crx, 450U);
      }
      if (clrSent) {
        ++clearedModules;
        Sleep(120);
        bool stillU = false, stillOther = false;
        if (queryNodeA9(n, stillU, stillOther) && (stillU || stillOther)) {
          ++activeNonUCodes;
        }
      }
    } else if (hasOther) {
      ++activeNonUCodes;
    }
  }

  if (outSummary) {
    wchar_t buf[160];
    swprintf(buf, 160, L"Post-flash U-code sweep complete: cleared %u neighbor module(s), %u active DTC(s).",
             (unsigned)clearedModules, (unsigned)activeNonUCodes);
    *outSummary = buf;
  }
  return (activeNonUCodes == 0U);
}

} // namespace sec_local
} // namespace gd_studio
