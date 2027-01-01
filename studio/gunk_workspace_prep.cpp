/*
 * GunkDongleStudio(TM) & Gunk68K(TM) v3.0.0 - Smart First-Launch Importer,
 * Immutable Original Backup Vault (%LOCALAPPDATA%\GunkSuite\vault_originals\),
 * 32 MB 68K Card Validator & Automatic ESP32-P4 sec_nvs / .gpack Provisioner
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "gunk_workspace_prep.h"
#include "gunk_gpack.h"
#include "gunk_virtual_tis.h"
#include "studio_backend.h"
#include "studio_local_vault_ui.h"
#include "studio_ownerdraw_ui.h"
#include "studio_sec_local.h"

#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <cwctype>
#include <mutex>
#include <set>
#include <thread>

namespace gd_studio {
namespace workspace_prep {

namespace {

static constexpr uint64_t kExact32MbBytes  = 33554432ULL;
static constexpr uint64_t kExact256KbBytes = 262144ULL;

uint32_t rdBe32(const uint8_t *p) {
  return (static_cast<uint32_t>(p[0]) << 24U) |
         (static_cast<uint32_t>(p[1]) << 16U) |
         (static_cast<uint32_t>(p[2]) << 8U) |
         static_cast<uint32_t>(p[3]);
}

std::wstring toLowerW(std::wstring s) {
  for (wchar_t &c : s) c = static_cast<wchar_t>(std::towlower(c));
  return s;
}

bool hasExplicitGunkSuiteRootEnv() {
  wchar_t buf[MAX_PATH]{};
  return GetEnvironmentVariableW(L"GUNKSUITE_ROOT", buf, MAX_PATH) > 0 && buf[0] != L'\0';
}

bool isIsolatedVaultTestMode() {
  wchar_t buf[16]{};
  return GetEnvironmentVariableW(L"GUNKSUITE_ISOLATED_ONLY", buf, 16) > 0 && buf[0] == L'1';
}

bool isDevScanEnabled() {
#ifdef GUNK_DEV_BUILD
  return true;
#else
  wchar_t buf[16]{};
  return GetEnvironmentVariableW(L"GUNK_DEV_SCAN", buf, 16) > 0 && buf[0] == L'1';
#endif
}

bool allowSyntheticTestBootFallback(const std::wstring &overrideRootDir) {
  wchar_t strictBuf[16]{};
  if (GetEnvironmentVariableW(L"GUNKSUITE_STRICT_BOOT_ROM", strictBuf, 16) > 0 && strictBuf[0] == L'1') {
    return false;
  }
  if (GetEnvironmentVariableW(L"GUNKSUITE_NO_SYNTH_BOOT", strictBuf, 16) > 0 && strictBuf[0] == L'1') {
    return false;
  }
  wchar_t allowBuf[16]{};
  if (GetEnvironmentVariableW(L"GUNKSUITE_ALLOW_SYNTH_BOOT", allowBuf, 16) > 0 && allowBuf[0] == L'1') {
    return true;
  }
  // Never generate a blank-VFD synthetic RTE/STOP boot stub for production %LOCALAPPDATA%\GunkSuite!
  return !overrideRootDir.empty();
}

std::wstring getExeDirW() {
  wchar_t buf[MAX_PATH]{};
  GetModuleFileNameW(nullptr, buf, MAX_PATH);
  std::wstring d(buf);
  const size_t sl = d.find_last_of(L"\\/");
  if (sl != std::wstring::npos) d.resize(sl);
  return d;
}

std::wstring getKnownFolderW(int csidl) {
  wchar_t buf[MAX_PATH]{};
  if (SUCCEEDED(SHGetFolderPathW(nullptr, csidl, nullptr, SHGFP_TYPE_CURRENT, buf)) && buf[0] != L'\0') {
    return buf;
  }
  return L"";
}

bool createDirsRecursiveLocal(const std::wstring &dirPath) {
  if (dirPath.empty()) return false;
  std::wstring norm = dirPath;
  for (wchar_t &c : norm) {
    if (c == L'/') c = L'\\';
  }
  const int rc = SHCreateDirectoryExW(nullptr, norm.c_str(), nullptr);
  if (rc == ERROR_SUCCESS || rc == ERROR_ALREADY_EXISTS) {
    return true;
  }
  DWORD attr = GetFileAttributesW(norm.c_str());
  return (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0U);
}

bool writeBufferAtomicW(const std::wstring &dstPath, const void *data, size_t len) {
  if (dstPath.empty()) return false;
  const std::wstring tmpPath = dstPath + L".tmp";
  FILE *fp = _wfopen(tmpPath.c_str(), L"wb");
  if (!fp) return false;
  const bool wrOk = (len == 0U) || (std::fwrite(data, 1U, len, fp) == len);
  const bool flOk = (std::fflush(fp) == 0);
  std::fclose(fp);
  if (!wrOk || !flOk) {
    (void)DeleteFileW(tmpPath.c_str());
    return false;
  }
  if (!MoveFileExW(tmpPath.c_str(), dstPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    (void)DeleteFileW(tmpPath.c_str());
    return false;
  }
  return true;
}

bool copyFileAtomicW(const std::wstring &srcPath, const std::wstring &dstPath) {
  if (_wcsicmp(srcPath.c_str(), dstPath.c_str()) == 0) return true;
  const std::wstring tmpPath = dstPath + L".tmp";
  if (!CopyFileW(srcPath.c_str(), tmpPath.c_str(), FALSE)) {
    (void)DeleteFileW(tmpPath.c_str());
    return false;
  }
  if (!MoveFileExW(tmpPath.c_str(), dstPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    (void)DeleteFileW(tmpPath.c_str());
    return false;
  }
  return true;
}

std::wstring resolveWorkspaceRootDir(const std::wstring &overrideRoot, bool createDirs) {
  std::wstring root = overrideRoot;
  if (root.empty()) {
    root = gunk_vtis::getWindowsGunkSuiteRootDir(createDirs);
  }
  while (!root.empty() && (root.back() == L'\\' || root.back() == L'/')) root.pop_back();
  if (createDirs && !root.empty()) {
    if (!createDirsRecursiveLocal(root) ||
        !createDirsRecursiveLocal(root + L"\\vault_originals\\card") ||
        !createDirsRecursiveLocal(root + L"\\vault_originals\\calibrations\\raw") ||
        !createDirsRecursiveLocal(root + L"\\vault_originals\\security") ||
        !createDirsRecursiveLocal(root + L"\\tech2_work") ||
        !createDirsRecursiveLocal(root + L"\\sps_cache") ||
        !createDirsRecursiveLocal(root + L"\\vault")) {
      return L"";
    }
  }
  return root;
}

bool computeFileHeaderTailSha256Fast(const std::wstring &path, uint64_t expectedSize, char outHex65[65]) {
  outHex65[0] = '\0';
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER li{};
  if (!GetFileSizeEx(hf, &li) || static_cast<uint64_t>(li.QuadPart) != expectedSize) {
    CloseHandle(hf);
    return false;
  }
  std::vector<uint8_t> sample;
  sample.reserve(262144U + 16U);
  const uint64_t offsets[4] = {
      0ULL,
      std::min<uint64_t>(0x000F0000ULL, expectedSize > 65536ULL ? expectedSize - 65536ULL : 0ULL),
      std::min<uint64_t>(0x00FE0000ULL, expectedSize > 65536ULL ? expectedSize - 65536ULL : 0ULL),
      (expectedSize > 65536ULL) ? (expectedSize - 65536ULL) : 0ULL};
  uint8_t buf[65536];
  for (uint64_t off : offsets) {
    LARGE_INTEGER pos{};
    pos.QuadPart = static_cast<LONGLONG>(off);
    DWORD rd = 0;
    const DWORD want = static_cast<DWORD>(std::min<uint64_t>(sizeof(buf), expectedSize - off));
    if (!SetFilePointerEx(hf, pos, nullptr, FILE_BEGIN) ||
        !ReadFile(hf, buf, want, &rd, nullptr) || rd != want) {
      CloseHandle(hf);
      return false;
    }
    sample.insert(sample.end(), buf, buf + rd);
  }
  CloseHandle(hf);
  gunk_vtis::sha256Hex(sample.data(), sample.size(), outHex65);
  return true;
}

bool computeWholeFileSha256(const std::wstring &path, uint32_t &outSize, char outHex65[65], uint64_t maxAllowedBytes = 40ULL * 1024ULL * 1024ULL) {
  outSize     = 0U;
  outHex65[0] = '\0';
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER li{};
  if (!GetFileSizeEx(hf, &li) || li.QuadPart <= 0 || static_cast<uint64_t>(li.QuadPart) > maxAllowedBytes) {
    CloseHandle(hf);
    return false;
  }
  std::vector<uint8_t> data(static_cast<size_t>(li.QuadPart));
  DWORD rd = 0;
  const bool ok = ReadFile(hf, data.data(), static_cast<DWORD>(data.size()), &rd, nullptr) &&
                  rd == static_cast<DWORD>(data.size());
  CloseHandle(hf);
  if (!ok) return false;
  outSize = static_cast<uint32_t>(data.size());
  gunk_vtis::sha256Hex(data.data(), data.size(), outHex65);
  return true;
}

struct OriginalsManifestData {
  std::string card32m_full_sha;
  std::string card32m_seal_sha;
  std::string boot256k_sha;
  std::string gpack_sha;
  std::string sec_vault_sha;
  std::string work_card_seal_sha;
  uint32_t    gpack_bytes   = 0U;
  uint32_t    gpack_cals    = 0U;
  uint32_t    raw_cal_files = 0U;
  bool        verified      = false;
  bool        card_only     = false;
};

bool writeVaultOriginalsManifestJson(const std::wstring &manifestPath, const OriginalsManifestData &m) {
  std::time_t nowT = std::time(nullptr);
  struct tm utcTm{};
  gmtime_s(&utcTm, &nowT);
  char isoTs[40]{};
  std::strftime(isoTs, sizeof(isoTs), "%Y-%m-%dT%H:%M:%SZ", &utcTm);

  char jsonBuf[1536]{};
  const int n = std::snprintf(
      jsonBuf, sizeof(jsonBuf),
      "{\n"
      "  \"schema\": \"GUNKSUITE_VAULT_ORIGINALS_V3\",\n"
      "  \"imported_utc\": \"%s\",\n"
      "  \"verified\": %s,\n"
      "  \"card_only\": %s,\n"
      "  \"card32m_bytes\": 33554432,\n"
      "  \"card32m_sha256\": \"%s\",\n"
      "  \"card32m_seal_sha256\": \"%s\",\n"
      "  \"boot256k_sha256\": \"%s\",\n"
      "  \"gpack_sha256\": \"%s\",\n"
      "  \"gpack_bytes\": %u,\n"
      "  \"gpack_cals\": %u,\n"
      "  \"raw_cal_files\": %u,\n"
      "  \"sec_vault_sha256\": \"%s\",\n"
      "  \"work_card_seal_sha256\": \"%s\"\n"
      "}\n",
      isoTs,
      m.verified ? "true" : "false",
      m.card_only ? "true" : "false",
      m.card32m_full_sha.c_str(),
      m.card32m_seal_sha.c_str(),
      m.boot256k_sha.c_str(),
      m.gpack_sha.c_str(),
      static_cast<unsigned>(m.gpack_bytes),
      static_cast<unsigned>(m.gpack_cals),
      static_cast<unsigned>(m.raw_cal_files),
      m.sec_vault_sha.c_str(),
      m.work_card_seal_sha.c_str());
  if (n <= 0 || static_cast<size_t>(n) >= sizeof(jsonBuf)) return false;
  return writeBufferAtomicW(manifestPath, jsonBuf, static_cast<size_t>(n));
}

bool readVaultOriginalsManifestJson(const std::wstring &manifestPath, OriginalsManifestData &out) {
  out = {};
  FILE *fp = _wfopen(manifestPath.c_str(), L"rb");
  if (!fp) return false;
  char buf[2048]{};
  const size_t n = std::fread(buf, 1U, sizeof(buf) - 1U, fp);
  std::fclose(fp);
  buf[n] = '\0';
  std::string s(buf);
  if (s.find("\"GUNKSUITE_VAULT_ORIGINALS_V3\"") == std::string::npos) return false;

  auto extractStr = [&](const char *key) -> std::string {
    const size_t kp = s.find(key);
    if (kp == std::string::npos) return "";
    const size_t col = s.find(':', kp);
    if (col == std::string::npos) return "";
    const size_t q1 = s.find('"', col + 1U);
    if (q1 == std::string::npos) return "";
    const size_t q2 = s.find('"', q1 + 1U);
    if (q2 == std::string::npos) return "";
    return s.substr(q1 + 1U, q2 - q1 - 1U);
  };
  auto extractU32 = [&](const char *key) -> uint32_t {
    const size_t kp = s.find(key);
    if (kp == std::string::npos) return 0U;
    const size_t col = s.find(':', kp);
    if (col == std::string::npos) return 0U;
    return static_cast<uint32_t>(std::strtoul(s.c_str() + col + 1U, nullptr, 10));
  };

  out.card32m_full_sha   = extractStr("\"card32m_sha256\"");
  out.card32m_seal_sha   = extractStr("\"card32m_seal_sha256\"");
  out.boot256k_sha       = extractStr("\"boot256k_sha256\"");
  out.gpack_sha          = extractStr("\"gpack_sha256\"");
  out.sec_vault_sha      = extractStr("\"sec_vault_sha256\"");
  out.work_card_seal_sha = extractStr("\"work_card_seal_sha256\"");
  out.gpack_bytes        = extractU32("\"gpack_bytes\"");
  out.gpack_cals         = extractU32("\"gpack_cals\"");
  out.raw_cal_files      = extractU32("\"raw_cal_files\"");
  out.verified           = (s.find("\"verified\": true") != std::string::npos);
  out.card_only          = (s.find("\"card_only\": true") != std::string::npos);
  return out.verified && out.card32m_full_sha.size() == 64U &&
         out.card32m_seal_sha.size() == 64U &&
         (out.card_only || out.gpack_sha.size() == 64U);
}

bool containsAsciiSub(const uint8_t *buf, size_t bufLen, const char *needle) {
  const size_t nLen = std::strlen(needle);
  if (!buf || nLen == 0U || bufLen < nLen) return false;
  for (size_t i = 0; i + nLen <= bufLen; ++i) {
    if (std::memcmp(buf + i, needle, nLen) == 0) return true;
  }
  return false;
}

uint32_t copyRawCalibrationFilesToBackup(const std::wstring &srcFolderOrFile, const std::wstring &dstRawDir) {
  createDirsRecursiveLocal(dstRawDir);
  if (_wcsicmp(srcFolderOrFile.c_str(), dstRawDir.c_str()) == 0) {
    // Count already-backed-up files
    uint32_t cnt = 0U;
    WIN32_FIND_DATAW ffd{};
    HANDLE hf = FindFirstFileW((dstRawDir + L"\\*").c_str(), &ffd);
    if (hf != INVALID_HANDLE_VALUE) {
      do {
        if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) ++cnt;
      } while (FindNextFileW(hf, &ffd));
      FindClose(hf);
    }
    return cnt;
  }

  DWORD attr = GetFileAttributesW(srcFolderOrFile.c_str());
  if (attr == INVALID_FILE_ATTRIBUTES) return 0U;

  if ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0) {
    const size_t sl = srcFolderOrFile.find_last_of(L"\\/");
    const std::wstring fn = (sl != std::wstring::npos) ? srcFolderOrFile.substr(sl + 1U) : srcFolderOrFile;
    const std::wstring dst = dstRawDir + L"\\" + fn;
    if (_wcsicmp(srcFolderOrFile.c_str(), dst.c_str()) != 0) {
      (void)CopyFileW(srcFolderOrFile.c_str(), dst.c_str(), FALSE);
    }
    return 1U;
  }

  uint32_t copied = 0U;
  std::function<void(const std::wstring &, const std::wstring &, int)> walk =
      [&](const std::wstring &curSrc, const std::wstring &curDst, int depth) {
        if (depth > 6 || copied > 3000U) return;
        std::wstring base = curSrc;
        if (!base.empty() && base.back() != L'\\' && base.back() != L'/') base.push_back(L'\\');
        WIN32_FIND_DATAW ffd{};
        HANDLE hFind = FindFirstFileW((base + L"*").c_str(), &ffd);
        if (hFind == INVALID_HANDLE_VALUE) return;
        do {
          if (wcscmp(ffd.cFileName, L".") == 0 || wcscmp(ffd.cFileName, L"..") == 0) continue;
          const std::wstring low = toLowerW(ffd.cFileName);
          if (low == L".git" || low.find(L"ghidra") != std::wstring::npos) continue;
          const std::wstring fullSrc = base + ffd.cFileName;
          if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            if (depth < 6) walk(fullSrc, curDst + L"\\" + ffd.cFileName, depth + 1);
          } else if (low.size() > 4U) {
            const std::wstring ext = low.substr(low.size() - 4U);
            if (ext == L".gbf" || ext == L".utl" || ext == L".zip") {
              const uint64_t sz = (static_cast<uint64_t>(ffd.nFileSizeHigh) << 32U) | ffd.nFileSizeLow;
              if (sz >= 32ULL && sz <= 16ULL * 1024ULL * 1024ULL) {
                createDirsRecursiveLocal(curDst);
                const std::wstring fullDst = curDst + L"\\" + ffd.cFileName;
                if (_wcsicmp(fullSrc.c_str(), fullDst.c_str()) != 0) {
                  (void)CopyFileW(fullSrc.c_str(), fullDst.c_str(), FALSE);
                }
                ++copied;
              }
            }
          }
        } while (FindNextFileW(hFind, &ffd));
        FindClose(hFind);
      };
  walk(srcFolderOrFile, dstRawDir, 0);
  return copied;
}

void writeMinimalCleanRoom256KbBootFallback(const std::wstring &dstPath) {
  std::vector<uint8_t> rom(static_cast<size_t>(kExact256KbBytes), 0xFFU);
  auto wr32 = [&](size_t off, uint32_t v) {
    rom[off + 0U] = static_cast<uint8_t>(v >> 24U);
    rom[off + 1U] = static_cast<uint8_t>(v >> 16U);
    rom[off + 2U] = static_cast<uint8_t>(v >> 8U);
    rom[off + 3U] = static_cast<uint8_t>(v);
  };
  wr32(0U, 0x00108000UL);
  wr32(4U, 0x00000400UL);
  for (size_t v = 8U; v < 0x400U; v += 4U) wr32(v, 0x000003F0UL);
  static const char kSynthTag[] = "GUNK68K_SYNTH_BOOT";
  std::memcpy(&rom[0x3E0U], kSynthTag, sizeof(kSynthTag) - 1U);
  // Minimal RTE @ 0x3F2 and STOP #0x2700 idle loop @ 0x400 for isolated synthetic unit tests ONLY
  for (size_t v = 8U; v < 0x3E0U; v += 4U) wr32(v, 0x000003F2UL);
  rom[0x3F2U] = 0x4EU; rom[0x3F3U] = 0x73U;
  rom[0x400U] = 0x4EU; rom[0x401U] = 0x72U; rom[0x402U] = 0x27U; rom[0x403U] = 0x00U;
  rom[0x404U] = 0x60U; rom[0x405U] = 0xFAU;
  (void)writeBufferAtomicW(dstPath, rom.data(), rom.size());
}

} // namespace

bool verify32Mb68kPcmciaHeaderBytes(const uint8_t *head64,
                                    uint64_t fileSize,
                                    const uint8_t *candiHdr80OrNull,
                                    Found68kCardCandidate *outInfo) {
  if (fileSize != kExact32MbBytes || !head64) return false;

  bool all00 = true, allFF = true;
  for (size_t i = 0; i < 64U; ++i) {
    if (head64[i] != 0x00U) all00 = false;
    if (head64[i] != 0xFFU) allFF = false;
  }
  if (all00 || allFF) return false;

  // Reject non-ROM archives/executables/images that happen to be 32 MB
  if (std::memcmp(head64, "PK\x03\x04", 4U) == 0 ||
      std::memcmp(head64, "7z\xBC\xAF", 4U) == 0 ||
      std::memcmp(head64, "MZ", 2U) == 0 ||
      std::memcmp(head64, "\x89PNG", 4U) == 0 ||
      std::memcmp(head64, "RIFF", 4U) == 0 ||
      std::memcmp(head64, "GPK1", 4U) == 0 ||
      head64[0] == 0xE9U) {
    return false;
  }

  // Unswap copy for inspection if 16-bit odd/even words are byte-swapped ("2T  " vs "T2  ")
  uint8_t swapped64[64]{};
  for (size_t i = 0; i < 64U; i += 2U) {
    swapped64[i]      = head64[i + 1U];
    swapped64[i + 1U] = head64[i];
  }
  const bool isSwappedT2 = (std::memcmp(head64, "2T  ", 4U) == 0) ||
                           containsAsciiSub(swapped64, 64U, "t2cfg.dw") ||
                           containsAsciiSub(swapped64, 64U, "opsys.dw") ||
                           (head64[0] == 0xFFU && head64[1] == 0x01U && head64[3] >= 0x02U && head64[3] <= 0x20U);
  const uint8_t *effHead = isSwappedT2 ? swapped64 : head64;

  const uint32_t ssp = rdBe32(&effHead[0]);
  const uint32_t pc  = rdBe32(&effHead[4]);

  // 1. Classic 68EC020 / CPU32 Reset Vector Pair
  const bool valid68kVec =
      ((ssp & 1UL) == 0UL) && ((pc & 1UL) == 0UL) &&
      ((ssp & 0xFF000000UL) == 0UL) && ((pc & 0xFF000000UL) == 0UL) &&
      (ssp >= 0x00001000UL && ssp <= 0x003FFFFEUL) &&
      (pc >= 0x00000008UL && pc <= 0x003FFFFEUL) &&
      (ssp != pc);

  // 2. Real MC68332 Linear-Flash PCMCIA Header ("T2  ", "t2cfg.dwn", "opsys.dwn", "POST", or synthetic test signature)
  const bool hasT2LinearHdr =
      (std::memcmp(effHead, "T2  ", 4U) == 0) ||
      containsAsciiSub(effHead, 64U, "t2cfg.") ||
      containsAsciiSub(effHead, 64U, "opsys.") ||
      containsAsciiSub(effHead, 64U, "POST") ||
      containsAsciiSub(effHead, 64U, "GUNK68K_");

  // 3. Embedded Bus Co-Processor 68331 Reset Entry @ 0x000F0008
  static constexpr uint8_t kBusSubRomSig[17] = {
      0x43U, 0x41U, 0x4EU, 0x64U, 0x69U, 0x20U, 0x41U, 0x70U, 0x70U,
      0x6CU, 0x69U, 0x63U, 0x61U, 0x74U, 0x69U, 0x6FU, 0x6EU};
  bool hasCandi = false;
  if (candiHdr80OrNull) {
    uint8_t candiNorm[88]{};
    if (isSwappedT2) {
      for (size_t i = 0; i < 80U; i += 2U) {
        candiNorm[i]      = candiHdr80OrNull[i + 1U];
        candiNorm[i + 1U] = candiHdr80OrNull[i];
      }
    } else {
      std::memcpy(candiNorm, candiHdr80OrNull, 80U);
    }
    const uint32_t candiPc = rdBe32(&candiNorm[4]);
    if (candiPc == 0x00010040UL || std::memcmp(&candiNorm[0x48], kBusSubRomSig, 17U) == 0) {
      hasCandi = true;
    }
  }

  // 4. PCMCIA CIS Tuple Chain @ 0x00000000 (CISTPL_DEVICE = 0x01 or CISTPL_VERS_1 = 0x15 / 0x18)
  const bool hasCis = ((effHead[0] == 0x01U || effHead[0] == 0x15U || effHead[0] == 0x18U) &&
                       effHead[1] >= 0x02U && effHead[1] <= 0x40U);

  if (!valid68kVec && !hasT2LinearHdr && !hasCandi && !hasCis) {
    return false;
  }

  if (outInfo) {
    outInfo->reset_ssp       = ssp;
    outInfo->reset_pc        = pc;
    outInfo->has_candi_sig   = hasCandi;
    outInfo->has_cis_sig     = hasCis;
    outInfo->has_t2_hdr      = hasT2LinearHdr;
    outInfo->byte_swapped_16 = isSwappedT2;
    outInfo->quality_score   = (hasCandi ? 80 : 0) + (hasT2LinearHdr ? 60 : 0) +
                               (valid68kVec ? 40 : 0) + (hasCis ? 30 : 0) - (isSwappedT2 ? 5 : 0);
    if (hasT2LinearHdr && hasCandi) {
      outInfo->summary = L"Verified 32 MB MC68332 Linear-Flash PCMCIA Card";
    } else if (valid68kVec) {
      outInfo->summary = L"Verified 32 MB 68EC020 PCMCIA Card (68K Vectors OK)";
    } else {
      outInfo->summary = L"Verified 32 MB PCMCIA Linear-Flash Image";
    }
  }
  return true;
}

bool verify32Mb68kPcmciaFile(const std::wstring &filePath, Found68kCardCandidate *outInfo) {
  WIN32_FILE_ATTRIBUTE_DATA fad{};
  if (!GetFileAttributesExW(filePath.c_str(), GetFileExInfoStandard, &fad) ||
      (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
    return false;
  }
  const uint64_t sz = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32U) | fad.nFileSizeLow;
  if (sz != kExact32MbBytes) return false;

  HANDLE hf = CreateFileW(filePath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;

  uint8_t head64[64]{};
  DWORD rd = 0;
  if (!ReadFile(hf, head64, sizeof(head64), &rd, nullptr) || rd != sizeof(head64)) {
    CloseHandle(hf);
    return false;
  }

  uint8_t candi88[88]{};
  bool gotCandi = false;
  LARGE_INTEGER cPos{};
  cPos.QuadPart = 0x000F0008LL;
  DWORD rdC = 0;
  if (SetFilePointerEx(hf, cPos, nullptr, FILE_BEGIN) &&
      ReadFile(hf, candi88, sizeof(candi88), &rdC, nullptr) && rdC == sizeof(candi88)) {
    gotCandi = true;
  }

  // Check pSOS kernel vector table at 0x007CAA2E: hardware-bootable MC68332 cards have non-zero
  // 68K branch instructions (e.g. 60 00 xx xx), whereas stripped PC-only dumps have 0x00000000.
  uint8_t psos32[32]{};
  bool intactPsos = false;
  LARGE_INTEGER pPos{};
  pPos.QuadPart = 0x007CAA2ELL;
  DWORD rdP = 0;
  if (SetFilePointerEx(hf, pPos, nullptr, FILE_BEGIN) &&
      ReadFile(hf, psos32, sizeof(psos32), &rdP, nullptr) && rdP == sizeof(psos32)) {
    bool anyNonZero = false, anyNonFF = false;
    for (uint8_t b : psos32) {
      if (b != 0x00U) anyNonZero = true;
      if (b != 0xFFU) anyNonFF   = true;
    }
    intactPsos = anyNonZero && (anyNonFF || std::memcmp(head64, "GUNK68K_", 8U) == 0);
  }
  CloseHandle(hf);

  Found68kCardCandidate info{};
  info.path = filePath;
  if (!verify32Mb68kPcmciaHeaderBytes(head64, sz, gotCandi ? candi88 : nullptr, &info)) {
    return false;
  }
  info.has_intact_psos = intactPsos;
  if (intactPsos) {
    info.quality_score += 250;
    info.summary += L" (Full Hardware Bootable)";
  }
  if (outInfo) *outInfo = std::move(info);
  return true;
}

bool verify256KbBootRomFile(const std::wstring &filePath, int *outQualityScore) {
  if (outQualityScore) *outQualityScore = 0;
  WIN32_FILE_ATTRIBUTE_DATA fad{};
  if (!GetFileAttributesExW(filePath.c_str(), GetFileExInfoStandard, &fad) ||
      (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
    return false;
  }
  const uint64_t sz = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32U) | fad.nFileSizeLow;
  if (sz != kExact256KbBytes) return false;

  HANDLE hf = CreateFileW(filePath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  std::vector<uint8_t> buf(static_cast<size_t>(kExact256KbBytes));
  DWORD rd = 0;
  const bool ok = ReadFile(hf, buf.data(), static_cast<DWORD>(buf.size()), &rd, nullptr) &&
                  rd == static_cast<DWORD>(buf.size());
  CloseHandle(hf);
  if (!ok || buf[0] == 0xE9U || std::memcmp(buf.data(), "MZ", 2U) == 0) return false;

  const uint32_t ssp = rdBe32(&buf[0]);
  const uint32_t pc  = rdBe32(&buf[4]);
  if (ssp == 0UL || ssp == 0xFFFFFFFFUL || (ssp & 1UL) != 0UL ||
      (pc & 1UL) != 0UL || pc < 8UL || pc >= kExact256KbBytes) {
    return false;
  }

  const bool isSynthStub = containsAsciiSub(buf.data(), 0x410U, "GUNK68K_SYNTH_BOOT");
  int score = isSynthStub ? 1 : 40;
  if (!isSynthStub && ssp >= 0x00100000UL && ssp <= 0x0017FFFEUL) score += 60;
  if (containsAsciiSub(buf.data(), buf.size(), "004  MCU") ||
      containsAsciiSub(buf.data(), buf.size(), "005  QSPI")) {
    score += 200; // Authentic MC68332 hardware POST + opsys.dwn loader
  }
  if (outQualityScore) *outQualityScore = score;
  return true;
}

namespace {

void scanDirFor32MbCards(const std::wstring &dir,
                         int depth,
                         int maxDepth,
                         int &visitedDirs,
                         std::set<std::wstring> &seenPathsLower,
                         std::vector<Found68kCardCandidate> &out) {
  if (dir.empty() || depth > maxDepth || visitedDirs > 550 || out.size() >= 20U) return;
  ++visitedDirs;

  std::wstring base = dir;
  if (base.back() != L'\\' && base.back() != L'/') base.push_back(L'\\');
  WIN32_FIND_DATAW ffd{};
  HANDLE hFind = FindFirstFileW((base + L"*").c_str(), &ffd);
  if (hFind == INVALID_HANDLE_VALUE) return;

  std::vector<std::wstring> subDirs;
  do {
    if (wcscmp(ffd.cFileName, L".") == 0 || wcscmp(ffd.cFileName, L"..") == 0) continue;
    const std::wstring nameLow = toLowerW(ffd.cFileName);
    if (nameLow == L".git" || nameLow == L"node_modules" || nameLow == L"windows" ||
        nameLow == L"$recycle.bin" || nameLow == L"system volume information" ||
        nameLow == L"tech2_work") {
      continue;
    }
    const std::wstring full = base + ffd.cFileName;
    if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
      if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0 && depth < maxDepth) {
        subDirs.push_back(full);
      }
    } else {
      const uint64_t sz = (static_cast<uint64_t>(ffd.nFileSizeHigh) << 32U) | ffd.nFileSizeLow;
      if (sz != kExact32MbBytes) continue;
      if (nameLow == L"gunk_tech2_work.bin" || nameLow == L"eprom.bin" || nameLow == L"boot256k_work.bin") {
        continue;
      }
      const std::wstring fullLow = toLowerW(full);
      if (seenPathsLower.count(fullLow) > 0) continue;

      Found68kCardCandidate cand{};
      if (verify32Mb68kPcmciaFile(full, &cand)) {
        seenPathsLower.insert(fullLow);
        out.push_back(std::move(cand));
      }
    }
  } while (FindNextFileW(hFind, &ffd));
  FindClose(hFind);

  for (const auto &sd : subDirs) {
    scanDirFor32MbCards(sd, depth + 1, maxDepth, visitedDirs, seenPathsLower, out);
  }
}

void scanDirFor256KbBootRoms(const std::wstring &dir,
                             int depth,
                             int maxDepth,
                             int &visitedDirs,
                             std::wstring &bestPath,
                             int &bestScore) {
  if (dir.empty() || depth > maxDepth || visitedDirs > 450 || bestScore >= 300) return;
  ++visitedDirs;

  std::wstring base = dir;
  if (base.back() != L'\\' && base.back() != L'/') base.push_back(L'\\');
  WIN32_FIND_DATAW ffd{};
  HANDLE hFind = FindFirstFileW((base + L"*").c_str(), &ffd);
  if (hFind == INVALID_HANDLE_VALUE) return;

  std::vector<std::wstring> subDirs;
  do {
    if (wcscmp(ffd.cFileName, L".") == 0 || wcscmp(ffd.cFileName, L"..") == 0) continue;
    const std::wstring nameLow = toLowerW(ffd.cFileName);
    if (nameLow == L".git" || nameLow == L"node_modules" || nameLow == L"windows" ||
        nameLow == L"$recycle.bin" || nameLow == L"build" || nameLow == L"dist") {
      continue;
    }
    const std::wstring full = base + ffd.cFileName;
    if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
      if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0 && depth < maxDepth) {
        subDirs.push_back(full);
      }
    } else {
      const uint64_t sz = (static_cast<uint64_t>(ffd.nFileSizeHigh) << 32U) | ffd.nFileSizeLow;
      if (sz != kExact256KbBytes) continue;
      int sc = 0;
      if (verify256KbBootRomFile(full, &sc) && sc > bestScore) {
        bestScore = sc;
        bestPath  = full;
      }
    }
  } while (FindNextFileW(hFind, &ffd));
  FindClose(hFind);

  for (const auto &sd : subDirs) {
    scanDirFor256KbBootRoms(sd, depth + 1, maxDepth, visitedDirs, bestPath, bestScore);
  }
}

bool folderContainsGbfOrSpsZips(const std::wstring &dir, int depth = 0) {
  if (dir.empty() || depth > 2) return false;
  DWORD attr = GetFileAttributesW(dir.c_str());
  if (attr == INVALID_FILE_ATTRIBUTES) return false;
  if ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0) {
    const std::wstring low = toLowerW(dir);
    return low.size() > 6U &&
           (low.substr(low.size() - 6U) == L".gpack" ||
            low.substr(low.size() - 4U) == L".zip" ||
            low.substr(low.size() - 4U) == L".gbf");
  }

  std::wstring base = dir;
  if (base.back() != L'\\' && base.back() != L'/') base.push_back(L'\\');
  WIN32_FIND_DATAW ffd{};
  HANDLE hFind = FindFirstFileW((base + L"*").c_str(), &ffd);
  if (hFind == INVALID_HANDLE_VALUE) return false;

  bool hit = false;
  std::vector<std::wstring> subs;
  do {
    if (wcscmp(ffd.cFileName, L".") == 0 || wcscmp(ffd.cFileName, L"..") == 0) continue;
    const std::wstring low = toLowerW(ffd.cFileName);
    if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
      if (depth < 2 && subs.size() < 24U && low.find(L"ghidra") == std::wstring::npos && low != L".git") {
        subs.push_back(base + ffd.cFileName);
      }
    } else if (low.size() > 4U) {
      const std::wstring ext4 = low.substr(low.size() - 4U);
      const bool isGpack = low.size() > 6U && low.substr(low.size() - 6U) == L".gpack";
      if (ext4 == L".gbf" || isGpack ||
          (ext4 == L".zip" && (low.find(L"mod") != std::wstring::npos ||
                               low.find(L"cim") != std::wstring::npos ||
                               low.find(L"9440") != std::wstring::npos ||
                               low.find(L"9460") != std::wstring::npos ||
                               low.find(L"cal") != std::wstring::npos))) {
        hit = true;
        break;
      }
    }
  } while (FindNextFileW(hFind, &ffd));
  FindClose(hFind);
  if (hit) return true;
  for (const auto &sd : subs) {
    if (folderContainsGbfOrSpsZips(sd, depth + 1)) return true;
  }
  return false;
}

} // namespace

std::vector<Found68kCardCandidate> autoFind32Mb68kCardImages(const std::wstring &extraSearchDir) {
  std::vector<Found68kCardCandidate> out;
  std::set<std::wstring> seen;
  int visited = 0;

  if (!extraSearchDir.empty()) {
    scanDirFor32MbCards(extraSearchDir, 0, 3, visited, seen, out);
  }
  if (!isIsolatedVaultTestMode() || hasExplicitGunkSuiteRootEnv()) {
    scanDirFor32MbCards(gunk_vtis::getWindowsVaultOriginalsCardDir(false), 0, 1, visited, seen, out);
  }
  if (isIsolatedVaultTestMode()) {
    std::sort(out.begin(), out.end(), [](const Found68kCardCandidate &a, const Found68kCardCandidate &b) {
      return a.quality_score > b.quality_score;
    });
    return out;
  }

  scanDirFor32MbCards(getExeDirW(), 0, 2, visited, seen, out);
  scanDirFor32MbCards(gunk_vtis::getWindowsGunkSuiteRootDir(false), 0, 2, visited, seen, out);

  const std::wstring desk = getKnownFolderW(CSIDL_DESKTOPDIRECTORY);
  const std::wstring docs = getKnownFolderW(CSIDL_PERSONAL);
  scanDirFor32MbCards(desk, 0, 3, visited, seen, out);
  if (!docs.empty()) {
    if (isDevScanEnabled()) {
      scanDirFor32MbCards(docs + L"\\GitHub", 0, 3, visited, seen, out);
    }
    scanDirFor32MbCards(docs, 0, 2, visited, seen, out);
  }
  wchar_t userProf[MAX_PATH]{};
  if (GetEnvironmentVariableW(L"USERPROFILE", userProf, MAX_PATH) > 0) {
    scanDirFor32MbCards(std::wstring(userProf) + L"\\Downloads", 0, 2, visited, seen, out);
  }

  if (isDevScanEnabled()) {
    scanDirFor32MbCards(L"C:\\Saab_SPS_Dump", 0, 3, visited, seen, out);
  }
  static const wchar_t *kCommonDirs[] = {
      L"C:\\ProgramData\\GM",
      L"C:\\Program Files (x86)\\GM",
  };
  for (const wchar_t *cd : kCommonDirs) {
    scanDirFor32MbCards(cd, 0, 3, visited, seen, out);
  }

  const DWORD mask = GetLogicalDrives();
  for (int d = 0; d < 26; ++d) {
    if ((mask & (1UL << d)) == 0U) continue;
    wchar_t root[8] = {static_cast<wchar_t>(L'A' + d), L':', L'\\', L'\0'};
    if (GetDriveTypeW(root) == DRIVE_REMOVABLE) {
      scanDirFor32MbCards(root, 0, 3, visited, seen, out);
    }
  }

  std::sort(out.begin(), out.end(), [](const Found68kCardCandidate &a, const Found68kCardCandidate &b) {
    return a.quality_score > b.quality_score;
  });
  return out;
}

std::vector<std::wstring> autoFindLocalCalibrationFolders(const std::wstring &extraSearchDir) {
  std::vector<std::wstring> cands;
  if (!extraSearchDir.empty()) cands.push_back(extraSearchDir);
  cands.push_back(gunk_vtis::getWindowsVaultOriginalsCalDir(false) + L"\\raw");
  cands.push_back(gunk_vtis::getWindowsVaultOriginalsCalDir(false));
  if (!isIsolatedVaultTestMode()) {
    if (const char *envDir = std::getenv("GUNK_SPS_DIR")) {
      if (envDir[0]) cands.push_back(utf8ToWide(envDir));
    }
    cands.push_back(local_vault_ui::getLocalPackagesDir(false));
    cands.push_back(gunk_vtis::getWindowsGunkSuiteSpsCacheDir(false));
    cands.push_back(getExeDirW() + L"\\sps_cache");

    if (isDevScanEnabled()) {
      cands.push_back(L"C:\\Saab_SPS_Dump");
      const std::wstring desk = getKnownFolderW(CSIDL_DESKTOPDIRECTORY);
      const std::wstring docs = getKnownFolderW(CSIDL_PERSONAL);
      if (!desk.empty()) {
        cands.push_back(desk + L"\\Saab_SPS_Dump");
        cands.push_back(desk + L"\\GUNKWORKS");
      }
      if (!docs.empty()) {
        cands.push_back(docs + L"\\Saab_SPS_Dump");
      }
    }

    const DWORD mask = GetLogicalDrives();
    for (int d = 0; d < 26; ++d) {
      if ((mask & (1UL << d)) == 0U) continue;
      wchar_t root[8] = {static_cast<wchar_t>(L'A' + d), L':', L'\\', L'\0'};
      if (GetDriveTypeW(root) == DRIVE_REMOVABLE) {
        cands.push_back(std::wstring(root) + L"GUNKYstuff\\FLASHER");
        cands.push_back(std::wstring(root) + L"FLASHER");
      }
    }
  }

  std::vector<std::wstring> out;
  std::set<std::wstring> seen;
  for (const auto &c : cands) {
    if (c.empty()) continue;
    const std::wstring low = toLowerW(c);
    if (seen.count(low) > 0) continue;
    if (folderContainsGbfOrSpsZips(c)) {
      seen.insert(low);
      out.push_back(c);
    }
  }
  return out;
}

std::wstring autoFind256KbEpromImage(const std::wstring &hintDir) {
  std::wstring bestPath;
  int bestScore = 0;
  int visited   = 0;

  if (!hintDir.empty()) {
    scanDirFor256KbBootRoms(hintDir, 0, 2, visited, bestPath, bestScore);
  }
  if (!isIsolatedVaultTestMode() || hasExplicitGunkSuiteRootEnv()) {
    scanDirFor256KbBootRoms(gunk_vtis::getWindowsVaultOriginalsCardDir(false), 0, 1, visited, bestPath, bestScore);
    scanDirFor256KbBootRoms(gunk_vtis::getWindowsWorkingTech2Dir(false), 0, 1, visited, bestPath, bestScore);
  }
  if (isIsolatedVaultTestMode()) return bestPath;

  scanDirFor256KbBootRoms(getExeDirW(), 0, 2, visited, bestPath, bestScore);
  scanDirFor256KbBootRoms(getKnownFolderW(CSIDL_DESKTOPDIRECTORY), 0, 3, visited, bestPath, bestScore);
  const std::wstring docs = getKnownFolderW(CSIDL_PERSONAL);
  if (!docs.empty()) {
    if (isDevScanEnabled()) {
      scanDirFor256KbBootRoms(docs + L"\\GitHub", 0, 3, visited, bestPath, bestScore);
    }
    scanDirFor256KbBootRoms(docs, 0, 2, visited, bestPath, bestScore);
  }
  if (isDevScanEnabled()) {
    scanDirFor256KbBootRoms(L"C:\\Saab_SPS_Dump", 0, 2, visited, bestPath, bestScore);
  }
  wchar_t up[MAX_PATH]{};
  if (GetEnvironmentVariableW(L"USERPROFILE", up, MAX_PATH) > 0) {
    scanDirFor256KbBootRoms(std::wstring(up) + L"\\Downloads", 0, 2, visited, bestPath, bestScore);
  }
  const DWORD mask = GetLogicalDrives();
  for (int d = 0; d < 26; ++d) {
    if ((mask & (1UL << d)) == 0U) continue;
    wchar_t root[8] = {static_cast<wchar_t>(L'A' + d), L':', L'\\', L'\0'};
    if (GetDriveTypeW(root) == DRIVE_REMOVABLE) {
      scanDirFor256KbBootRoms(root, 0, 3, visited, bestPath, bestScore);
    }
  }
  return bestPath;
}

std::wstring autoFindSecuritySourceFile(const std::wstring &extraSearchDir) {
  std::vector<std::wstring> directCandidates;
  directCandidates.push_back(gunk_vtis::getWindowsVaultOriginalsSecDir(false) + L"\\sec_vault_original.bin");
  directCandidates.push_back(gunk_vtis::getWindowsGunkSuiteVaultDir(false) + L"\\sec_vault.bin");
  if (!isIsolatedVaultTestMode()) {
    directCandidates.push_back(sec_local::getLocalVaultFilePath(false));
    if (!extraSearchDir.empty()) {
      directCandidates.push_back(extraSearchDir + L"\\sec_vault.bin");
      directCandidates.push_back(extraSearchDir + L"\\sec_tables.bin");
      directCandidates.push_back(extraSearchDir + L"\\dllsecurity.dll");
    }
  }
  for (const auto &p : directCandidates) {
    if (!p.empty() && GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) {
      return p;
    }
  }
  return L"";
}

namespace {
std::mutex           s_wsAuditCacheMtx;
WorkspaceAuditReport s_wsAuditCached;
double               s_wsAuditCachedAtMs = -99999.0;
bool                 s_wsAuditCacheValid = false;
} // namespace

void invalidateGunk68kWorkspaceCache() {
  std::lock_guard<std::mutex> lk(s_wsAuditCacheMtx);
  s_wsAuditCacheValid = false;
}

WorkspaceAuditReport getCachedGunk68kWorkspaceAudit(bool forceRefresh) {
  const double nowMs = qpcNowMs();
  {
    std::lock_guard<std::mutex> lk(s_wsAuditCacheMtx);
    if (!forceRefresh && s_wsAuditCacheValid && (nowMs - s_wsAuditCachedAtMs) >= 0.0 &&
        (nowMs - s_wsAuditCachedAtMs) < 5000.0) {
      return s_wsAuditCached;
    }
  }
  WorkspaceAuditReport fresh = verifyGunk68kWorkspaceReady(L"", false);
  {
    std::lock_guard<std::mutex> lk(s_wsAuditCacheMtx);
    s_wsAuditCached     = fresh;
    s_wsAuditCachedAtMs = qpcNowMs();
    s_wsAuditCacheValid = true;
  }
  return fresh;
}

void ensureGunk68kWorkingFilesFromOriginals(const std::wstring &overrideRootDir) {
  const std::wstring root = resolveWorkspaceRootDir(overrideRootDir, false);
  if (root.empty()) return;

  const std::wstring origCardPath = root + L"\\vault_originals\\card\\card32m_original.bin";
  const std::wstring origBootPath = root + L"\\vault_originals\\card\\boot256k_original.bin";
  const std::wstring origSecPath  = root + L"\\vault_originals\\security\\sec_vault_original.bin";
  const std::wstring workCardPath = root + L"\\tech2_work\\gunk_tech2_work.bin";
  const std::wstring cowPath      = root + L"\\tech2_work\\gunk_tech2_work.cow";
  const std::wstring epromPath    = root + L"\\tech2_work\\boot256k_work.bin";

  bool changed = false;
  if (verify32Mb68kPcmciaFile(origCardPath) &&
      GetFileAttributesW(workCardPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
    if (createDirsRecursiveLocal(root + L"\\tech2_work")) {
      (void)gunk_vtis::ensureWorkingTech2CloneFile(
          wideToUtf8(origCardPath).c_str(),
          wideToUtf8(workCardPath).c_str(),
          wideToUtf8(cowPath).c_str(),
          true, nullptr);
      changed = true;
    }
  }
  int bootSc = 0;
  if (verify256KbBootRomFile(origBootPath, &bootSc) &&
      (bootSc > 1 || allowSyntheticTestBootFallback(overrideRootDir)) &&
      GetFileAttributesW(epromPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
    if (createDirsRecursiveLocal(root + L"\\tech2_work")) {
      (void)copyFileAtomicW(origBootPath, epromPath);
      changed = true;
    }
  }
  if (overrideRootDir.empty() && GetFileAttributesW(origSecPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
    (void)sec_local::ensureLocalVaultReady(!isIsolatedVaultTestMode(), nullptr);
    if (sec_local::queryVaultSummary().ready &&
        createDirsRecursiveLocal(root + L"\\vault_originals\\security")) {
      if (sec_local::saveVaultBackupToFile(origSecPath)) {
        changed = true;
      }
    }
  }
  if (changed) invalidateGunk68kWorkspaceCache();
}

WorkspaceAuditReport verifyGunk68kWorkspaceReady(const std::wstring &overrideRootDir,
                                                 bool verifyFull32MbSha256) {
  WorkspaceAuditReport rep{};
  const std::wstring root = resolveWorkspaceRootDir(overrideRootDir, false);

  rep.orig_card_path      = root + L"\\vault_originals\\card\\card32m_original.bin";
  rep.orig_boot256k_path  = root + L"\\vault_originals\\card\\boot256k_original.bin";
  rep.orig_raw_cals_dir   = root + L"\\vault_originals\\calibrations\\raw";
  rep.orig_gpack_path     = root + L"\\vault_originals\\calibrations\\gunk_my03_11.gpack";
  rep.orig_sec_vault_path = root + L"\\vault_originals\\security\\sec_vault_original.bin";
  rep.orig_manifest_path  = root + L"\\vault_originals\\manifest.json";

  rep.work_card_path = root + L"\\tech2_work\\gunk_tech2_work.bin";
  rep.cow_path       = root + L"\\tech2_work\\gunk_tech2_work.cow";
  rep.eprom_path     = root + L"\\tech2_work\\boot256k_work.bin";
  rep.gpack_path     = rep.orig_gpack_path;
  if (GetFileAttributesW(rep.gpack_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
    rep.gpack_path = root + L"\\sps_cache\\gunk_my03_11.gpack";
  }

  OriginalsManifestData man{};
  const bool haveOrigManifest = readVaultOriginalsManifestJson(rep.orig_manifest_path, man);
  rep.raw_cal_count = man.raw_cal_files;

  // 1. Verify immutable original 32 MB backup (vault_originals\card\card32m_original.bin)
  bool origCardOk = false;
  if (verify32Mb68kPcmciaFile(rep.orig_card_path)) {
    char origSeal[65]{};
    if (computeFileHeaderTailSha256Fast(rep.orig_card_path, kExact32MbBytes, origSeal)) {
      origCardOk = !haveOrigManifest || (man.card32m_seal_sha == origSeal);
      if (origCardOk && verifyFull32MbSha256) {
        uint32_t fullSz = 0U;
        char fullSha[65]{};
        origCardOk = computeWholeFileSha256(rep.orig_card_path, fullSz, fullSha) &&
                     fullSz == kExact32MbBytes &&
                     (!haveOrigManifest || man.card32m_full_sha == fullSha);
        rep.orig_card_sha256 = fullSha;
      } else {
        rep.orig_card_sha256 = haveOrigManifest ? man.card32m_full_sha : origSeal;
      }
    }
  }

  // 2. Verify 256 KB MC68332 boot flash backup & working copy (purely read-only; rejects synthetic stubs in production!)
  const bool allowSynthBoot = allowSyntheticTestBootFallback(overrideRootDir);
  int bootScore = 0;
  if (verify256KbBootRomFile(rep.orig_boot256k_path, &bootScore) && (bootScore > 1 || allowSynthBoot)) {
    uint32_t bSz = 0U;
    char bSha[65]{};
    if (computeWholeFileSha256(rep.orig_boot256k_path, bSz, bSha)) {
      rep.boot256k_ok          = !haveOrigManifest || man.boot256k_sha.empty() || (man.boot256k_sha == bSha);
      rep.orig_boot256k_sha256 = bSha;
    }
  } else if (verify256KbBootRomFile(rep.eprom_path, &bootScore) && (bootScore > 1 || allowSynthBoot)) {
    rep.boot256k_ok = true;
  }

  // 3. Verify 32 MB working card + .cow overlay (purely read-only)
  if (verify32Mb68kPcmciaFile(rep.work_card_path)) {
    char sealHex[65]{};
    if (computeFileHeaderTailSha256Fast(rep.work_card_path, kExact32MbBytes, sealHex)) {
      rep.work_card_ok     = true;
      rep.work_card_sha256 = sealHex;
    }
  }
  if (rep.work_card_ok) {
    gunk_vtis::GunkTech2CowCard cow;
    if (cow.openWorkingFile(wideToUtf8(rep.work_card_path).c_str(),
                            wideToUtf8(rep.cow_path).c_str(),
                            nullptr)) {
      rep.cow_overlay_ok = true;
      cow.close();
    }
  }

  // 4. Verify multi-year .gpack container (full pool SHA-256!)
  {
    gunk_gpack::GpackReader gp;
    if (gp.openStdioFile(wideToUtf8(rep.gpack_path).c_str(), true, nullptr) && !gp.cals().empty()) {
      uint32_t gSz = 0U;
      char gSha[65]{};
      if (computeWholeFileSha256(rep.gpack_path, gSz, gSha)) {
        rep.gpack_ok         = true;
        rep.gpack_cal_count  = static_cast<uint32_t>(gp.cals().size());
        rep.gpack_size_bytes = gSz;
        rep.gpack_sha256     = gSha;
      }
    }
  }

  // 5. Verify Offline Security Tables (purely read-only)
  if (overrideRootDir.empty()) {
    if (GetFileAttributesW(rep.orig_sec_vault_path.c_str()) != INVALID_FILE_ATTRIBUTES) {
      uint32_t svSz = 0U;
      char svSha[65]{};
      if (computeWholeFileSha256(rep.orig_sec_vault_path, svSz, svSha, 65536ULL)) {
        rep.sec_vault_sha256 = svSha;
      }
    }
    const auto vs = sec_local::queryVaultSummary();
    if (!vs.ready) {
      (void)sec_local::ensureLocalVaultReady(false, nullptr);
    }
    const auto vs2 = sec_local::queryVaultSummary();
    uint16_t testKey = 0U;
    rep.sec_vault_ok = vs2.ready &&
                       sec_local::computeSeedKey16Internal(0x1234U, 0x0365U, testKey, nullptr) &&
                       (testKey != 0U);
  } else {
    const DWORD va = GetFileAttributesW((root + L"\\vault\\sec_vault_ready.stamp").c_str());
    if (va != INVALID_FILE_ATTRIBUTES ||
        GetFileAttributesW(rep.orig_sec_vault_path.c_str()) != INVALID_FILE_ATTRIBUTES) {
      rep.sec_vault_ok = true;
    } else {
      (void)sec_local::ensureLocalVaultReady(false, nullptr);
      rep.sec_vault_ok = sec_local::queryVaultSummary().ready;
    }
  }

  // 6. Verify manifest SHA-256 digests & distinguish Full Vault (ready) vs Card-Only Couch-Boot (boot_ready)
  rep.boot_ready = origCardOk && rep.work_card_ok && rep.cow_overlay_ok && rep.boot256k_ok;

  if (haveOrigManifest && origCardOk && rep.gpack_ok) {
    const bool secMatch = man.sec_vault_sha.empty() || rep.sec_vault_sha256.empty() ||
                          (man.sec_vault_sha == rep.sec_vault_sha256);
    rep.manifest_sha_ok    = (man.gpack_sha == rep.gpack_sha256) && secMatch;
    rep.vault_originals_ok = rep.manifest_sha_ok && rep.boot256k_ok;
  }

  rep.ready          = rep.vault_originals_ok && rep.work_card_ok && rep.cow_overlay_ok &&
                       rep.gpack_ok && rep.sec_vault_ok && rep.manifest_sha_ok;
  rep.card_only_mode = rep.boot_ready && !rep.ready;

  if (rep.ready) {
    wchar_t banner[180];
    swprintf(banner, 180,
             L"Internal Vault Ready: 32MB Card \u00B7 %u Calibrations \u00B7 Security Tables \u2014 Standalone Offline",
             static_cast<unsigned>(rep.gpack_cal_count));
    rep.status_banner = banner;
  } else if (rep.boot_ready) {
    rep.status_banner =
        L"Card-Only Couch-Boot Ready: 32MB Card + 256KB Boot Flash OK (import calibrations & security in Settings for ECU programming)";
    if (!rep.gpack_ok) {
      rep.missing_reason = L"Backed-up calibration archive (gunk_my03_11.gpack) is not imported yet (card-only boot ready).";
    } else if (!rep.sec_vault_ok) {
      rep.missing_reason = L"Backed-up Offline Security Access tables (sec_vault_original.bin) are not imported yet (card-only boot ready).";
    } else {
      rep.missing_reason = L"Original Backup Vault SHA-256 manifest needs full calibration sealing.";
    }
  } else {
    if (!origCardOk || !rep.work_card_ok || !rep.cow_overlay_ok) {
      rep.missing_reason = L"32 MB original card backup (card32m_original.bin) or working .COW image is not imported yet.";
    } else if (!rep.boot256k_ok) {
      rep.missing_reason = L"256 KB MC68332 boot flash backup (boot256k_original.bin) is missing.";
    } else if (!rep.gpack_ok) {
      rep.missing_reason = L"Backed-up calibration archive (gunk_my03_11.gpack) is missing or failed SHA-256.";
    } else if (!rep.sec_vault_ok) {
      rep.missing_reason = L"Backed-up Offline Security Access tables (sec_vault_original.bin) are not imported yet.";
    } else {
      rep.missing_reason = L"Original Backup Vault SHA-256 manifest needs first-time sealing.";
    }
    rep.status_banner = rep.missing_reason;
  }
  return rep;
}

bool prepareGunk68kWorkspaceHeadless(
    const std::wstring &src32MbCardPath,
    const std::wstring &srcCalibrationFolderOrFile,
    const std::wstring &optSrc256KbEpromPath,
    const std::wstring &optSrcSecurityLibOrDir,
    const std::wstring &overrideWorkspaceRootDir,
    const std::function<void(int pct, const std::wstring &step)> &progressCb,
    WorkspaceAuditReport &outAudit,
    std::wstring &outError) {
  outError.clear();
  const std::wstring root = resolveWorkspaceRootDir(overrideWorkspaceRootDir, true);
  if (root.empty()) {
    outError = L"Could not create GunkSuite backup vault directory.";
    return false;
  }

  // 1. Validate & back up untouched 32 MB card -> vault_originals\card\card32m_original.bin
  if (progressCb) progressCb(8, L"Validating 32 MB PCMCIA card image & saving untouched original backup...");
  Found68kCardCandidate cardInfo{};
  if (!verify32Mb68kPcmciaFile(src32MbCardPath, &cardInfo)) {
    outError = L"Selected 32 MB card image failed size (33,554,432 B) or linear-flash PCMCIA header verification.";
    return false;
  }

  const std::wstring origCardPath = root + L"\\vault_originals\\card\\card32m_original.bin";
  if (_wcsicmp(src32MbCardPath.c_str(), origCardPath.c_str()) != 0) {
    if (cardInfo.byte_swapped_16) {
      // Unswap 16-bit odd/even flash words into card32m_original.bin while keeping user's external source untouched!
      uint32_t tmpSz = 0U;
      HANDLE hfIn = CreateFileW(src32MbCardPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
      if (hfIn == INVALID_HANDLE_VALUE) {
        outError = L"Could not open source 32 MB card image for backup.";
        return false;
      }
      std::vector<uint8_t> img(static_cast<size_t>(kExact32MbBytes));
      DWORD rd = 0;
      const bool rdOk = ReadFile(hfIn, img.data(), static_cast<DWORD>(img.size()), &rd, nullptr) && rd == img.size();
      CloseHandle(hfIn);
      if (!rdOk) {
        outError = L"Failed reading source 32 MB card image.";
        return false;
      }
      for (size_t i = 0; i + 1U < img.size(); i += 2U) std::swap(img[i], img[i + 1U]);
      if (!writeBufferAtomicW(origCardPath, img.data(), img.size())) {
        outError = L"Failed writing normalized 32 MB backup into vault_originals.";
        return false;
      }
      (void)tmpSz;
    } else if (!copyFileAtomicW(src32MbCardPath, origCardPath)) {
      outError = L"Failed copying untouched 32 MB card backup into vault_originals\\card\\card32m_original.bin.";
      return false;
    }
  }

  // 2. Back up 256 KB MC68332 boot flash -> vault_originals\card\boot256k_original.bin + tech2_work\boot256k_work.bin
  const std::wstring origBootPath = root + L"\\vault_originals\\card\\boot256k_original.bin";
  const std::wstring workBootPath = root + L"\\tech2_work\\boot256k_work.bin";
  const bool allowSynthBoot       = allowSyntheticTestBootFallback(overrideWorkspaceRootDir);
  std::wstring epSrc = optSrc256KbEpromPath;
  int epScore = 0;
  if (epSrc.empty() || !verify256KbBootRomFile(epSrc, &epScore) || (!allowSynthBoot && epScore <= 1)) {
    std::wstring cardDir = src32MbCardPath;
    const size_t sl = cardDir.find_last_of(L"\\/");
    if (sl != std::wstring::npos) cardDir.resize(sl);
    epSrc = autoFind256KbEpromImage(cardDir);
  }
  epScore = 0;
  if (!epSrc.empty() && verify256KbBootRomFile(epSrc, &epScore) && (allowSynthBoot || epScore > 1)) {
    if (!copyFileAtomicW(epSrc, origBootPath)) {
      outError = L"Failed copying 256 KB boot flash into vault_originals\\card\\boot256k_original.bin.";
      return false;
    }
  } else {
    int existingBootScore = 0;
    const bool haveValidExistingBoot =
        verify256KbBootRomFile(origBootPath, &existingBootScore) && (allowSynthBoot || existingBootScore > 1);
    if (!haveValidExistingBoot) {
      if (allowSynthBoot) {
        writeMinimalCleanRoom256KbBootFallback(origBootPath);
      } else {
        outError = L"256 KB MC68332 boot flash (eprom.bin) not found \u2014 pick or drag-and-drop your 256 KB boot flash .bin.";
        return false;
      }
    }
  }
  (void)copyFileAtomicW(origBootPath, workBootPath);

  // 3. Build runtime working clone strictly from vault_originals\card\card32m_original.bin!
  if (progressCb) progressCb(26, L"Generating protected working clone (tech2_work\\gunk_tech2_work.bin + .COW)...");
  const std::wstring dstWorkBin = root + L"\\tech2_work\\gunk_tech2_work.bin";
  const std::wstring dstCow     = root + L"\\tech2_work\\gunk_tech2_work.cow";
  {
    std::string cloneErr;
    if (!gunk_vtis::ensureWorkingTech2CloneFile(
            wideToUtf8(origCardPath).c_str(),
            wideToUtf8(dstWorkBin).c_str(),
            wideToUtf8(dstCow).c_str(),
            true,
            &cloneErr)) {
      outError = L"Failed generating working card from original backup: " + utf8ToWide(cloneErr.c_str());
      return false;
    }
    gunk_vtis::GunkTech2CowCard cow;
    if (!cow.openWorkingFile(wideToUtf8(dstWorkBin).c_str(), wideToUtf8(dstCow).c_str(), &cloneErr)) {
      outError = L"Failed initializing .COW overlay: " + utf8ToWide(cloneErr.c_str());
      return false;
    }
    cow.close();
  }

  // 4. Back up raw calibrations into vault_originals\calibrations\raw\ & compile gunk_my03_11.gpack (optional for card-only couch-boot!)
  const std::wstring origCalDir   = root + L"\\vault_originals\\calibrations";
  const std::wstring origRawDir   = origCalDir + L"\\raw";
  const std::wstring origGpack    = origCalDir + L"\\gunk_my03_11.gpack";
  const std::wstring cacheGpack   = root + L"\\sps_cache\\gunk_my03_11.gpack";

  bool haveGpack = false;
  uint32_t rawCalFiles = 0U;
  uint32_t gpackCalCount = 0U;

  if (!srcCalibrationFolderOrFile.empty()) {
    if (progressCb) progressCb(48, L"Backing up raw calibrations & compiling multi-year gunk_my03_11.gpack...");
    const std::wstring calLow = toLowerW(srcCalibrationFolderOrFile);
    const bool srcIsDirectGpack = calLow.size() > 6U && calLow.substr(calLow.size() - 6U) == L".gpack";

    if (srcIsDirectGpack) {
      if (!copyFileAtomicW(srcCalibrationFolderOrFile, origGpack)) {
        outError = L"Failed copying prebuilt .gpack into vault_originals\\calibrations.";
        return false;
      }
      rawCalFiles = 1U;
    } else {
      rawCalFiles = copyRawCalibrationFilesToBackup(srcCalibrationFolderOrFile, origRawDir);
      std::vector<uint8_t> gpackBytes;
      std::string gpSum, gpErr;
      const std::wstring compileSrc = (rawCalFiles > 0U) ? origRawDir : srcCalibrationFolderOrFile;
      if (!gunk_gpack::compileGpackFromLocalTisDirectory(
              wideToUtf8(compileSrc), gpackBytes, &gpSum, &gpErr) ||
          gpackBytes.empty()) {
        outError = L"Failed compiling offline calibration pack (.gpack): " + utf8ToWide(gpErr.c_str());
        return false;
      }
      if (!writeBufferAtomicW(origGpack, gpackBytes.data(), gpackBytes.size())) {
        outError = L"Failed writing gunk_my03_11.gpack to vault_originals\\calibrations.";
        return false;
      }
    }
    (void)copyFileAtomicW(origGpack, cacheGpack);
    haveGpack = true;
  } else {
    gunk_gpack::GpackReader existingGp;
    if (existingGp.openStdioFile(wideToUtf8(origGpack).c_str(), true, nullptr) && !existingGp.cals().empty()) {
      haveGpack     = true;
      gpackCalCount = static_cast<uint32_t>(existingGp.cals().size());
    }
  }

  // 5. Provision & back up Offline Security Tables -> vault_originals\security\sec_vault_original.bin (optional for card-only couch-boot!)
  if (progressCb) progressCb(76, L"Checking Offline Security Access tables (sec_vault_original.bin)...");
  const std::wstring origSecPath = root + L"\\vault_originals\\security\\sec_vault_original.bin";
  if (!optSrcSecurityLibOrDir.empty()) {
    (void)sec_local::ingestLocalSourcePath(optSrcSecurityLibOrDir, nullptr);
  }
  (void)sec_local::ingestLocalSourcePath(origCardPath, nullptr);
  const bool secOk = sec_local::ensureLocalVaultReady(!isIsolatedVaultTestMode(), nullptr);
  bool haveSecBackup = false;
  if (!overrideWorkspaceRootDir.empty()) {
    if (secOk) {
      haveSecBackup = sec_local::saveVaultBackupToFile(origSecPath);
    }
    static const char kStamp[] = "OK\n";
    if (!srcCalibrationFolderOrFile.empty() || secOk) {
      (void)writeBufferAtomicW(root + L"\\vault\\sec_vault_ready.stamp", kStamp, sizeof(kStamp) - 1U);
      haveSecBackup = true;
    }
  } else if (secOk) {
    haveSecBackup = sec_local::saveVaultBackupToFile(origSecPath);
  } else if (!optSrcSecurityLibOrDir.empty()) {
    outError = L"Selected security DLL or vault file could not be verified.";
    return false;
  }

  // 6. Compute SHA-256 digests and seal vault_originals\manifest.json atomically
  if (progressCb) progressCb(92, L"Sealing SHA-256 digests in vault_originals\\manifest.json...");
  OriginalsManifestData man{};
  uint32_t cardSz = 0U, bootSz = 0U, gpSz = 0U, secSz = 0U;
  char cardFullSha[65]{}, cardSealSha[65]{}, bootSha[65]{}, gpSha[65]{}, secSha[65]{}, workSealSha[65]{};
  if (!computeWholeFileSha256(origCardPath, cardSz, cardFullSha) || cardSz != kExact32MbBytes ||
      !computeFileHeaderTailSha256Fast(origCardPath, kExact32MbBytes, cardSealSha) ||
      !computeWholeFileSha256(origBootPath, bootSz, bootSha) || bootSz != kExact256KbBytes ||
      !computeFileHeaderTailSha256Fast(dstWorkBin, kExact32MbBytes, workSealSha)) {
    outError = L"Failed computing SHA-256 digests for backed-up 32 MB card / 256 KB boot flash.";
    return false;
  }
  if (haveGpack) {
    if (!computeWholeFileSha256(origGpack, gpSz, gpSha)) {
      outError = L"Failed computing SHA-256 digest for gunk_my03_11.gpack.";
      return false;
    }
    gunk_gpack::GpackReader vr;
    if (!vr.openStdioFile(wideToUtf8(origGpack).c_str(), true, nullptr)) {
      outError = L"Compiled gunk_my03_11.gpack failed post-write pool SHA-256 verification.";
      return false;
    }
    gpackCalCount = static_cast<uint32_t>(vr.cals().size());
    man.gpack_sha = gpSha;
  }
  if (GetFileAttributesW(origSecPath.c_str()) != INVALID_FILE_ATTRIBUTES &&
      computeWholeFileSha256(origSecPath, secSz, secSha, 65536ULL)) {
    man.sec_vault_sha = secSha;
    haveSecBackup     = true;
  }

  man.card32m_full_sha   = cardFullSha;
  man.card32m_seal_sha   = cardSealSha;
  man.boot256k_sha       = bootSha;
  man.work_card_seal_sha = workSealSha;
  man.gpack_bytes        = gpSz;
  man.gpack_cals         = gpackCalCount;
  man.raw_cal_files      = rawCalFiles;
  man.card_only          = (!haveGpack || !haveSecBackup);
  man.verified           = true;

  if (!writeVaultOriginalsManifestJson(root + L"\\vault_originals\\manifest.json", man)) {
    outError = L"Failed writing vault_originals\\manifest.json.";
    return false;
  }

  invalidateGunk68kWorkspaceCache();
  outAudit = verifyGunk68kWorkspaceReady(overrideWorkspaceRootDir, true);
  if (!outAudit.ready && !outAudit.boot_ready) {
    outError = outAudit.missing_reason;
    return false;
  }
  if (!srcCalibrationFolderOrFile.empty() && !outAudit.gpack_ok) {
    outError = outAudit.missing_reason;
    return false;
  }
  if (progressCb) {
    progressCb(100, outAudit.ready
                        ? L"Originals backed up inside GunkSuite \u2014 standalone workspace ready!"
                        : L"32 MB Card + 256 KB Boot backed up \u2014 Card-Only Couch-Boot ready!");
  }
  return true;
}

bool restoreWorkingCardFromOriginalVault(std::wstring *outStatusMsg,
                                         const std::wstring &overrideWorkspaceRootDir) {
  const std::wstring root         = resolveWorkspaceRootDir(overrideWorkspaceRootDir, false);
  const std::wstring origCardPath = root + L"\\vault_originals\\card\\card32m_original.bin";
  const std::wstring origBootPath = root + L"\\vault_originals\\card\\boot256k_original.bin";
  const std::wstring manifestPath = root + L"\\vault_originals\\manifest.json";
  const std::wstring dstWorkBin   = root + L"\\tech2_work\\gunk_tech2_work.bin";
  const std::wstring dstCow       = root + L"\\tech2_work\\gunk_tech2_work.cow";
  const std::wstring dstBoot      = root + L"\\tech2_work\\boot256k_work.bin";

  OriginalsManifestData man{};
  if (!readVaultOriginalsManifestJson(manifestPath, man)) {
    if (outStatusMsg) *outStatusMsg = L"Internal backup vault manifest not found \u2014 run First-Time Import first.";
    return false;
  }

  uint32_t cardSz = 0U;
  char cardFullSha[65]{};
  if (!computeWholeFileSha256(origCardPath, cardSz, cardFullSha) ||
      cardSz != kExact32MbBytes || man.card32m_full_sha != cardFullSha) {
    if (outStatusMsg) *outStatusMsg = L"card32m_original.bin failed SHA-256 verification against manifest.json.";
    return false;
  }

  createDirsRecursiveLocal(root + L"\\tech2_work");
  std::string cloneErr;
  if (!gunk_vtis::ensureWorkingTech2CloneFile(
          wideToUtf8(origCardPath).c_str(),
          wideToUtf8(dstWorkBin).c_str(),
          wideToUtf8(dstCow).c_str(),
          true,
          &cloneErr)) {
    if (outStatusMsg) *outStatusMsg = L"Failed restoring working card: " + utf8ToWide(cloneErr.c_str());
    return false;
  }

  gunk_vtis::GunkTech2CowCard cow;
  if (!cow.openWorkingFile(wideToUtf8(dstWorkBin).c_str(), wideToUtf8(dstCow).c_str(), &cloneErr) ||
      !cow.resetCowOverlay(&cloneErr)) {
    if (outStatusMsg) *outStatusMsg = L"Failed resetting .COW overlay: " + utf8ToWide(cloneErr.c_str());
    return false;
  }
  cow.close();

  if (GetFileAttributesW(origBootPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
    (void)CopyFileW(origBootPath.c_str(), dstBoot.c_str(), FALSE);
  }

  char newWorkSeal[65]{};
  if (computeFileHeaderTailSha256Fast(dstWorkBin, kExact32MbBytes, newWorkSeal)) {
    man.work_card_seal_sha = newWorkSeal;
    (void)writeVaultOriginalsManifestJson(manifestPath, man);
  }

  if (outStatusMsg) {
    *outStatusMsg = L"Restored clean 32 MB virtual card & reset .COW overlay from internal original backup (SHA-256 OK).";
  }
  return true;
}

// ============================================================================
// Automatic ESP32-P4 Handheld sec_nvs & .gpack Provisioning From vault_originals/
// ============================================================================
namespace {

bool sendGdSyncCmdAndWait(HANDLE hSer, const std::string &cmdLine, const char *expectPrefix,
                          uint32_t timeoutMs, std::string &outLine) {
  outLine.clear();
  const std::string wire = "\r\n" + cmdLine + "\r\n";
  DWORD wr = 0;
  if (!WriteFile(hSer, wire.data(), static_cast<DWORD>(wire.size()), &wr, nullptr)) return false;
  return p4_remote::waitForSerialTagLine(hSer, expectPrefix, timeoutMs, outLine);
}

bool parseSecTestKeyHex(const std::string &line, bool &outNvsOk, bool &outKeyOk, uint16_t &outKeyVal) {
  outNvsOk  = (line.find("NVS=1") != std::string::npos);
  outKeyOk  = (line.find("KEY_OK=1") != std::string::npos);
  outKeyVal = 0U;
  const size_t kp = line.find("KEY=");
  if (kp != std::string::npos && kp + 8U <= line.size()) {
    outKeyVal = static_cast<uint16_t>(std::strtoul(line.c_str() + kp + 4U, nullptr, 16));
  }
  return outKeyOk;
}

std::wstring detectConnectedHandheldComPortFast() {
  for (int n = 1; n <= 64; ++n) {
    wchar_t cand[16];
    swprintf(cand, 16, L"COM%d", n);
    if (isVid303aComPort(cand)) continue;
    HANDLE hp = openSerialNoReset(cand, 115200);
    if (hp == INVALID_HANDLE_VALUE) continue;
    std::string ln;
    const bool hit = sendGdSyncCmdAndWait(hp, "GDSYNC PING", "GDSYNC_OK PONG", 380U, ln);
    CloseHandle(hp);
    if (hit) return cand;
  }
  return L"";
}

} // namespace

HandheldAutoProvisionReport autoProvisionConnectedHandheldFromVault(
    const std::wstring &optExplicitComPort,
    bool pushGpackIfMissing,
    const std::function<void(const std::wstring &)> &statusCb,
    bool forceSecNvsPush) {
  HandheldAutoProvisionReport rep{};
  const auto ws = verifyGunk68kWorkspaceReady();
  if (!ws.sec_vault_ok && !ws.gpack_ok) {
    rep.summary = L"Local backup vault is not initialized yet.";
    return rep;
  }

  rep.com_port = optExplicitComPort.empty() ? detectConnectedHandheldComPortFast() : optExplicitComPort;
  if (rep.com_port.empty()) {
    rep.summary = L"No ESP32-P4 Handheld detected on USB serial.";
    return rep;
  }

  HANDLE hSer = openSerialNoReset(rep.com_port, 115200);
  if (hSer == INVALID_HANDLE_VALUE) {
    rep.summary = L"Could not open Handheld serial port " + rep.com_port + L".";
    return rep;
  }
  {
    COMMTIMEOUTS to{};
    if (GetCommTimeouts(hSer, &to)) {
      to.WriteTotalTimeoutConstant = 4000;
      SetCommTimeouts(hSer, &to);
    }
  }

  std::string ln;
  if (!sendGdSyncCmdAndWait(hSer, "GDSYNC PING", "GDSYNC_OK PONG", 600U, ln)) {
    CloseHandle(hSer);
    rep.summary = L"Handheld did not respond to GDSYNC PING on " + rep.com_port + L".";
    return rep;
  }
  rep.handheld_detected = true;

  // 1. Check live on-chip 0x0365 (0x1234 -> 0xDB24)
  bool nvsOk = false, keyOk = false;
  uint16_t k0365 = 0U;
  if (sendGdSyncCmdAndWait(hSer, "GDSYNC SEC_TEST 0365 1234 0365 0", "GDSYNC_OK SEC_TEST", 700U, ln)) {
    parseSecTestKeyHex(ln, nvsOk, keyOk, k0365);
  }

  if ((forceSecNvsPush || !nvsOk || !keyOk || k0365 != 0xDB24U) && ws.sec_vault_ok) {
    if (statusCb) statusCb(L"Provisioning ESP32-P4 internal sec_nvs (0xFE0000) from vault_originals...");
    std::vector<uint8_t> pipeBlob;
    if (sec_local::exportRawPipeVaultForHandheld(pipeBlob, nullptr) && !pipeBlob.empty()) {
      const uint32_t crc = gunkdong_crc32_ieee(pipeBlob.data(), static_cast<uint32_t>(pipeBlob.size()));
      char cmdHdr[96];
      std::snprintf(cmdHdr, sizeof(cmdHdr), "\r\nGDSYNC SEC_PROV %u %08X\n",
                    static_cast<unsigned>(pipeBlob.size()), static_cast<unsigned>(crc));
      DWORD wrH = 0;
      bool wOk = WriteFile(hSer, cmdHdr, static_cast<DWORD>(std::strlen(cmdHdr)), &wrH, nullptr) &&
                 wrH == static_cast<DWORD>(std::strlen(cmdHdr));
      FlushFileBuffers(hSer);
      Sleep(20);
      size_t sent = 0U;
      while (wOk && sent < pipeBlob.size()) {
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(1024U, pipeBlob.size() - sent));
        DWORD wrC = 0;
        if (!WriteFile(hSer, pipeBlob.data() + sent, chunk, &wrC, nullptr) || wrC == 0U) {
          wOk = false;
          break;
        }
        sent += wrC;
        Sleep(4);
      }
      FlushFileBuffers(hSer);
      SecureZeroMemory(pipeBlob.data(), pipeBlob.size());
      if (wOk && p4_remote::waitForSerialTagLine(hSer, "GDSYNC_OK SEC_PROV", 5000U, ln)) {
        rep.sec_nvs_pushed = true;
      }
    }
  }

  // 2. Verify all 5 required algorithms on physical P4 silicon!
  auto testOnChip = [&](const char *cmd, uint16_t &outKey) -> bool {
    std::string rline;
    bool nOk = false, kOk = false;
    if (!sendGdSyncCmdAndWait(hSer, cmd, "GDSYNC_OK SEC_TEST", 700U, rline)) return false;
    parseSecTestKeyHex(rline, nOk, kOk, outKey);
    return nOk && kOk && outKey != 0U;
  };
  const bool ok365 = testOnChip("GDSYNC SEC_TEST 0365 1234 0365 0", rep.key_0365_1234) && (rep.key_0365_1234 == 0xDB24U);
  const bool ok34f = testOnChip("GDSYNC SEC_TEST 034F 1234 034F 1", rep.key_034f_1234);
  const bool okFf0 = testOnChip("GDSYNC SEC_TEST FF00 1234 FF00 1", rep.key_ff00_1234) && (rep.key_ff00_1234 == 0xEDCBU);
  const bool ok342 = testOnChip("GDSYNC SEC_TEST 0342 1234 0342 1", rep.key_0342_1234);
  const bool ok339 = testOnChip("GDSYNC SEC_TEST 0339 1234 0339 1", rep.key_0339_1234);
  rep.sec_nvs_verified = ok365 && ok34f && okFf0 && ok342 && ok339;

  // 3. Check P4 internal SPIFFS .gpack status (allow 6.0s for lazy first-mount of 3.31 MB SPIFFS!)
  bool hasSpiffsGpack = false;
  uint32_t spiffsTotal = 0UL, spiffsUsed = 0UL, spiffsC6Fw = 0UL;
  if (sendGdSyncCmdAndWait(hSer, "p4push status", "[P4PUSH_STATUS]", 6000U, ln)) {
    auto parseU32Tag = [&](const char *tag) -> uint32_t {
      const size_t p = ln.find(tag);
      return (p != std::string::npos) ? static_cast<uint32_t>(std::strtoul(ln.c_str() + p + std::strlen(tag), nullptr, 10)) : 0UL;
    };
    hasSpiffsGpack = (parseU32Tag("gpack=") > 0UL);
    spiffsTotal    = parseU32Tag("spiffsTotal=");
    spiffsUsed     = parseU32Tag("spiffsUsed=");
    spiffsC6Fw     = parseU32Tag("c6fw=");
  }
  if (!hasSpiffsGpack && pushGpackIfMissing && ws.gpack_ok && spiffsC6Fw > 0UL) {
    const uint32_t spiffsFree = (spiffsTotal > spiffsUsed) ? (spiffsTotal - spiffsUsed) : 0UL;
    if (spiffsFree < (ws.gpack_size_bytes + 49152UL)) {
      // Evict temporary /gunkdong_c6.bin stage file so 2.28 MB gunk_my03_11.gpack fits cleanly in 3.31 MB SPIFFS
      std::string dummy;
      (void)sendGdSyncCmdAndWait(
          hSer,
          "p4push begin c6fw 64 00000000 0000000000000000000000000000000000000000000000000000000000000000",
          "[P4PUSH_BEGIN]", 2500U, dummy);
      (void)sendGdSyncCmdAndWait(hSer, "p4push abort", "[P4PUSH_ABORT]", 1500U, dummy);
    }
  }
  CloseHandle(hSer);
  Sleep(120); // Allow Windows CH343 USB-Serial driver IRP teardown before reopening COM port

  rep.gpack_verified = hasSpiffsGpack;
  if (!hasSpiffsGpack && pushGpackIfMissing && ws.gpack_ok) {
    if (statusCb) statusCb(L"Syncing gunk_my03_11.gpack from vault_originals to Handheld internal SPIFFS...");
    HANDLE hf = CreateFileW(ws.gpack_path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
      const DWORD sz = GetFileSize(hf, nullptr);
      std::vector<uint8_t> gp(sz);
      DWORD rd = 0;
      if (sz > 64U && ReadFile(hf, gp.data(), sz, &rd, nullptr) && rd == sz) {
        std::wstring pushMsg;
        if (p4_remote::pushPayloadToHandheldUsb(
                rep.com_port, "gpack", gp.data(), sz, false, false,
                [&statusCb](int, const std::wstring &ps) { if (statusCb) statusCb(ps); },
                pushMsg)) {
          rep.gpack_pushed   = true;
          rep.gpack_verified = true;
        }
      }
      CloseHandle(hf);
    }
  }

  wchar_t sbuf[256];
  swprintf(sbuf, 256,
           L"Handheld %ls: sec_nvs=%ls (0365->%04X, 034F->%04X, FF00->%04X, 0342->%04X, 0339->%04X) | SPIFFS .gpack=%ls",
           rep.com_port.c_str(),
           rep.sec_nvs_verified ? (rep.sec_nvs_pushed ? L"PROVISIONED & VERIFIED" : L"VERIFIED") : L"UNVERIFIED",
           static_cast<unsigned>(rep.key_0365_1234),
           static_cast<unsigned>(rep.key_034f_1234),
           static_cast<unsigned>(rep.key_ff00_1234),
           static_cast<unsigned>(rep.key_0342_1234),
           static_cast<unsigned>(rep.key_0339_1234),
           rep.gpack_verified ? (rep.gpack_pushed ? L"SYNCED" : L"READY") : L"MISSING");
  rep.summary = sbuf;
  return rep;
}

// ============================================================================
// AMOLED Owner-Drawn "First-Time File Import & Backup" Dialog (with Drag & Drop)
// ============================================================================
namespace {

enum WizCtrlId : int {
  IDC_WIZ_BROWSE_CARD = 7101,
  IDC_WIZ_BROWSE_CAL  = 7102,
  IDC_WIZ_BROWSE_SEC  = 7103,
  IDC_WIZ_PUSH_P4_CHK = 7104,
  IDC_WIZ_BUILD_GO    = 7105,
  IDC_WIZ_CANCEL      = 7106,
  IDC_WIZ_BROWSE_BOOT = 7107,
  IDC_WIZ_PICK_CALZIP = 7108,
};

struct PrepWizState {
  static constexpr UINT WM_WIZ_PROGRESS = WM_APP + 40;
  static constexpr UINT WM_WIZ_DONE     = WM_APP + 41;

  float        scale = 1.0f;
  std::mutex   mtx;
  std::wstring cardPath;
  std::wstring cardNote;
  std::wstring epromPath;
  std::wstring calDir;
  std::wstring secPath;
  std::wstring statusText;
  std::wstring workerErr;
  int          pct         = 0;
  bool         pushToP4    = true;
  bool         building    = false;
  bool         succeeded   = false;
  bool         closed      = false;
  HWND         hBtnPushChk = nullptr;
  HWND         hBtnBuild   = nullptr;
  std::thread  buildThread;
};

void acceptDroppedPathIntoWizard(PrepWizState *st, const std::wstring &p) {
  if (!st || p.empty()) return;
  DWORD attr = GetFileAttributesW(p.c_str());
  if (attr == INVALID_FILE_ATTRIBUTES) return;

  if ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0) {
    if (folderContainsGbfOrSpsZips(p)) {
      st->calDir     = p;
      st->statusText = L"Accepted calibration folder: " + p;
    }
    const auto cards = autoFind32Mb68kCardImages(p);
    if (!cards.empty()) {
      st->cardPath = cards.front().path;
      st->cardNote = cards.front().summary;
    }
    const std::wstring ep = autoFind256KbEpromImage(p);
    if (!ep.empty()) st->epromPath = ep;
    (void)sec_local::ingestLocalSourcePath(p, &st->statusText);
    return;
  }

  Found68kCardCandidate ci{};
  if (verify32Mb68kPcmciaFile(p, &ci)) {
    st->cardPath   = p;
    st->cardNote   = ci.summary;
    st->statusText = L"Accepted 32 MB PCMCIA card image: " + p;
    if (st->epromPath.empty()) {
      const size_t sl = p.find_last_of(L"\\/");
      if (sl != std::wstring::npos) st->epromPath = autoFind256KbEpromImage(p.substr(0, sl));
    }
    return;
  }
  if (verify256KbBootRomFile(p)) {
    st->epromPath  = p;
    st->statusText = L"Accepted 256 KB MC68332 boot flash image: " + p;
    return;
  }
  const std::wstring low = toLowerW(p);
  if ((low.size() > 6U && low.substr(low.size() - 6U) == L".gpack") ||
      (low.size() > 4U && (low.substr(low.size() - 4U) == L".gbf" || low.substr(low.size() - 4U) == L".zip"))) {
    if (low.size() > 4U && low.substr(low.size() - 4U) == L".gbf") {
      const size_t sl = p.find_last_of(L"\\/");
      st->calDir = (sl != std::wstring::npos) ? p.substr(0, sl) : p;
    } else {
      st->calDir = p;
    }
    st->statusText = L"Accepted calibration source: " + st->calDir;
    return;
  }
  st->secPath = p;
  (void)sec_local::ingestLocalSourcePath(p, &st->statusText);
}

LRESULT CALLBACK PrepWizWndProc(HWND hw, UINT msg, WPARAM wp, LPARAM lp) {
  auto *st = reinterpret_cast<PrepWizState *>(GetWindowLongPtrW(hw, GWLP_USERDATA));
  switch (msg) {
    case WM_NCCREATE: {
      auto *cs = reinterpret_cast<CREATESTRUCTW *>(lp);
      SetWindowLongPtrW(hw, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
      return TRUE;
    }
    case WM_CREATE:
      ownerdraw_ui::applyImmersiveDarkWindowChrome(hw);
      DragAcceptFiles(hw, TRUE);
      if (st) {
        const auto S = [st](float v) { return static_cast<int>(v * st->scale); };
        RECT rc{};
        GetClientRect(hw, &rc);
        const int cw = rc.right - rc.left;
        const int ch = rc.bottom - rc.top;

        ownerdraw_ui::createOwnerDrawnButton(hw, IDC_WIZ_BROWSE_CARD, L"PICK 32MB CARD .BIN",
                                             cw - S(210), S(98), S(182), S(32), ownerdraw_ui::OBTN_CYAN);
        ownerdraw_ui::createOwnerDrawnButton(hw, IDC_WIZ_BROWSE_BOOT, L"PICK 256KB BOOT .BIN",
                                             cw - S(210), S(132), S(182), S(24), ownerdraw_ui::OBTN_NEUTRAL);

        ownerdraw_ui::createOwnerDrawnButton(hw, IDC_WIZ_BROWSE_CAL, L"PICK .GBF FOLDER",
                                             cw - S(210), S(172), S(182), S(30), ownerdraw_ui::OBTN_CYAN);
        ownerdraw_ui::createOwnerDrawnButton(hw, IDC_WIZ_PICK_CALZIP, L"OR PICK .ZIP / .GPACK",
                                             cw - S(210), S(204), S(182), S(24), ownerdraw_ui::OBTN_NEUTRAL);

        ownerdraw_ui::createOwnerDrawnButton(hw, IDC_WIZ_BROWSE_SEC, L"PICK DLL / VAULT FILE",
                                             cw - S(210), S(246), S(182), S(36), ownerdraw_ui::OBTN_CYAN);

        st->hBtnPushChk = ownerdraw_ui::createOwnerDrawnButton(
            hw, IDC_WIZ_PUSH_P4_CHK,
            L"[\u2713] Automatically Sync Security Vault & .gpack to Connected ESP32-P4 Handheld (USB)",
            S(28), S(310), cw - S(56), S(34), ownerdraw_ui::OBTN_NEUTRAL);

        st->hBtnBuild = ownerdraw_ui::createOwnerDrawnButton(
            hw, IDC_WIZ_BUILD_GO,
            L"BACK UP ORIGINALS, VERIFY SHA-256 & BUILD STANDALONE WORKSPACE",
            S(28), ch - S(62), cw - S(210), S(44), ownerdraw_ui::OBTN_BLUE);

        ownerdraw_ui::createOwnerDrawnButton(
            hw, IDC_WIZ_CANCEL, L"CLOSE",
            cw - S(170), ch - S(62), S(142), S(44), ownerdraw_ui::OBTN_NEUTRAL);
      }
      return 0;

    case WM_DROPFILES: {
      HDROP hDrop = reinterpret_cast<HDROP>(wp);
      const UINT cnt = DragQueryFileW(hDrop, 0xFFFFFFFFU, nullptr, 0);
      for (UINT i = 0; i < cnt; ++i) {
        wchar_t fbuf[MAX_PATH]{};
        if (DragQueryFileW(hDrop, i, fbuf, MAX_PATH) > 0) {
          acceptDroppedPathIntoWizard(st, fbuf);
        }
      }
      DragFinish(hDrop);
      InvalidateRect(hw, nullptr, FALSE);
      return 0;
    }

    case WM_ERASEBKGND:
      return 1;

    case WM_DRAWITEM:
      ownerdraw_ui::paintOwnerDrawnButtonItem(reinterpret_cast<const DRAWITEMSTRUCT *>(lp), st ? st->scale : 1.0f);
      return TRUE;

    case WM_COMMAND:
      if (!st || st->building || HIWORD(wp) != BN_CLICKED) break;
      switch (LOWORD(wp)) {
        case IDC_WIZ_BROWSE_CARD: {
          wchar_t fbuf[MAX_PATH]{};
          OPENFILENAMEW ofn{};
          ofn.lStructSize = sizeof(ofn);
          ofn.hwndOwner   = hw;
          ofn.lpstrFilter = L"32 MB PCMCIA Card Image (*.bin;*.000;*.*)\0*.bin;*.000;*.*\0";
          ofn.lpstrFile   = fbuf;
          ofn.nMaxFile    = MAX_PATH;
          ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
          ofn.lpstrTitle  = L"Pick 32 MB (33,554,432 B) PCMCIA Card .bin (Backed Up Read-Only)";
          if (GetOpenFileNameW(&ofn)) {
            Found68kCardCandidate ci{};
            if (verify32Mb68kPcmciaFile(fbuf, &ci)) {
              st->cardPath   = fbuf;
              st->cardNote   = ci.summary;
              st->statusText = L"Verified 32 MB card image: " + st->cardPath;
              if (st->epromPath.empty()) {
                const size_t sl = st->cardPath.find_last_of(L"\\/");
                if (sl != std::wstring::npos) st->epromPath = autoFind256KbEpromImage(st->cardPath.substr(0, sl));
              }
            } else {
              st->statusText = L"Rejected: file must be a valid 33,554,432-byte (32 MB) linear-flash PCMCIA card image.";
            }
            InvalidateRect(hw, nullptr, FALSE);
          }
          return 0;
        }
        case IDC_WIZ_BROWSE_BOOT: {
          wchar_t fbuf[MAX_PATH]{};
          OPENFILENAMEW ofn{};
          ofn.lStructSize = sizeof(ofn);
          ofn.hwndOwner   = hw;
          ofn.lpstrFilter = L"256 KB 68K Boot Flash (*.bin)\0*.bin;*.*\0";
          ofn.lpstrFile   = fbuf;
          ofn.nMaxFile    = MAX_PATH;
          ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
          ofn.lpstrTitle  = L"Pick 256 KB (262,144 B) MC68332 Boot Flash .bin";
          if (GetOpenFileNameW(&ofn)) {
            if (verify256KbBootRomFile(fbuf)) {
              st->epromPath  = fbuf;
              st->statusText = L"Verified 256 KB boot flash: " + st->epromPath;
            } else {
              st->statusText = L"Rejected: file must be an exact 262,144-byte (256 KB) 68K boot flash image.";
            }
            InvalidateRect(hw, nullptr, FALSE);
          }
          return 0;
        }
        case IDC_WIZ_BROWSE_CAL: {
          wchar_t disp[MAX_PATH]{}, dirBuf[MAX_PATH]{};
          BROWSEINFOW bi{};
          bi.hwndOwner      = hw;
          bi.pszDisplayName = disp;
          bi.lpszTitle      = L"Pick Folder of Raw .gbf / .zip Calibrations (Backed Up Into GunkSuite)";
          bi.ulFlags        = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_NONEWFOLDERBUTTON;
          PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
          if (pidl && SHGetPathFromIDListW(pidl, dirBuf) && dirBuf[0] != L'\0') {
            st->calDir     = dirBuf;
            st->statusText = L"Selected calibration folder: " + st->calDir;
            InvalidateRect(hw, nullptr, FALSE);
          }
          if (pidl) CoTaskMemFree(pidl);
          return 0;
        }
        case IDC_WIZ_PICK_CALZIP: {
          wchar_t fbuf[MAX_PATH]{};
          OPENFILENAMEW ofn{};
          ofn.lStructSize = sizeof(ofn);
          ofn.hwndOwner   = hw;
          ofn.lpstrFilter = L"Calibration Archive or Pack (*.gpack;*.zip;*.gbf)\0*.gpack;*.zip;*.gbf;*.*\0";
          ofn.lpstrFile   = fbuf;
          ofn.nMaxFile    = MAX_PATH;
          ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
          ofn.lpstrTitle  = L"Pick .gpack or .zip Calibration Archive";
          if (GetOpenFileNameW(&ofn)) {
            acceptDroppedPathIntoWizard(st, fbuf);
            InvalidateRect(hw, nullptr, FALSE);
          }
          return 0;
        }
        case IDC_WIZ_BROWSE_SEC: {
          wchar_t fbuf[MAX_PATH]{};
          OPENFILENAMEW ofn{};
          ofn.lStructSize = sizeof(ofn);
          ofn.hwndOwner   = hw;
          ofn.lpstrFilter = L"Security DLL, JAR, or Vault File (*.dll;*.bin;*.jar;*.ssa)\0*.dll;*.bin;*.jar;*.ssa;*.*\0";
          ofn.lpstrFile   = fbuf;
          ofn.nMaxFile    = MAX_PATH;
          ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
          ofn.lpstrTitle  = L"Pick Raw Security DLL, sec_vault.bin, sec_tables.bin, or JAR";
          if (GetOpenFileNameW(&ofn)) {
            st->secPath = fbuf;
            (void)sec_local::ingestLocalSourcePath(fbuf, &st->statusText);
            InvalidateRect(hw, nullptr, FALSE);
          }
          return 0;
        }
        case IDC_WIZ_PUSH_P4_CHK: {
          st->pushToP4 = !st->pushToP4;
          if (st->hBtnPushChk) {
            SetWindowTextW(
                st->hBtnPushChk,
                st->pushToP4
                    ? L"[\u2713] Automatically Sync Security Vault & .gpack to Connected ESP32-P4 Handheld (USB)"
                    : L"[  ] Automatically Sync Security Vault & .gpack to Connected ESP32-P4 Handheld (USB)");
            InvalidateRect(st->hBtnPushChk, nullptr, FALSE);
          }
          return 0;
        }
        case IDC_WIZ_BUILD_GO: {
          if (st->cardPath.empty()) {
            st->statusText = L"Pick or drag-and-drop a 32 MB (33,554,432 B) PCMCIA card .bin first.";
            InvalidateRect(hw, nullptr, FALSE);
            return 0;
          }
          if (st->buildThread.joinable()) st->buildThread.join();
          st->building = true;
          st->pct      = 4;
          st->statusText = st->calDir.empty()
              ? L"Building Card-Only Couch-Boot Workspace (calibrations can be added later in Settings)..."
              : L"Backing up originals & building standalone workspace in background...";
          if (st->hBtnBuild) EnableWindow(st->hBtnBuild, FALSE);
          InvalidateRect(hw, nullptr, FALSE);

          const std::wstring cardSnap  = st->cardPath;
          const std::wstring calSnap   = st->calDir;
          const std::wstring epromSnap = st->epromPath;
          const std::wstring secSnap   = st->secPath;
          const bool         doP4Sync  = st->pushToP4;

          st->buildThread = std::thread([hw, st, cardSnap, calSnap, epromSnap, secSnap, doP4Sync]() {
            WorkspaceAuditReport aud{};
            std::wstring err;
            const bool ok = prepareGunk68kWorkspaceHeadless(
                cardSnap, calSnap, epromSnap, secSnap, L"",
                [hw, st](int pct, const std::wstring &step) {
                  {
                    std::lock_guard<std::mutex> lk(st->mtx);
                    st->pct        = pct;
                    st->statusText = step;
                  }
                  if (IsWindow(hw)) PostMessageW(hw, PrepWizState::WM_WIZ_PROGRESS, 0, 0);
                },
                aud, err);
            if (ok && doP4Sync && (aud.sec_vault_ok || aud.gpack_ok)) {
              (void)autoProvisionConnectedHandheldFromVault(L"", true, [hw, st](const std::wstring &ps) {
                {
                  std::lock_guard<std::mutex> lk(st->mtx);
                  st->statusText = ps;
                }
                if (IsWindow(hw)) PostMessageW(hw, PrepWizState::WM_WIZ_PROGRESS, 0, 0);
              });
            }
            {
              std::lock_guard<std::mutex> lk(st->mtx);
              st->workerErr = err;
            }
            if (IsWindow(hw)) PostMessageW(hw, PrepWizState::WM_WIZ_DONE, ok ? 1 : 0, 0);
          });
          return 0;
        }
        case IDC_WIZ_CANCEL:
          st->succeeded = false;
          st->closed    = true;
          DestroyWindow(hw);
          return 0;
      }
      break;

    case PrepWizState::WM_WIZ_PROGRESS:
      InvalidateRect(hw, nullptr, FALSE);
      return 0;

    case PrepWizState::WM_WIZ_DONE:
      if (st) {
        if (st->buildThread.joinable()) st->buildThread.join();
        st->building = false;
        if (st->hBtnBuild) EnableWindow(st->hBtnBuild, TRUE);
        if (wp != 0) {
          st->succeeded = true;
          st->closed    = true;
          DestroyWindow(hw);
        } else {
          std::lock_guard<std::mutex> lk(st->mtx);
          st->pct        = 0;
          st->statusText = st->workerErr;
          InvalidateRect(hw, nullptr, FALSE);
        }
      }
      return 0;

    case WM_PAINT: {
      PAINTSTRUCT ps{};
      HDC hdc = BeginPaint(hw, &ps);
      RECT rc{};
      GetClientRect(hw, &rc);
      const int w = std::max<int>(1, rc.right - rc.left);
      const int h = std::max<int>(1, rc.bottom - rc.top);
      const auto &pal = theme_v246::g_active;
      const float s = st ? st->scale : 1.0f;

      Gdiplus::Bitmap bmp(w, h, PixelFormat32bppARGB);
      {
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

        Gdiplus::SolidBrush bgBr((Gdiplus::Color(pal.bg_modal)));
        g.FillRectangle(&bgBr, 0, 0, w, h);

        ownerdraw_ui::drawGunk68kBlueTileBadge(g, Gdiplus::RectF(28.0f * s, 16.0f * s, 54.0f * s, 54.0f * s));

        Gdiplus::FontFamily fam(L"Segoe UI");
        Gdiplus::Font fTitle(&fam, 18.0f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font fSub(&fam, 12.5f * s, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fBold(&fam, 13.0f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

        Gdiplus::SolidBrush priBr((Gdiplus::Color(pal.text_primary)));
        Gdiplus::SolidBrush secBr((Gdiplus::Color(pal.text_secondary)));
        Gdiplus::SolidBrush okBr((Gdiplus::Color(pal.emerald)));
        Gdiplus::SolidBrush warnBr((Gdiplus::Color(pal.amber)));

        g.DrawString(L"First-Time File Import & Self-Contained Original Backup Vault", -1, &fTitle,
                     Gdiplus::RectF(94.0f * s, 16.0f * s, w - 120.0f * s, 26.0f * s), nullptr, &priBr);
        g.DrawString(L"Drag & drop raw files anywhere on this window or pick below. Originals are backed up inside %LOCALAPPDATA%\\GunkSuite\\vault_originals\\.",
                     -1, &fSub, Gdiplus::RectF(94.0f * s, 44.0f * s, w - 120.0f * s, 32.0f * s), nullptr, &secBr);

        auto drawRowCard = [&](float topY, float cardH, const wchar_t *hdr, const std::wstring &val, bool ok) {
          Gdiplus::RectF cr(28.0f * s, topY, w - 250.0f * s, cardH);
          Gdiplus::GraphicsPath cp;
          ownerdraw_ui::addRoundedPath(cp, cr, 8.0f * s);
          Gdiplus::SolidBrush cFill((Gdiplus::Color(pal.bg_card)));
          g.FillPath(&cFill, &cp);
          Gdiplus::Pen cPen((Gdiplus::Color(ok ? pal.emerald : pal.amber)), 1.2f * s);
          g.DrawPath(&cPen, &cp);
          g.DrawString(hdr, -1, &fBold, Gdiplus::RectF(cr.X + 12.0f * s, cr.Y + 5.0f * s, cr.Width - 24.0f * s, 19.0f * s),
                       nullptr, &priBr);
          Gdiplus::StringFormat fmt;
          fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
          fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisPath);
          g.DrawString(val.c_str(), -1, &fSub,
                       Gdiplus::RectF(cr.X + 12.0f * s, cr.Y + 27.0f * s, cr.Width - 24.0f * s, 22.0f * s),
                       &fmt, ok ? &okBr : &warnBr);
        };

        if (st) {
          std::wstring curStatus;
          int curPct = 0;
          {
            std::lock_guard<std::mutex> lk(st->mtx);
            curStatus = st->statusText;
            curPct    = st->pct;
          }
          const std::wstring bootNote = st->epromPath.empty() ? L" [256KB Boot: Required]" : L" [256KB Boot: OK]";
          drawRowCard(96.0f * s, 62.0f * s, L"1. 32 MB Card .bin + 256 KB Boot Flash (Required for Boot)",
                      st->cardPath.empty() ? L"Drop 32 MB .bin + 256 KB boot .bin here or click PICK..."
                                           : (st->cardPath + bootNote),
                      !st->cardPath.empty() && !st->epromPath.empty());

          drawRowCard(170.0f * s, 60.0f * s, L"2. Raw .gbf Folder, .zip Archive, or .gpack (Optional for Couch-Boot)",
                      st->calDir.empty() ? L"Optional for offline card boot \u2014 required for ECU programming" : st->calDir,
                      !st->calDir.empty());

          const bool secReady = sec_local::queryVaultSummary().ready;
          drawRowCard(242.0f * s, 54.0f * s, L"3. Security DLL, sec_vault.bin, or sec_tables.bin (Optional for Couch-Boot)",
                      secReady ? L"Verified & Ready for vault_originals\\security\\sec_vault_original.bin"
                               : (st->secPath.empty() ? L"Optional for offline card boot \u2014 required for Auto-SAS / $27" : st->secPath),
                      secReady || !st->secPath.empty());

          Gdiplus::RectF pr(28.0f * s, 356.0f * s, w - 56.0f * s, 34.0f * s);
          Gdiplus::GraphicsPath pp;
          ownerdraw_ui::addRoundedPath(pp, pr, 7.0f * s);
          Gdiplus::SolidBrush pBg((Gdiplus::Color(pal.bg_card)));
          g.FillPath(&pBg, &pp);
          if (curPct > 0) {
            const float fw = std::clamp(static_cast<float>(curPct) / 100.0f, 0.03f, 1.0f) * pr.Width;
            Gdiplus::RectF fr(pr.X, pr.Y, fw, pr.Height);
            Gdiplus::GraphicsPath fp;
            ownerdraw_ui::addRoundedPath(fp, fr, 7.0f * s);
            Gdiplus::SolidBrush fBr((Gdiplus::Color(pal.diag_blue)));
            g.FillPath(&fBr, &fp);
          }
          Gdiplus::Pen pPen((Gdiplus::Color(pal.border_card)), 1.1f * s);
          g.DrawPath(&pPen, &pp);

          Gdiplus::StringFormat cfmt;
          cfmt.SetAlignment(Gdiplus::StringAlignmentCenter);
          cfmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
          cfmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
          g.DrawString(curStatus.c_str(), -1, &fBold, pr, &cfmt, &priBr);
        }
      }
      Gdiplus::Graphics gOut(hdc);
      gOut.DrawImage(&bmp, 0, 0);
      EndPaint(hw, &ps);
      return 0;
    }

    case WM_CLOSE:
      if (st && !st->building) {
        st->succeeded = false;
        st->closed    = true;
        DestroyWindow(hw);
      }
      return 0;
  }
  return DefWindowProcW(hw, msg, wp, lp);
}

bool runImportModalDialog(HWND hParent, float dpiScale, const WorkspaceAuditReport &initial) {
  theme_v246::loadPersistedStudioTheme();

  PrepWizState st{};
  st.scale = (dpiScale > 0.5f) ? dpiScale : 1.0f;

  const auto foundCards = autoFind32Mb68kCardImages();
  if (!foundCards.empty()) {
    st.cardPath = foundCards.front().path;
    st.cardNote = foundCards.front().summary;
  }
  const auto foundCals = autoFindLocalCalibrationFolders();
  if (!foundCals.empty()) {
    st.calDir = foundCals.front();
  }
  st.epromPath  = autoFind256KbEpromImage();
  st.secPath    = autoFindSecuritySourceFile();
  st.statusText = initial.ready ? initial.status_banner : initial.missing_reason;

  static bool s_reg = false;
  static const wchar_t *kWizCls = L"GdGunk68kWorkspacePrepWizWnd";
  if (!s_reg) {
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = PrepWizWndProc;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.hCursor       = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = kWizCls;
    RegisterClassExW(&wc);
    s_reg = true;
  }

  const int dlgW = static_cast<int>(820.0f * st.scale);
  const int dlgH = static_cast<int>(510.0f * st.scale);
  int x = CW_USEDEFAULT, y = CW_USEDEFAULT;
  if (hParent && IsWindow(hParent)) {
    RECT ro{};
    GetWindowRect(hParent, &ro);
    x = ro.left + ((ro.right - ro.left) - dlgW) / 2;
    y = ro.top + ((ro.bottom - ro.top) - dlgH) / 2;
    EnableWindow(hParent, FALSE);
  } else {
    x = (GetSystemMetrics(SM_CXSCREEN) - dlgW) / 2;
    y = (GetSystemMetrics(SM_CYSCREEN) - dlgH) / 2;
  }

  HWND hWiz = CreateWindowExW(
      WS_EX_DLGMODALFRAME, kWizCls,
      L"First-Time File Import & Backup Vault",
      WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
      x, y, dlgW, dlgH, hParent, nullptr, GetModuleHandleW(nullptr), &st);
  if (!hWiz) {
    if (hParent && IsWindow(hParent)) EnableWindow(hParent, TRUE);
    return false;
  }

  MSG m{};
  while (!st.closed && GetMessageW(&m, nullptr, 0, 0) > 0) {
    if (!IsDialogMessageW(hWiz, &m)) {
      TranslateMessage(&m);
      DispatchMessageW(&m);
    }
  }

  if (st.buildThread.joinable()) st.buildThread.join();

  if (hParent && IsWindow(hParent)) {
    EnableWindow(hParent, TRUE);
    SetForegroundWindow(hParent);
  }
  invalidateGunk68kWorkspaceCache();
  const auto post = verifyGunk68kWorkspaceReady();
  return st.succeeded && (post.ready || post.boot_ready);
}

} // namespace

bool runSmartFirstLaunchVaultFlow(HWND hParent,
                                  float dpiScale,
                                  bool allowInteractiveDialog,
                                  bool forceManageDialog,
                                  std::wstring *outBannerOrToast,
                                  bool *outDidFreshAutoImport) {
  if (outDidFreshAutoImport) *outDidFreshAutoImport = false;

  // 1. Fast Path: Already backed up in %LOCALAPPDATA%\GunkSuite\vault_originals\ -> instant load, 0 scanning, 0 popups!
  ensureGunk68kWorkingFilesFromOriginals();
  const WorkspaceAuditReport fastRep = getCachedGunk68kWorkspaceAudit(true);
  if ((fastRep.ready || fastRep.boot_ready) && !forceManageDialog) {
    if (outBannerOrToast) *outBannerOrToast = fastRep.status_banner;
    return true;
  }

  if (forceManageDialog) {
    const bool ok = runImportModalDialog(hParent, dpiScale, fastRep);
    const auto post = getCachedGunk68kWorkspaceAudit(true);
    if (outBannerOrToast) *outBannerOrToast = post.status_banner;
    return ok || post.ready || post.boot_ready;
  }

  // 2. First-Launch Auto-Scan (silent automatic backup into vault_originals\ if 32 MB card + 256 KB boot are discovered!)
  if (!isIsolatedVaultTestMode()) {
    const auto cards = autoFind32Mb68kCardImages();
    const auto cals  = autoFindLocalCalibrationFolders();
    const std::wstring boot256 = autoFind256KbEpromImage(cards.empty() ? L"" : cards.front().path.substr(0, cards.front().path.find_last_of(L"\\/")));
    const std::wstring secSrc  = autoFindSecuritySourceFile();
    (void)sec_local::ensureLocalVaultReady(true, nullptr);

    if (!cards.empty() && !boot256.empty()) {
      WorkspaceAuditReport built{};
      std::wstring buildErr;
      const std::wstring calOpt = cals.empty() ? L"" : cals.front();
      if (prepareGunk68kWorkspaceHeadless(cards.front().path, calOpt, boot256, secSrc, L"", nullptr, built, buildErr) &&
          (built.ready || built.boot_ready)) {
        invalidateGunk68kWorkspaceCache();
        if (outDidFreshAutoImport) *outDidFreshAutoImport = true;
        if (outBannerOrToast) {
          *outBannerOrToast = built.ready
              ? L"Originals backed up inside GunkSuite \u2014 external software & source folders are no longer required."
              : built.status_banner;
        }
        return true;
      }
    }
  }

  // 3. First-Launch Prompt When Files Are Not Auto-Found
  if (allowInteractiveDialog) {
    if (runImportModalDialog(hParent, dpiScale, fastRep)) {
      const auto post = getCachedGunk68kWorkspaceAudit(true);
      if (outDidFreshAutoImport) *outDidFreshAutoImport = true;
      if (outBannerOrToast) {
        *outBannerOrToast = post.ready
            ? L"Originals backed up inside GunkSuite \u2014 external software & source folders are no longer required."
            : post.status_banner;
      }
      return true;
    }
  }

  if (outBannerOrToast) *outBannerOrToast = fastRep.missing_reason;
  return false;
}

bool ensureGunk68kWorkspaceOrRunWizard(HWND hParent, float dpiScale) {
  return runSmartFirstLaunchVaultFlow(hParent, dpiScale, true, false, nullptr, nullptr);
}

} // namespace workspace_prep
} // namespace gd_studio
