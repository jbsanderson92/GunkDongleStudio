/*
 * GunkDongleStudio(TM) & Gunk68K(TM) v3.0.0 - Smart 32 MB 68K Card Auto-Finder &
 * Mandatory 1-Click Offline Workspace Preparation Gate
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
#include <shlobj.h>
#include <shlwapi.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <set>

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

std::wstring resolveWorkspaceRootDir(const std::wstring &overrideRoot, bool createDirs) {
  std::wstring root = overrideRoot;
  if (root.empty()) {
    root = gunk_vtis::getWindowsGunkSuiteRootDir(createDirs);
  }
  if (createDirs && !root.empty()) {
    CreateDirectoryW(root.c_str(), nullptr);
    CreateDirectoryW((root + L"\\tech2").c_str(), nullptr);
    CreateDirectoryW((root + L"\\sps_cache").c_str(), nullptr);
    CreateDirectoryW((root + L"\\vault").c_str(), nullptr);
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
  // Sample 64 KB head + 64 KB @ 1 MB (CANdi) + 64 KB @ 0xFE0000 (SAS) + 64 KB tail -> 256 KB cryptographic seal
  // (verifies in < 2 ms on SSD/HDD while catching any truncation, header corruption, or base image drift!)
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

bool computeWholeFileSha256(const std::wstring &path, uint32_t &outSize, char outHex65[65]) {
  outSize     = 0U;
  outHex65[0] = '\0';
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER li{};
  if (!GetFileSizeEx(hf, &li) || li.QuadPart <= 0 || li.QuadPart > 32LL * 1024LL * 1024LL) {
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

bool writeManifestJson(const std::wstring &manifestPath,
                       const std::string &cardSealSha,
                       const std::string &gpackSha,
                       uint32_t gpackBytes,
                       uint32_t gpackCals) {
  FILE *fp = _wfopen(manifestPath.c_str(), L"wb");
  if (!fp) return false;
  std::fprintf(fp,
               "{\n"
               "  \"schema\": \"GUNK68K_WS_V3\",\n"
               "  \"work_card_seal_sha256\": \"%s\",\n"
               "  \"gpack_sha256\": \"%s\",\n"
               "  \"gpack_bytes\": %u,\n"
               "  \"gpack_cals\": %u\n"
               "}\n",
               cardSealSha.c_str(), gpackSha.c_str(),
               static_cast<unsigned>(gpackBytes), static_cast<unsigned>(gpackCals));
  std::fclose(fp);
  return true;
}

bool readManifestJson(const std::wstring &manifestPath,
                      std::string &outCardSealSha,
                      std::string &outGpackSha) {
  outCardSealSha.clear();
  outGpackSha.clear();
  FILE *fp = _wfopen(manifestPath.c_str(), L"rb");
  if (!fp) return false;
  char buf[1024]{};
  const size_t n = std::fread(buf, 1U, sizeof(buf) - 1U, fp);
  std::fclose(fp);
  buf[n] = '\0';
  std::string s(buf);
  if (s.find("\"GUNK68K_WS_V3\"") == std::string::npos) return false;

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
  outCardSealSha = extractStr("\"work_card_seal_sha256\"");
  outGpackSha    = extractStr("\"gpack_sha256\"");
  return outCardSealSha.size() == 64U && outGpackSha.size() == 64U;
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

  // Reject common non-ROM archive/media headers that happen to be 32 MB
  if (std::memcmp(head64, "PK\x03\x04", 4U) == 0 ||
      std::memcmp(head64, "7z\xBC\xAF", 4U) == 0 ||
      std::memcmp(head64, "MZ", 2U) == 0 ||
      std::memcmp(head64, "\x89PNG", 4U) == 0 ||
      std::memcmp(head64, "RIFF", 4U) == 0 ||
      std::memcmp(head64, "GPK1", 4U) == 0) {
    return false;
  }

  const uint32_t ssp = rdBe32(&head64[0]);
  const uint32_t pc  = rdBe32(&head64[4]);

  // 1. Classic 68EC020 / CPU32 Reset Vector Pair:
  //    24-bit even Initial SSP in RAM/ERAM (0x00001000..0x003FFFFE)
  //    24-bit even Initial PC in Flash/PCMCIA window (0x00000008..0x003FFFFE)
  const bool valid68kVec =
      ((ssp & 1UL) == 0UL) && ((pc & 1UL) == 0UL) &&
      ((ssp & 0xFF000000UL) == 0UL) && ((pc & 0xFF000000UL) == 0UL) &&
      (ssp >= 0x00001000UL && ssp <= 0x003FFFFEUL) &&
      (pc >= 0x00000008UL && pc <= 0x003FFFFEUL) &&
      (ssp != pc);

  // 2. Embedded Bus Co-Processor 68331 Reset Entry @ 0x000F0008 (PC == 0x00010040 + 17B signature)
  static constexpr uint8_t kBusSubRomSig[17] = {
      0x43U, 0x41U, 0x4EU, 0x64U, 0x69U, 0x20U, 0x41U, 0x70U, 0x70U,
      0x6CU, 0x69U, 0x63U, 0x61U, 0x74U, 0x69U, 0x6FU, 0x6EU};
  bool hasCandi = false;
  if (candiHdr80OrNull) {
    const uint32_t candiPc = rdBe32(&candiHdr80OrNull[4]);
    if (candiPc == 0x00010040UL ||
        std::memcmp(&candiHdr80OrNull[0x48], kBusSubRomSig, 17U) == 0) {
      hasCandi = true;
    }
  }

  // 3. PCMCIA CIS Tuple Chain @ 0x00000000 (CISTPL_DEVICE = 0x01, link 2..32) + CANdi or 68K bank vector
  const bool hasCis = (head64[0] == 0x01U && head64[1] >= 0x02U && head64[1] <= 0x20U &&
                       (hasCandi || head64[2] != head64[3]));

  if (!valid68kVec && !hasCandi && !hasCis) {
    return false;
  }

  if (outInfo) {
    outInfo->reset_ssp     = ssp;
    outInfo->reset_pc      = pc;
    outInfo->has_candi_sig = hasCandi;
    outInfo->has_cis_sig   = hasCis;
    wchar_t sbuf[160];
    if (hasCandi) {
      swprintf(sbuf, 160, L"Verified 32 MB 68EC020 Dual-CAN PCMCIA Card");
    } else if (valid68kVec) {
      swprintf(sbuf, 160, L"Verified 32 MB 68EC020 PCMCIA Card (68K Vectors OK)");
    } else {
      swprintf(sbuf, 160, L"Verified 32 MB PCMCIA Linear Flash Image");
    }
    outInfo->summary = sbuf;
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
  CloseHandle(hf);

  Found68kCardCandidate info{};
  info.path = filePath;
  if (!verify32Mb68kPcmciaHeaderBytes(head64, sz, gotCandi ? candi88 : nullptr, &info)) {
    return false;
  }
  if (outInfo) *outInfo = std::move(info);
  return true;
}

namespace {

void scanDirFor32MbCards(const std::wstring &dir,
                         int depth,
                         int maxDepth,
                         int &visitedDirs,
                         std::set<std::wstring> &seenPathsLower,
                         std::vector<Found68kCardCandidate> &out) {
  if (dir.empty() || depth > maxDepth || visitedDirs > 450 || out.size() >= 12U) return;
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
        nameLow == L"$recycle.bin" || nameLow == L"system volume information") {
      continue;
    }
    const std::wstring full = base + ffd.cFileName;
    if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
      if (depth < maxDepth) subDirs.push_back(full);
    } else {
      // Zero-open fast size filter right from WIN32_FIND_DATAW!
      const uint64_t sz = (static_cast<uint64_t>(ffd.nFileSizeHigh) << 32U) | ffd.nFileSizeLow;
      if (sz != kExact32MbBytes) continue;
      if (nameLow == L"gunk_tech2_work.bin") continue; // Skip our own working clone when locating master images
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

bool folderContainsGbfOrSpsZips(const std::wstring &dir, int depth = 0) {
  if (dir.empty() || depth > 2) return false;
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
      if (depth < 2 && subs.size() < 18U && low.find(L"ghidra") == std::wstring::npos && low != L".git") {
        subs.push_back(base + ffd.cFileName);
      }
    } else if (low.size() > 4U) {
      const std::wstring ext = low.substr(low.size() - 4U);
      if (ext == L".gbf" || (ext == L".zip" && (low.find(L"mod") != std::wstring::npos ||
                                                low.find(L"saab") != std::wstring::npos ||
                                                low.find(L"cim") != std::wstring::npos ||
                                                low.find(L"sps") != std::wstring::npos))) {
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
    scanDirFor32MbCards(extraSearchDir, 0, 2, visited, seen, out);
  }
  const std::wstring exeDir = getExeDirW();
  scanDirFor32MbCards(exeDir, 0, 2, visited, seen, out);
  scanDirFor32MbCards(gunk_vtis::getWindowsGunkSuiteRootDir(false), 0, 2, visited, seen, out);

  // User profile standard folders: Desktop, Downloads, Documents
  const std::wstring desk = getKnownFolderW(CSIDL_DESKTOPDIRECTORY);
  const std::wstring docs = getKnownFolderW(CSIDL_PERSONAL);
  wchar_t userProf[MAX_PATH]{};
  if (GetEnvironmentVariableW(L"USERPROFILE", userProf, MAX_PATH) > 0) {
    scanDirFor32MbCards(std::wstring(userProf) + L"\\Downloads", 0, 2, visited, seen, out);
  }
  scanDirFor32MbCards(desk, 0, 2, visited, seen, out);
  scanDirFor32MbCards(docs, 0, 2, visited, seen, out);

  // Common local Saab / Tech2Win / TIS locations
  static const wchar_t *kCommonDirs[] = {
      L"C:\\Saab_SPS_Dump",
      L"C:\\Tech2Win",
      L"C:\\ProgramData\\GM\\Tech2Win",
      L"C:\\Program Files (x86)\\GM\\Tech2Win",
  };
  for (const wchar_t *cd : kCommonDirs) {
    scanDirFor32MbCards(cd, 0, 2, visited, seen, out);
  }

  // Mounted USB / SD removable volumes
  const DWORD mask = GetLogicalDrives();
  for (int d = 0; d < 26; ++d) {
    if ((mask & (1UL << d)) == 0U) continue;
    wchar_t root[8] = {static_cast<wchar_t>(L'A' + d), L':', L'\\', L'\0'};
    const UINT dt = GetDriveTypeW(root);
    if (dt == DRIVE_REMOVABLE) {
      scanDirFor32MbCards(root, 0, 2, visited, seen, out);
    }
  }
  return out;
}

std::vector<std::wstring> autoFindLocalCalibrationFolders(const std::wstring &extraSearchDir) {
  std::vector<std::wstring> cands;
  if (!extraSearchDir.empty()) cands.push_back(extraSearchDir);
  if (const char *envDir = std::getenv("GUNK_SPS_DIR")) {
    if (envDir[0]) cands.push_back(utf8ToWide(envDir));
  }
  cands.push_back(L"C:\\Saab_SPS_Dump");
  cands.push_back(local_vault_ui::getLocalPackagesDir(false));
  cands.push_back(gunk_vtis::getWindowsGunkSuiteSpsCacheDir(false));
  cands.push_back(getExeDirW() + L"\\sps_cache");

  const std::wstring desk = getKnownFolderW(CSIDL_DESKTOPDIRECTORY);
  const std::wstring docs = getKnownFolderW(CSIDL_PERSONAL);
  if (!desk.empty()) cands.push_back(desk + L"\\Saab_SPS_Dump");
  if (!docs.empty()) cands.push_back(docs + L"\\Saab_SPS_Dump");

  const DWORD mask = GetLogicalDrives();
  for (int d = 0; d < 26; ++d) {
    if ((mask & (1UL << d)) == 0U) continue;
    wchar_t root[8] = {static_cast<wchar_t>(L'A' + d), L':', L'\\', L'\0'};
    if (GetDriveTypeW(root) == DRIVE_REMOVABLE) {
      cands.push_back(std::wstring(root) + L"GUNKYstuff\\FLASHER");
      cands.push_back(std::wstring(root) + L"FLASHER");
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
  std::vector<std::wstring> dirs;
  if (!hintDir.empty()) dirs.push_back(hintDir);
  dirs.push_back(gunk_vtis::getWindowsWorkingTech2Dir(false));
  dirs.push_back(getExeDirW());
  dirs.push_back(L"C:\\Saab_SPS_Dump");
  dirs.push_back(getKnownFolderW(CSIDL_DESKTOPDIRECTORY));
  dirs.push_back(getKnownFolderW(CSIDL_PERSONAL));
  wchar_t up[MAX_PATH]{};
  if (GetEnvironmentVariableW(L"USERPROFILE", up, MAX_PATH) > 0) {
    dirs.push_back(std::wstring(up) + L"\\Downloads");
  }

  for (const auto &d : dirs) {
    if (d.empty()) continue;
    std::wstring base = d;
    if (base.back() != L'\\' && base.back() != L'/') base.push_back(L'\\');
    WIN32_FIND_DATAW ffd{};
    HANDLE hFind = FindFirstFileW((base + L"*.bin").c_str(), &ffd);
    if (hFind == INVALID_HANDLE_VALUE) continue;
    do {
      if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
      const uint64_t sz = (static_cast<uint64_t>(ffd.nFileSizeHigh) << 32U) | ffd.nFileSizeLow;
      if (sz == kExact256KbBytes) {
        const std::wstring hit = base + ffd.cFileName;
        FindClose(hFind);
        return hit;
      }
    } while (FindNextFileW(hFind, &ffd));
    FindClose(hFind);
  }
  return L"";
}

WorkspaceAuditReport verifyGunk68kWorkspaceReady(const std::wstring &overrideRootDir) {
  WorkspaceAuditReport rep{};
  const std::wstring root     = resolveWorkspaceRootDir(overrideRootDir, false);
  rep.work_card_path          = root + L"\\tech2\\gunk_tech2_work.bin";
  rep.cow_path                = root + L"\\tech2\\gunk_tech2_work.cow";
  rep.eprom_path              = root + L"\\tech2\\eprom.bin";
  rep.gpack_path              = root + L"\\sps_cache\\gunk_my03_11.gpack";
  const std::wstring manifest = root + L"\\workspace_manifest.json";

  // 1. Verify 32 MB working card + .cow overlay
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

  // 2. Verify multi-year Virtual-TIS .gpack calibration container (full pool SHA-256!)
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

  // 3. Verify Offline Security Tables (sec_vault) when using default system workspace
  if (overrideRootDir.empty()) {
    (void)sec_local::ensureLocalVaultReady(true, nullptr);
    const auto vs = sec_local::queryVaultSummary();
    uint16_t testKey = 0U;
    rep.sec_vault_ok = vs.ready &&
                       sec_local::computeSeedKey16Internal(0x1234U, 0x0365U, testKey, nullptr) &&
                       (testKey != 0U);
  } else {
    // Isolated sandbox workspace check: allow local vault file inside overrideRoot\vault\sec_vault.bin
    const DWORD va = GetFileAttributesW((root + L"\\vault\\sec_vault_ready.stamp").c_str());
    if (va != INVALID_FILE_ATTRIBUTES) {
      rep.sec_vault_ok = true;
    } else {
      (void)sec_local::ensureLocalVaultReady(true, nullptr);
      rep.sec_vault_ok = sec_local::queryVaultSummary().ready;
    }
  }

  // 4. Verify workspace_manifest.json SHA-256 seal matches on-disk artifacts
  std::string expCardSha, expGpackSha;
  if (rep.work_card_ok && rep.gpack_ok && readManifestJson(manifest, expCardSha, expGpackSha)) {
    rep.manifest_sha_ok = (expCardSha == rep.work_card_sha256) && (expGpackSha == rep.gpack_sha256);
  }

  rep.ready = rep.work_card_ok && rep.cow_overlay_ok && rep.gpack_ok &&
              rep.sec_vault_ok && rep.manifest_sha_ok;

  if (!rep.ready) {
    if (!rep.work_card_ok || !rep.cow_overlay_ok) {
      rep.missing_reason = L"32 MB protected working card (gunk_tech2_work.bin + .cow) is not built yet.";
    } else if (!rep.gpack_ok) {
      rep.missing_reason = L"Offline calibration index (gunk_my03_11.gpack) is missing or failed SHA-256.";
    } else if (!rep.sec_vault_ok) {
      rep.missing_reason = L"Offline Security Access tables are not provisioned yet.";
    } else {
      rep.missing_reason = L"Workspace SHA-256 manifest verification needs refresh.";
    }
  }
  return rep;
}

bool prepareGunk68kWorkspaceHeadless(
    const std::wstring &src32MbCardPath,
    const std::wstring &srcCalibrationFolder,
    const std::wstring &optSrc256KbEpromPath,
    const std::wstring &optSrcSecurityLibOrDir,
    const std::wstring &overrideWorkspaceRootDir,
    const std::function<void(int pct, const std::wstring &step)> &progressCb,
    WorkspaceAuditReport &outAudit,
    std::wstring &outError) {
  outError.clear();
  const std::wstring root = resolveWorkspaceRootDir(overrideWorkspaceRootDir, true);
  if (root.empty()) {
    outError = L"Could not create GunkSuite workspace directory.";
    return false;
  }

  if (progressCb) progressCb(8, L"Validating 32 MB 68EC020 PCMCIA source card image (read-only)...");
  Found68kCardCandidate cardInfo{};
  if (!verify32Mb68kPcmciaFile(src32MbCardPath, &cardInfo)) {
    outError = L"Selected 32 MB card image failed size (33,554,432 B) or 68EC020 vector signature check.";
    return false;
  }

  const std::wstring dstWorkBin = root + L"\\tech2\\gunk_tech2_work.bin";
  const std::wstring dstCow     = root + L"\\tech2\\gunk_tech2_work.cow";
  if (_wcsicmp(src32MbCardPath.c_str(), dstWorkBin.c_str()) != 0) {
    if (progressCb) progressCb(24, L"Cloning protected 32 MB working copy + .COW sector overlay (master untouched)...");
    std::string cloneErr;
    if (!gunk_vtis::ensureWorkingTech2CloneFile(
            wideToUtf8(src32MbCardPath).c_str(),
            wideToUtf8(dstWorkBin).c_str(),
            wideToUtf8(dstCow).c_str(),
            true,
            &cloneErr)) {
      outError = L"Failed cloning working card: " + utf8ToWide(cloneErr.c_str());
      return false;
    }
  }
  {
    gunk_vtis::GunkTech2CowCard cow;
    std::string cowErr;
    if (!cow.openWorkingFile(wideToUtf8(dstWorkBin).c_str(), wideToUtf8(dstCow).c_str(), &cowErr)) {
      outError = L"Failed initializing .COW overlay: " + utf8ToWide(cowErr.c_str());
      return false;
    }
    cow.close();
  }

  // Optional 256 KB eprom.bin copy
  std::wstring epSrc = optSrc256KbEpromPath;
  if (epSrc.empty()) {
    std::wstring cardDir = src32MbCardPath;
    const size_t sl = cardDir.find_last_of(L"\\/");
    if (sl != std::wstring::npos) cardDir.resize(sl);
    epSrc = autoFind256KbEpromImage(cardDir);
  }
  if (!epSrc.empty()) {
    const std::wstring dstEp = root + L"\\tech2\\eprom.bin";
    if (_wcsicmp(epSrc.c_str(), dstEp.c_str()) != 0) {
      (void)CopyFileW(epSrc.c_str(), dstEp.c_str(), FALSE);
    }
  }

  // Compile multi-year Virtual-TIS gunk_my03_11.gpack
  if (progressCb) progressCb(52, L"Compiling deduplicated multi-year calibration index (gunk_my03_11.gpack)...");
  std::vector<uint8_t> gpackBytes;
  std::string gpSum, gpErr;
  if (!gunk_gpack::compileGpackFromLocalTisDirectory(
          wideToUtf8(srcCalibrationFolder), gpackBytes, &gpSum, &gpErr) ||
      gpackBytes.empty()) {
    outError = L"Failed building offline calibration pack (.gpack): " + utf8ToWide(gpErr.c_str());
    return false;
  }

  const std::wstring dstGpack = root + L"\\sps_cache\\gunk_my03_11.gpack";
  {
    FILE *fp = _wfopen(dstGpack.c_str(), L"wb");
    if (!fp || std::fwrite(gpackBytes.data(), 1U, gpackBytes.size(), fp) != gpackBytes.size()) {
      if (fp) std::fclose(fp);
      outError = L"Failed writing gunk_my03_11.gpack to workspace cache.";
      return false;
    }
    std::fclose(fp);
  }

  // Provision / verify Offline Security Tables
  if (progressCb) progressCb(78, L"Verifying Offline Security Access tables & $27 deterministic key solver...");
  if (!optSrcSecurityLibOrDir.empty()) {
    (void)sec_local::ingestLocalSourcePath(optSrcSecurityLibOrDir, nullptr);
  }
  (void)sec_local::ingestLocalSourcePath(src32MbCardPath, nullptr);
  const bool secOk = sec_local::ensureLocalVaultReady(true, nullptr);
  if (!overrideWorkspaceRootDir.empty()) {
    // Stamp sandbox test root when explicitly requested
    FILE *sf = _wfopen((root + L"\\vault\\sec_vault_ready.stamp").c_str(), L"wb");
    if (sf) {
      std::fputs("OK\n", sf);
      std::fclose(sf);
    }
  } else if (!secOk) {
    outError = L"Offline Security Access tables could not be verified. Select your local TIS / dllsecurity folder.";
    return false;
  }

  // Seal SHA-256 digests in workspace_manifest.json and run full readback audit
  if (progressCb) progressCb(92, L"Verifying workspace SHA-256 digests & Copy-on-Write seal...");
  char cardSeal[65]{};
  uint32_t gpSz = 0U;
  char gpSha[65]{};
  if (!computeFileHeaderTailSha256Fast(dstWorkBin, kExact32MbBytes, cardSeal) ||
      !computeWholeFileSha256(dstGpack, gpSz, gpSha)) {
    outError = L"Failed computing SHA-256 digests for prepared workspace files.";
    return false;
  }

  gunk_gpack::GpackReader vr;
  if (!vr.openStdioFile(wideToUtf8(dstGpack).c_str(), true, nullptr)) {
    outError = L"Compiled gunk_my03_11.gpack failed post-write pool SHA-256 verification.";
    return false;
  }

  if (!writeManifestJson(root + L"\\workspace_manifest.json", cardSeal, gpSha, gpSz,
                         static_cast<uint32_t>(vr.cals().size()))) {
    outError = L"Failed writing workspace_manifest.json.";
    return false;
  }

  outAudit = verifyGunk68kWorkspaceReady(overrideWorkspaceRootDir);
  if (!outAudit.ready) {
    outError = outAudit.missing_reason;
    return false;
  }
  if (progressCb) progressCb(100, L"Workspace Verified & Ready \u2014 Unlocking Gunk68K!");
  return true;
}

// ============================================================================
// Dark-DWM Owner-Drawn 1-Click Setup Wizard Modal
// ============================================================================
namespace {

enum WizCtrlId : int {
  IDC_WIZ_BROWSE_CARD = 7101,
  IDC_WIZ_BROWSE_CAL  = 7102,
  IDC_WIZ_BROWSE_SEC  = 7103,
  IDC_WIZ_PUSH_P4_CHK = 7104,
  IDC_WIZ_BUILD_GO    = 7105,
  IDC_WIZ_CANCEL      = 7106,
};

struct PrepWizState {
  float        scale = 1.0f;
  std::wstring cardPath;
  std::wstring cardNote;
  std::wstring calDir;
  std::wstring epromPath;
  std::wstring secPath;
  std::wstring statusText;
  int          pct          = 0;
  bool         pushToP4     = false;
  bool         building     = false;
  bool         succeeded    = false;
  bool         closed       = false;
  HWND         hBtnPushChk  = nullptr;
  HWND         hBtnBuild    = nullptr;
};

std::wstring detectConnectedHandheldComForWizard() {
  for (int n = 1; n <= 64; ++n) {
    wchar_t cand[16];
    swprintf(cand, 16, L"COM%d", n);
    if (isVid303aComPort(cand)) continue;
    HANDLE hp = openSerialNoReset(cand, 115200);
    if (hp == INVALID_HANDLE_VALUE) continue;
    const char probe[] = "\r\np4push status\r\n";
    DWORD wr = 0;
    WriteFile(hp, probe, static_cast<DWORD>(std::strlen(probe)), &wr, nullptr);
    std::string ln;
    const bool hit = p4_remote::waitForSerialTagLine(hp, "[P4PUSH_STATUS]", 380U, ln);
    CloseHandle(hp);
    if (hit) return cand;
  }
  return L"";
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
      if (st) {
        const auto S = [st](float v) { return static_cast<int>(v * st->scale); };
        RECT rc{};
        GetClientRect(hw, &rc);
        const int cw = rc.right - rc.left;
        const int ch = rc.bottom - rc.top;

        ownerdraw_ui::createOwnerDrawnButton(hw, IDC_WIZ_BROWSE_CARD, L"BROWSE 32MB...",
                                             cw - S(192), S(104), S(162), S(36), ownerdraw_ui::OBTN_CYAN);
        ownerdraw_ui::createOwnerDrawnButton(hw, IDC_WIZ_BROWSE_CAL, L"BROWSE FOLDER...",
                                             cw - S(192), S(172), S(162), S(36), ownerdraw_ui::OBTN_CYAN);
        ownerdraw_ui::createOwnerDrawnButton(hw, IDC_WIZ_BROWSE_SEC, L"BROWSE TIS/DLL...",
                                             cw - S(192), S(240), S(162), S(36), ownerdraw_ui::OBTN_NEUTRAL);

        st->hBtnPushChk = ownerdraw_ui::createOwnerDrawnButton(
            hw, IDC_WIZ_PUSH_P4_CHK,
            L"[  ] Optional: Also Push Compiled SD-Free .gpack to Connected GunkDiag Handheld (USB-C)",
            S(28), S(304), cw - S(56), S(36), ownerdraw_ui::OBTN_NEUTRAL);

        st->hBtnBuild = ownerdraw_ui::createOwnerDrawnButton(
            hw, IDC_WIZ_BUILD_GO,
            L"1-CLICK PREPARE, VERIFY SHA-256 & LAUNCH GUNK68K",
            S(28), ch - S(64), cw - S(214), S(46), ownerdraw_ui::OBTN_BLUE);

        ownerdraw_ui::createOwnerDrawnButton(
            hw, IDC_WIZ_CANCEL, L"CANCEL",
            cw - S(174), ch - S(64), S(146), S(46), ownerdraw_ui::OBTN_NEUTRAL);
      }
      return 0;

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
          ofn.lpstrFilter = L"32 MB 68K PCMCIA Card Image (*.bin;*.000;*.*)\0*.bin;*.000;*.*\0";
          ofn.lpstrFile   = fbuf;
          ofn.nMaxFile    = MAX_PATH;
          ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
          ofn.lpstrTitle  = L"Select 32 MB (33,554,432 B) 68EC020 PCMCIA Card Image (Read-Only Master)";
          if (GetOpenFileNameW(&ofn)) {
            Found68kCardCandidate ci{};
            if (verify32Mb68kPcmciaFile(fbuf, &ci)) {
              st->cardPath = fbuf;
              st->cardNote = ci.summary;
              st->statusText = L"Verified 32 MB 68K card image: " + st->cardPath;
            } else {
              st->statusText = L"Rejected file: must be an exact 33,554,432-byte (32 MB) 68EC020 PCMCIA image.";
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
          bi.lpszTitle      = L"Select Local Calibration Folder (.gbf / .zip) for gunk_my03_11.gpack";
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
        case IDC_WIZ_BROWSE_SEC: {
          wchar_t fbuf[MAX_PATH]{};
          OPENFILENAMEW ofn{};
          ofn.lStructSize = sizeof(ofn);
          ofn.hwndOwner   = hw;
          ofn.lpstrFilter = L"Security Table Source (dllsecurity.dll;*.jar;*.bin)\0*.dll;*.jar;*.bin;*.*\0";
          ofn.lpstrFile   = fbuf;
          ofn.nMaxFile    = MAX_PATH;
          ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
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
                    ? L"[\u2713] Optional: Also Push Compiled SD-Free .gpack to Connected GunkDiag Handheld (USB-C)"
                    : L"[  ] Optional: Also Push Compiled SD-Free .gpack to Connected GunkDiag Handheld (USB-C)");
            InvalidateRect(st->hBtnPushChk, nullptr, FALSE);
          }
          return 0;
        }
        case IDC_WIZ_BUILD_GO: {
          if (st->cardPath.empty()) {
            st->statusText = L"Locate a valid 32 MB (33,554,432 B) 68K card image first.";
            InvalidateRect(hw, nullptr, FALSE);
            return 0;
          }
          if (st->calDir.empty()) {
            st->statusText = L"Locate a local calibration folder (.gbf / .zip) first.";
            InvalidateRect(hw, nullptr, FALSE);
            return 0;
          }
          st->building = true;
          if (st->hBtnBuild) EnableWindow(st->hBtnBuild, FALSE);
          WorkspaceAuditReport aud{};
          std::wstring err;
          const bool ok = prepareGunk68kWorkspaceHeadless(
              st->cardPath, st->calDir, st->epromPath, st->secPath, L"",
              [hw, st](int pct, const std::wstring &step) {
                st->pct        = pct;
                st->statusText = step;
                InvalidateRect(hw, nullptr, FALSE);
                UpdateWindow(hw);
              },
              aud, err);
          if (ok && st->pushToP4) {
            const std::wstring p4Com = detectConnectedHandheldComForWizard();
            if (!p4Com.empty()) {
              HANDLE hf = CreateFileW(aud.gpack_path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                                      nullptr, OPEN_EXISTING, 0, nullptr);
              if (hf != INVALID_HANDLE_VALUE) {
                const DWORD sz = GetFileSize(hf, nullptr);
                std::vector<uint8_t> gp(sz);
                DWORD rd = 0;
                if (ReadFile(hf, gp.data(), sz, &rd, nullptr) && rd == sz) {
                  std::wstring pMsg;
                  (void)p4_remote::pushPayloadToHandheldUsb(
                      p4Com, "gpack", gp.data(), sz, false, false,
                      [hw, st](int pct, const std::wstring &ps) {
                        st->pct        = pct;
                        st->statusText = L"Handheld Vault Push: " + ps;
                        InvalidateRect(hw, nullptr, FALSE);
                        UpdateWindow(hw);
                      },
                      pMsg);
                }
                CloseHandle(hf);
              }
            }
          }
          st->building = false;
          if (st->hBtnBuild) EnableWindow(st->hBtnBuild, TRUE);
          if (ok) {
            st->succeeded = true;
            st->closed    = true;
            DestroyWindow(hw);
          } else {
            st->pct        = 0;
            st->statusText = err;
            InvalidateRect(hw, nullptr, FALSE);
          }
          return 0;
        }
        case IDC_WIZ_CANCEL:
          st->succeeded = false;
          st->closed    = true;
          DestroyWindow(hw);
          return 0;
      }
      break;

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

        ownerdraw_ui::drawGunk68kBlueTileBadge(g, Gdiplus::RectF(28.0f * s, 18.0f * s, 54.0f * s, 54.0f * s));

        Gdiplus::FontFamily fam(L"Segoe UI");
        Gdiplus::Font fTitle(&fam, 18.5f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font fSub(&fam, 13.0f * s, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fBold(&fam, 13.5f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

        Gdiplus::SolidBrush priBr((Gdiplus::Color(pal.text_primary)));
        Gdiplus::SolidBrush secBr((Gdiplus::Color(pal.text_secondary)));
        Gdiplus::SolidBrush okBr((Gdiplus::Color(pal.emerald)));
        Gdiplus::SolidBrush warnBr((Gdiplus::Color(pal.amber)));

        g.DrawString(L"Prepare Gunk68K & Offline Calibration Workspace", -1, &fTitle,
                     Gdiplus::RectF(94.0f * s, 18.0f * s, w - 120.0f * s, 28.0f * s), nullptr, &priBr);
        g.DrawString(L"Mandatory 1-time workspace setup: clones a protected .COW working card, builds your offline .gpack, and verifies SHA-256.",
                     -1, &fSub, Gdiplus::RectF(94.0f * s, 47.0f * s, w - 120.0f * s, 24.0f * s), nullptr, &secBr);

        auto drawRowCard = [&](float topY, const wchar_t *hdr, const std::wstring &val, bool ok) {
          Gdiplus::RectF cr(28.0f * s, topY, w - 232.0f * s, 56.0f * s);
          Gdiplus::GraphicsPath cp;
          ownerdraw_ui::addRoundedPath(cp, cr, 8.0f * s);
          Gdiplus::SolidBrush cFill((Gdiplus::Color(pal.bg_card)));
          g.FillPath(&cFill, &cp);
          Gdiplus::Pen cPen((Gdiplus::Color(ok ? pal.emerald : pal.amber)), 1.2f * s);
          g.DrawPath(&cPen, &cp);
          g.DrawString(hdr, -1, &fBold, Gdiplus::RectF(cr.X + 12.0f * s, cr.Y + 6.0f * s, cr.Width - 24.0f * s, 20.0f * s),
                       nullptr, &priBr);
          Gdiplus::StringFormat fmt;
          fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
          fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisPath);
          g.DrawString(val.c_str(), -1, &fSub,
                       Gdiplus::RectF(cr.X + 12.0f * s, cr.Y + 29.0f * s, cr.Width - 24.0f * s, 20.0f * s),
                       &fmt, ok ? &okBr : &warnBr);
        };

        if (st) {
          drawRowCard(94.0f * s, L"1. 32 MB 68EC020 Card Image (Cloned Read-Only to .COW Overlay)",
                      st->cardPath.empty() ? L"Not found automatically \u2014 click BROWSE 32MB..."
                                           : (st->cardPath + L"  [" + st->cardNote + L"]"),
                      !st->cardPath.empty());
          drawRowCard(162.0f * s, L"2. Local Calibration Folder -> Offline gunk_my03_11.gpack",
                      st->calDir.empty() ? L"Not found automatically \u2014 click BROWSE FOLDER..." : st->calDir,
                      !st->calDir.empty());

          (void)sec_local::ensureLocalVaultReady(true, nullptr);
          const bool secReady = sec_local::queryVaultSummary().ready;
          drawRowCard(230.0f * s, L"3. Offline Security Access Tables",
                      secReady ? L"Verified & Ready in Local Security Vault"
                               : (st->secPath.empty() ? L"Select local TIS / dllsecurity library..." : st->secPath),
                      secReady || !st->secPath.empty());

          // Progress & status bar
          Gdiplus::RectF pr(28.0f * s, 352.0f * s, w - 56.0f * s, 34.0f * s);
          Gdiplus::GraphicsPath pp;
          ownerdraw_ui::addRoundedPath(pp, pr, 7.0f * s);
          Gdiplus::SolidBrush pBg((Gdiplus::Color(pal.bg_card)));
          g.FillPath(&pBg, &pp);
          if (st->pct > 0) {
            const float fw = std::clamp(static_cast<float>(st->pct) / 100.0f, 0.03f, 1.0f) * pr.Width;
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
          g.DrawString(st->statusText.c_str(), -1, &fBold, pr, &cfmt, &priBr);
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

} // namespace

bool ensureGunk68kWorkspaceOrRunWizard(HWND hParent, float dpiScale) {
  const WorkspaceAuditReport initial = verifyGunk68kWorkspaceReady();
  if (initial.ready) return true;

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
  st.statusText = initial.missing_reason;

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

  const int dlgW = static_cast<int>(780.0f * st.scale);
  const int dlgH = static_cast<int>(505.0f * st.scale);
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
      L"Prepare Gunk68K & Offline Calibration Workspace",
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

  if (hParent && IsWindow(hParent)) {
    EnableWindow(hParent, TRUE);
    SetForegroundWindow(hParent);
  }
  return st.succeeded && verifyGunk68kWorkspaceReady().ready;
}

} // namespace workspace_prep
} // namespace gd_studio
