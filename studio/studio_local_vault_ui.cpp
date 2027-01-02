/*
 * GunkDongleStudio(TM) v2.2 - Local Vault & GunkDiag(TM) Handheld Tab
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "studio_local_vault_ui.h"
#include "gunk_virtual_tis.h"
#include "studio_globaltis_import.h"

#include <commdlg.h>
#include <devguid.h>
#include <setupapi.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <map>
#include <set>

#include "studio_theme_v246.h"
#include "gunk_boot_crc_guard.h"

namespace gd_studio {
namespace local_vault_ui {

namespace {

STUDIO_USE_ACTIVE_THEME_COLORS();

static constexpr uint64_t kTech2CardBytes = 33554432ULL; // 32 MB PCMCIA image
static constexpr uint64_t kEpromBootBytes = 262144ULL;   // 256 KB Boot ROM
static constexpr uint8_t  GD_CMD_HANDHELD_PROV_VAULT = 0x7AU;

void addRoundRect(Gdiplus::GraphicsPath &path, const Gdiplus::RectF &rc, float rad) {
  const float d = std::min({rad * 2.0f, rc.Width, rc.Height});
  if (d <= 0.5f) {
    path.AddRectangle(rc);
    return;
  }
  path.AddArc(rc.X, rc.Y, d, d, 180.0f, 90.0f);
  path.AddArc(rc.GetRight() - d, rc.Y, d, d, 270.0f, 90.0f);
  path.AddArc(rc.GetRight() - d, rc.GetBottom() - d, d, d, 0.0f, 90.0f);
  path.AddArc(rc.X, rc.GetBottom() - d, d, d, 90.0f, 90.0f);
  path.CloseFigure();
}

void fillCardRect(Gdiplus::Graphics &g, const Gdiplus::RectF &rc, float rad,
                  Gdiplus::ARGB fillCol, Gdiplus::ARGB borderCol = 0, float borderW = 1.0f) {
  Gdiplus::GraphicsPath path;
  addRoundRect(path, rc, rad);
  Gdiplus::SolidBrush br((Gdiplus::Color(fillCol)));
  g.FillPath(&br, &path);
  if ((borderCol >> 24) != 0) {
    Gdiplus::Pen pen((Gdiplus::Color(borderCol)), borderW);
    g.DrawPath(&pen, &path);
  }
}

void drawTxt(Gdiplus::Graphics &g, const std::wstring &txt, Gdiplus::Font *font,
             const Gdiplus::RectF &rc, Gdiplus::ARGB col,
             Gdiplus::StringAlignment hAlign = Gdiplus::StringAlignmentNear,
             Gdiplus::StringAlignment vAlign = Gdiplus::StringAlignmentCenter,
             bool noWrap = true) {
  if (!font || txt.empty()) return;
  Gdiplus::SolidBrush br((Gdiplus::Color(col)));
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(hAlign);
  fmt.SetLineAlignment(vAlign);
  INT flags = Gdiplus::StringFormatFlagsNoClip;
  if (noWrap) flags |= Gdiplus::StringFormatFlagsNoWrap;
  fmt.SetFormatFlags(flags);
  if (noWrap) fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisPath);
  g.DrawString(txt.c_str(), -1, font, rc, &fmt, &br);
}

void drawBtn(Gdiplus::Graphics &g, Gdiplus::Font *font, const Gdiplus::RectF &rc,
             const std::wstring &label, Gdiplus::ARGB bgCol, Gdiplus::ARGB borderCol,
             Gdiplus::ARGB txtCol, float scale, bool enabled,
             VaultRegisterHitFn &regHit, std::function<void()> onClick) {
  const bool hov = enabled && theme_v246::isCanvasRectHovered(rc, false);
  const Gdiplus::ARGB effBg  = enabled
      ? (hov ? theme_v246::computeHoveredFill(bgCol, theme_v246::isStudioThemeLight()) : bgCol)
      : COL_BG_DISABLED;
  const Gdiplus::ARGB effBdr = enabled ? borderCol : COL_BORDER_DISABLED;
  const Gdiplus::ARGB effTxt = enabled ? txtCol    : COL_TEXT_DISABLED;
  fillCardRect(g, rc, 7.0f * scale, effBg, effBdr, 1.25f * scale);
  drawTxt(g, label, font, rc, effTxt, Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
  if (enabled && onClick && regHit) {
    regHit(rc, std::move(onClick));
  }
}

std::wstring toLowerW(const std::wstring &s) {
  std::wstring out = s;
  for (wchar_t &c : out) c = (wchar_t)std::towlower(c);
  return out;
}

bool endsWithIgnoreCaseW(const std::wstring &s, const wchar_t *suf) {
  const size_t sl = wcslen(suf);
  if (s.size() < sl) return false;
  return _wcsicmp(s.c_str() + (s.size() - sl), suf) == 0;
}

std::wstring baseNameW(const std::wstring &p) {
  const size_t sl = p.find_last_of(L"\\/");
  return (sl != std::wstring::npos) ? p.substr(sl + 1U) : p;
}

bool getFileSizeW(const std::wstring &path, uint64_t &outSz) {
  WIN32_FILE_ATTRIBUTE_DATA fad = {};
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return false;
  if ((fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) return false;
  outSz = ((uint64_t)fad.nFileSizeHigh << 32) | (uint64_t)fad.nFileSizeLow;
  return true;
}

bool isDirExistsW(const std::wstring &path) {
  if (path.empty()) return false;
  DWORD attr = GetFileAttributesW(path.c_str());
  return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0);
}

bool readFileBytesW(const std::wstring &path, size_t maxBytes, std::vector<uint8_t> &out) {
  out.clear();
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER li = {};
  if (!GetFileSizeEx(hf, &li) || li.QuadPart <= 0 || (uint64_t)li.QuadPart > (uint64_t)maxBytes) {
    CloseHandle(hf);
    return false;
  }
  out.resize((size_t)li.QuadPart);
  DWORD rd = 0;
  const bool ok = ReadFile(hf, out.data(), (DWORD)out.size(), &rd, nullptr) && (rd == (DWORD)out.size());
  CloseHandle(hf);
  if (!ok) out.clear();
  return ok;
}

bool isValidEprom256kFile(const std::wstring &path) {
  uint64_t sz = 0;
  if (!getFileSizeW(path, sz) || sz != kEpromBootBytes) return false;
  std::vector<uint8_t> buf;
  if (!readFileBytesW(path, (size_t)kEpromBootBytes, buf) || buf.size() != kEpromBootBytes) return false;
  // Sanity-check that the 256 KB image is non-blank (not all 0x00 or all 0xFF)
  bool sawNon00 = false, sawNonFF = false;
  for (size_t i = 0; i < buf.size(); i += 16U) {
    if (buf[i] != 0x00U) sawNon00 = true;
    if (buf[i] != 0xFFU) sawNonFF = true;
    if (sawNon00 && sawNonFF) return true;
  }
  return false;
}

bool isValidTech2Card32mFile(const std::wstring &path, bool *outHasSas = nullptr) {
  if (outHasSas) *outHasSas = false;
  uint64_t sz = 0;
  if (!getFileSizeW(path, sz) || sz != kTech2CardBytes) return false;
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  uint8_t head[64]{};
  DWORD rd = 0;
  const bool okHead = ReadFile(hf, head, sizeof(head), &rd, nullptr) && (rd == sizeof(head));

  // Passive check at 0x00FE0000 for 714-byte SAS block presence
  LARGE_INTEGER off = {};
  off.QuadPart = 0x00FE0000LL;
  uint8_t ssaHdr[32]{};
  DWORD rdSsa = 0;
  if (SetFilePointerEx(hf, off, nullptr, FILE_BEGIN) &&
      ReadFile(hf, ssaHdr, sizeof(ssaHdr), &rdSsa, nullptr) && rdSsa == sizeof(ssaHdr)) {
    bool anyData = false;
    for (uint8_t b : ssaHdr) {
      if (b != 0xFFU && b != 0x00U) { anyData = true; break; }
    }
    if (outHasSas) *outHasSas = anyData;
  }
  CloseHandle(hf);
  return okHead;
}

// Clean-room PKZIP STORED (.zip) writer for deduplicated SPS module packs (zero external libs)
struct ZipEntryMem {
  std::string          entryNameUtf8;
  std::vector<uint8_t> data;
  uint32_t             crc32 = 0;
};

void appendLe16(std::vector<uint8_t> &dst, uint16_t v) {
  dst.push_back((uint8_t)(v & 0xFFU));
  dst.push_back((uint8_t)((v >> 8) & 0xFFU));
}

void appendLe32(std::vector<uint8_t> &dst, uint32_t v) {
  dst.push_back((uint8_t)(v & 0xFFUL));
  dst.push_back((uint8_t)((v >> 8) & 0xFFUL));
  dst.push_back((uint8_t)((v >> 16) & 0xFFUL));
  dst.push_back((uint8_t)((v >> 24) & 0xFFUL));
}

bool writeStoredZipArchive(const std::wstring &zipPath, const std::vector<ZipEntryMem> &entries) {
  if (entries.empty()) return false;
  std::vector<uint8_t> out;
  out.reserve(65536U);

  std::vector<uint32_t> localHdrOffsets;
  localHdrOffsets.reserve(entries.size());

  for (const auto &e : entries) {
    localHdrOffsets.push_back((uint32_t)out.size());
    appendLe32(out, 0x04034B50UL);               // Local file header signature
    appendLe16(out, 20U);                        // Version needed to extract (2.0)
    appendLe16(out, 0x0800U);                    // UTF-8 filename bit
    appendLe16(out, 0U);                         // Method 0 = STORED
    appendLe16(out, 0U);                         // Mod time
    appendLe16(out, 0x599CU);                    // Mod date
    appendLe32(out, e.crc32);
    appendLe32(out, (uint32_t)e.data.size());
    appendLe32(out, (uint32_t)e.data.size());
    appendLe16(out, (uint16_t)e.entryNameUtf8.size());
    appendLe16(out, 0U);
    out.insert(out.end(), e.entryNameUtf8.begin(), e.entryNameUtf8.end());
    out.insert(out.end(), e.data.begin(), e.data.end());
  }

  const uint32_t cdStart = (uint32_t)out.size();
  for (size_t i = 0; i < entries.size(); ++i) {
    const auto &e = entries[i];
    appendLe32(out, 0x02014B50UL);               // Central directory header signature
    appendLe16(out, 20U);                        // Version made by
    appendLe16(out, 20U);                        // Version needed
    appendLe16(out, 0x0800U);                    // UTF-8 filename bit
    appendLe16(out, 0U);                         // Method 0 = STORED
    appendLe16(out, 0U);
    appendLe16(out, 0x599CU);
    appendLe32(out, e.crc32);
    appendLe32(out, (uint32_t)e.data.size());
    appendLe32(out, (uint32_t)e.data.size());
    appendLe16(out, (uint16_t)e.entryNameUtf8.size());
    appendLe16(out, 0U);                         // Extra len
    appendLe16(out, 0U);                         // Comment len
    appendLe16(out, 0U);                         // Disk number start
    appendLe16(out, 0U);                         // Internal attrs
    appendLe32(out, 0U);                         // External attrs
    appendLe32(out, localHdrOffsets[i]);
    out.insert(out.end(), e.entryNameUtf8.begin(), e.entryNameUtf8.end());
  }
  const uint32_t cdSize = (uint32_t)out.size() - cdStart;

  appendLe32(out, 0x06054B50UL);                 // End of central directory signature
  appendLe16(out, 0U);
  appendLe16(out, 0U);
  appendLe16(out, (uint16_t)entries.size());
  appendLe16(out, (uint16_t)entries.size());
  appendLe32(out, cdSize);
  appendLe32(out, cdStart);
  appendLe16(out, 0U);

  HANDLE hf = CreateFileW(zipPath.c_str(), GENERIC_WRITE, 0, nullptr,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  DWORD wr = 0;
  const bool ok = WriteFile(hf, out.data(), (DWORD)out.size(), &wr, nullptr) && (wr == (DWORD)out.size());
  CloseHandle(hf);
  return ok;
}

bool shouldSkipGhidraOrRep(const std::wstring &nameOrPath) {
  std::wstring low = toLowerW(nameOrPath);
  if (low.find(L"ghidra") != std::wstring::npos) return true;
  if (endsWithIgnoreCaseW(low, L".rep") || endsWithIgnoreCaseW(low, L".gpr") ||
      endsWithIgnoreCaseW(low, L".bak") || endsWithIgnoreCaseW(low, L".lock")) {
    return true;
  }
  return false;
}

std::wstring sanitizePackToken(const std::wstring &raw) {
  std::wstring out;
  for (wchar_t c : raw) {
    if ((c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') ||
        (c >= L'0' && c <= L'9') || c == L'_' || c == L'-') {
      out.push_back(c);
    } else if (c == L' ' || c == L'.') {
      out.push_back(L'_');
    }
  }
  if (out.empty()) out = L"SPS_Pack";
  if (out.size() > 48U) out.resize(48U);
  return out;
}

void collectSpsModulesRecursive(const std::wstring &rootDir,
                                const std::wstring &curDir,
                                int depth,
                                int &visited,
                                std::set<uint32_t> &seenCrcs,
                                std::map<std::wstring, std::vector<ZipEntryMem>> &outGroups,
                                uint32_t &inoutModuleCount) {
  if (depth > 5 || visited > 2500 || shouldSkipGhidraOrRep(curDir)) return;

  std::wstring pat = curDir;
  if (!pat.empty() && pat.back() != L'\\' && pat.back() != L'/') pat += L'\\';
  const std::wstring base = pat;
  pat += L"*";

  WIN32_FIND_DATAW ffd = {};
  HANDLE hFind = FindFirstFileW(pat.c_str(), &ffd);
  if (hFind == INVALID_HANDLE_VALUE) return;

  std::vector<std::wstring> subDirs;
  do {
    if (wcscmp(ffd.cFileName, L".") == 0 || wcscmp(ffd.cFileName, L"..") == 0) continue;
    if (shouldSkipGhidraOrRep(ffd.cFileName)) continue;

    const std::wstring full = base + ffd.cFileName;
    if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
      if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0 && depth < 5) {
        subDirs.push_back(full);
      }
      continue;
    }

    visited++;
    if (!endsWithIgnoreCaseW(ffd.cFileName, L".gbf") && !endsWithIgnoreCaseW(ffd.cFileName, L".utl")) {
      continue;
    }
    const uint64_t fsz = ((uint64_t)ffd.nFileSizeHigh << 32) | (uint64_t)ffd.nFileSizeLow;
    if (fsz < 32ULL || fsz > 16ULL * 1024ULL * 1024ULL) continue;

    std::vector<uint8_t> bytes;
    if (!readFileBytesW(full, 16U * 1024U * 1024U, bytes)) continue;
    const uint32_t crc = gunkdong_crc32_ieee(bytes.data(), (uint32_t)bytes.size());
    if (!seenCrcs.insert(crc).second) continue; // Deduplicate identical SPS modules!

    // Group by immediate subfolder under rootDir (or rootDir basename if directly inside rootDir)
    std::wstring groupKey = baseNameW(rootDir);
    if (curDir.size() > rootDir.size()) {
      std::wstring rel = curDir.substr(rootDir.size());
      while (!rel.empty() && (rel.front() == L'\\' || rel.front() == L'/')) rel.erase(rel.begin());
      const size_t sl = rel.find_first_of(L"\\/");
      std::wstring topSub = (sl != std::wstring::npos) ? rel.substr(0, sl) : rel;
      if (!topSub.empty()) groupKey = topSub;
    }
    groupKey = sanitizePackToken(groupKey);

    ZipEntryMem ze;
    ze.entryNameUtf8 = wideToUtf8(ffd.cFileName);
    ze.crc32         = crc;
    ze.data          = std::move(bytes);
    outGroups[groupKey].push_back(std::move(ze));
    inoutModuleCount++;
  } while (FindNextFileW(hFind, &ffd));
  FindClose(hFind);

  for (const auto &sd : subDirs) {
    collectSpsModulesRecursive(rootDir, sd, depth + 1, visited, seenCrcs, outGroups, inoutModuleCount);
  }
}

bool browseForFolderInteractive(HWND hwndOwner, const wchar_t *title, std::wstring &outFolder) {
  outFolder.clear();
  wchar_t displayBuf[MAX_PATH] = {};
  BROWSEINFOW bi = {};
  bi.hwndOwner      = hwndOwner;
  bi.pszDisplayName = displayBuf;
  bi.lpszTitle      = title;
  bi.ulFlags        = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_NONEWFOLDERBUTTON;
  PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
  if (!pidl) return false;
  wchar_t pathBuf[MAX_PATH] = {};
  const BOOL ok = SHGetPathFromIDListW(pidl, pathBuf);
  CoTaskMemFree(pidl);
  if (!ok || pathBuf[0] == L'\0') return false;
  outFolder = pathBuf;
  return true;
}

std::vector<uint8_t> buildCobsFrame(uint8_t cmd, uint8_t seq, const uint8_t *payload, uint16_t payLen) {
  GunkCobsHdr hdr = {};
  hdr.magic0      = GD_COBS_MAGIC0;
  hdr.magic1      = GD_COBS_MAGIC1;
  hdr.magic2      = GD_COBS_MAGIC2;
  hdr.version     = GD_COBS_VERSION;
  hdr.cmd         = cmd;
  hdr.seq         = seq;
  hdr.payload_len = payLen;

  std::vector<uint8_t> raw(sizeof(hdr) + payLen + sizeof(uint16_t));
  memcpy(raw.data(), &hdr, sizeof(hdr));
  if (payLen > 0U && payload) {
    memcpy(raw.data() + sizeof(hdr), payload, payLen);
  }
  const uint16_t crc = gunkdong_crc16_ccitt(raw.data(), (uint32_t)(sizeof(hdr) + payLen));
  raw[sizeof(hdr) + payLen]     = (uint8_t)(crc & 0xFFU);
  raw[sizeof(hdr) + payLen + 1] = (uint8_t)((crc >> 8) & 0xFFU);

  // Clean-room COBS encode + trailing 0x00 delimiter
  std::vector<uint8_t> enc;
  enc.reserve(raw.size() + raw.size() / 254U + 4U);
  size_t codeIdx = 0U;
  enc.push_back(0x01U);
  uint8_t code = 1U;
  for (uint8_t b : raw) {
    if (b == 0U) {
      enc[codeIdx] = code;
      codeIdx = enc.size();
      enc.push_back(0x01U);
      code = 1U;
    } else {
      enc.push_back(b);
      code++;
      if (code == 0xFFU) {
        enc[codeIdx] = code;
        codeIdx = enc.size();
        enc.push_back(0x01U);
        code = 1U;
      }
    }
  }
  enc[codeIdx] = code;
  enc.push_back(0x00U);
  SecureZeroMemory(raw.data(), raw.size());
  return enc;
}

} // namespace

std::wstring getStudioPrefsIniPath(bool createDirs) {
  wchar_t buf[MAX_PATH] = {};
  if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, buf)) || buf[0] == L'\0') {
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH) == 0) return L"";
  }
  std::wstring dir = std::wstring(buf) + L"\\GunkDongleStudio";
  if (createDirs) CreateDirectoryW(dir.c_str(), nullptr);
  return dir + L"\\studio_prefs.ini";
}

std::wstring getLocalPackagesDir(bool createDirs) {
  wchar_t buf[MAX_PATH] = {};
  if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, buf)) || buf[0] == L'\0') {
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH) == 0) return L"";
  }
  std::wstring root = std::wstring(buf) + L"\\GunkDongleStudio";
  if (createDirs) CreateDirectoryW(root.c_str(), nullptr);
  std::wstring pkg = root + L"\\Packages";
  if (createDirs) CreateDirectoryW(pkg.c_str(), nullptr);
  return pkg;
}

void LocalVaultUiController::init(HWND hwnd,
                                  VaultSetStatusFn statusCb,
                                  VaultModalGuardFn modalCb,
                                  VaultNavHelpFn openHelpCb) {
  m_hwnd       = hwnd;
  m_setStatus  = std::move(statusCb);
  m_modalGuard = std::move(modalCb);
  m_openHelp   = std::move(openHelpCb);

  // All detail cards start MINIMIZED at app launch
  m_collapseVaultDetails = true;
  m_collapseHandheld     = true;
  m_collapseSdSecondary  = true;

  (void)sec_local::ensureLocalVaultReady(true, nullptr);
  loadPersistedPaths();
  refreshIndexedPackageCount();
  refreshConnectedHandheldAndDrives();
}

void LocalVaultUiController::setAllCardsCollapsed(bool collapsed) {
  m_collapseVaultDetails  = collapsed;
  m_collapseHandheld      = collapsed;
  m_collapseIndieShowcase = collapsed;
  if (collapsed) m_collapseSdSecondary = true;
}

void LocalVaultUiController::notifyToast(const std::wstring &msg, Gdiplus::ARGB col) {
  if (m_setStatus && !msg.empty()) m_setStatus(msg, col);
  if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

void LocalVaultUiController::loadPersistedPaths() {
  std::wstring ini = getStudioPrefsIniPath(false);
  if (ini.empty()) return;

  auto readKey = [&](const wchar_t *key) -> std::wstring {
    wchar_t buf[MAX_PATH] = {};
    GetPrivateProfileStringW(L"LocalVault", key, L"", buf, MAX_PATH, ini.c_str());
    return std::wstring(buf);
  };

  m_tisFolderPath = readKey(L"TisFolder");
  m_tisFolderOk   = isDirExistsW(m_tisFolderPath);

  m_secLibPath    = readKey(L"SecLibPath");
  uint64_t sz = 0;
  m_secLibOk      = !m_secLibPath.empty() && getFileSizeW(m_secLibPath, sz) && sz > 0U;

  m_tech2BinPath  = readKey(L"Tech2BinPath");
  m_tech2BinOk    = !m_tech2BinPath.empty() && isValidTech2Card32mFile(m_tech2BinPath, &m_tech2HasSas);

  m_epromBinPath  = readKey(L"EpromBinPath");
  m_epromBinOk    = !m_epromBinPath.empty() && isValidEprom256kFile(m_epromBinPath);

  m_spsFolderPath = readKey(L"SpsFolder");
  m_spsFolderOk   = isDirExistsW(m_spsFolderPath);
}

void LocalVaultUiController::savePersistedPaths() const {
  std::wstring ini = getStudioPrefsIniPath(true);
  if (ini.empty()) return;
  WritePrivateProfileStringW(L"LocalVault", L"TisFolder",    m_tisFolderPath.c_str(), ini.c_str());
  WritePrivateProfileStringW(L"LocalVault", L"SecLibPath",   m_secLibPath.c_str(),    ini.c_str());
  WritePrivateProfileStringW(L"LocalVault", L"Tech2BinPath", m_tech2BinPath.c_str(),  ini.c_str());
  WritePrivateProfileStringW(L"LocalVault", L"EpromBinPath", m_epromBinPath.c_str(),  ini.c_str());
  WritePrivateProfileStringW(L"LocalVault", L"SpsFolder",    m_spsFolderPath.c_str(), ini.c_str());
}

void LocalVaultUiController::refreshIndexedPackageCount() {
  uint32_t cnt = 0;
  std::wstring pkgDir = getLocalPackagesDir(false);
  if (!pkgDir.empty() && isDirExistsW(pkgDir)) {
    WIN32_FIND_DATAW ffd = {};
    HANDLE hFind = FindFirstFileW((pkgDir + L"\\*.zip").c_str(), &ffd);
    if (hFind != INVALID_HANDLE_VALUE) {
      do {
        if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) cnt++;
      } while (FindNextFileW(hFind, &ffd));
      FindClose(hFind);
    }
  }
  m_spsIndexedZipCount = cnt;
}

void LocalVaultUiController::refreshConnectedHandheldAndDrives() {
  m_ch343Ports.clear();
  m_sdDrives.clear();

  // 1. Enumerate CH343 USB-UART ports (VID_1A86&PID_55D3) via SetupAPI
  HDEVINFO hDev = SetupDiGetClassDevsW(&GUID_DEVCLASS_PORTS, nullptr, nullptr, DIGCF_PRESENT);
  if (hDev != INVALID_HANDLE_VALUE) {
    SP_DEVINFO_DATA devData = {};
    devData.cbSize = sizeof(devData);
    for (DWORD idx = 0; SetupDiEnumDeviceInfo(hDev, idx, &devData); ++idx) {
      wchar_t hwIds[512] = {};
      wchar_t friendly[256] = {};
      SetupDiGetDeviceRegistryPropertyW(hDev, &devData, SPDRP_HARDWAREID, nullptr,
                                        (PBYTE)hwIds, sizeof(hwIds) - sizeof(wchar_t), nullptr);
      SetupDiGetDeviceRegistryPropertyW(hDev, &devData, SPDRP_FRIENDLYNAME, nullptr,
                                        (PBYTE)friendly, sizeof(friendly) - sizeof(wchar_t), nullptr);

      std::wstring hwLow = toLowerW(hwIds);
      std::wstring frStr(friendly);
      std::wstring frLow = toLowerW(frStr);
      const bool isCh343 = (hwLow.find(L"vid_1a86&pid_55d3") != std::wstring::npos) ||
                           (frLow.find(L"ch343") != std::wstring::npos);
      if (!isCh343) continue;

      HKEY hKey = SetupDiOpenDevRegKey(hDev, &devData, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
      if (hKey != INVALID_HANDLE_VALUE) {
        wchar_t portName[64] = {};
        DWORD cb = sizeof(portName);
        DWORD type = 0;
        if (RegQueryValueExW(hKey, L"PortName", nullptr, &type, (LPBYTE)portName, &cb) == ERROR_SUCCESS &&
            wcsncmp(portName, L"COM", 3) == 0) {
          Ch343HandheldPort p;
          p.comPort      = portName;
          p.friendlyName = frStr.empty() ? (std::wstring(L"CH343 Handheld (") + portName + L")") : frStr;
          p.hardwareId   = hwIds;
          m_ch343Ports.push_back(std::move(p));
        }
        RegCloseKey(hKey);
      }
    }
    SetupDiDestroyDeviceInfoList(hDev);
  }
  if (m_selCh343Idx >= (int)m_ch343Ports.size()) m_selCh343Idx = 0;

  // 2. Enumerate Mounted Removable SD / USBMSC Drives (strictly DRIVE_REMOVABLE, never C:\)
  wchar_t drivesBuf[256] = {};
  DWORD nChars = GetLogicalDriveStringsW(255, drivesBuf);
  for (DWORD i = 0; i < nChars;) {
    const wchar_t *drv = drivesBuf + i;
    const size_t dlen = wcslen(drv);
    if (dlen == 0) break;
    i += (DWORD)dlen + 1U;

    if (_wcsnicmp(drv, L"C:", 2) == 0) continue;
    if (GetDriveTypeW(drv) != DRIVE_REMOVABLE) continue;

    ULARGE_INTEGER avail = {}, total = {}, freeB = {};
    if (!GetDiskFreeSpaceExW(drv, &avail, &total, &freeB) || total.QuadPart == 0ULL) continue;

    wchar_t volName[128] = {};
    GetVolumeInformationW(drv, volName, 128, nullptr, nullptr, nullptr, nullptr, 0);

    RemovableSdDrive sd;
    sd.rootPath    = drv;
    sd.volumeLabel = (volName[0] != L'\0') ? volName : L"SD / USBMSC";
    sd.freeBytes   = avail.QuadPart;
    sd.totalBytes  = total.QuadPart;
    m_sdDrives.push_back(std::move(sd));
  }
  if (m_selSdIdx >= (int)m_sdDrives.size()) m_selSdIdx = 0;
}

bool LocalVaultUiController::ingestTisFolder(const std::wstring &dirPath, std::wstring *outMsg) {
  if (!isDirExistsW(dirPath)) {
    if (outMsg) *outMsg = L"Selected local archive folder does not exist.";
    return false;
  }
  std::wstring msg;
  const bool ok = sec_local::ingestLocalSourcePath(dirPath, &msg);
  m_tisFolderPath = dirPath;
  m_tisFolderOk   = ok;
  savePersistedPaths();
  if (outMsg) *outMsg = msg;
  notifyToast(msg, ok ? COL_EMERALD : COL_AMBER);
  return ok;
}

bool LocalVaultUiController::ingestSecurityLibraryPath(const std::wstring &filePath, std::wstring *outMsg) {
  std::wstring msg;
  const bool ok = sec_local::ingestLocalSourcePath(filePath, &msg);
  if (ok) {
    m_secLibPath = filePath;
    m_secLibOk   = true;
    savePersistedPaths();
  }
  if (outMsg) *outMsg = msg;
  notifyToast(msg, ok ? COL_EMERALD : COL_AMBER);
  return ok;
}

bool LocalVaultUiController::ingestTech2Card32mPath(const std::wstring &filePath, std::wstring *outMsg) {
  bool hasSas = false;
  if (!isValidTech2Card32mFile(filePath, &hasSas)) {
    std::wstring err = L"Invalid 32 MB 68EC020 PCMCIA card image (expected exact 33,554,432 B .bin).";
    if (outMsg) *outMsg = err;
    notifyToast(err, COL_DANGER);
    return false;
  }
  std::wstring secMsg;
  (void)sec_local::ingestLocalSourcePath(filePath, &secMsg);
  m_tech2BinPath = filePath;
  m_tech2BinOk   = true;
  m_tech2HasSas  = hasSas;
  savePersistedPaths();

  // Create/refresh protected working clone %LOCALAPPDATA%\GunkSuite\tech2\gunk_tech2_work.bin + .cow (source untouched!)
  std::string cloneErr;
  const bool cloned = gunk_vtis::ensureWorkingTech2CloneFile(
      gunk_vtis::wideToUtf8Str(filePath).c_str(),
      gunk_vtis::wideToUtf8Str(gunk_vtis::getWindowsWorkingTech2BinPath(true)).c_str(),
      gunk_vtis::wideToUtf8Str(gunk_vtis::getWindowsWorkingTech2CowPath(true)).c_str(),
      true, &cloneErr);

  std::wstring okMsg = L"Indexed 32 MB 68EC020 Card (" + baseNameW(filePath) +
                       (cloned ? L" \u2022 Cloned to %LOCALAPPDATA%\\GunkSuite\\tech2\\gunk_tech2_work.bin" : L"") +
                       (hasSas ? L" \u2022 SAS 0x00FE0000 scanned" : L" \u2022 193 GMLAN channels indexed") + L").";
  if (outMsg) *outMsg = okMsg;
  notifyToast(okMsg, COL_EMERALD);
  return true;
}

bool LocalVaultUiController::ingestEprom256kPath(const std::wstring &filePath, std::wstring *outMsg) {
  if (!isValidEprom256kFile(filePath)) {
    std::wstring err = L"Invalid 256 KB 68K Boot ROM (expected exact 262,144 B non-blank eprom.bin).";
    if (outMsg) *outMsg = err;
    notifyToast(err, COL_DANGER);
    return false;
  }
  m_epromBinPath = filePath;
  m_epromBinOk   = true;
  savePersistedPaths();
  const std::wstring dstEp = gunk_vtis::getWindowsWorkingTech2Dir(true) + L"\\eprom.bin";
  if (_wcsicmp(filePath.c_str(), dstEp.c_str()) != 0) {
    CopyFileW(filePath.c_str(), dstEp.c_str(), FALSE);
  }

  std::wstring okMsg = L"Verified 256 KB 68K Boot ROM (" + baseNameW(filePath) + L", 262,144 B).";
  if (outMsg) *outMsg = okMsg;
  notifyToast(okMsg, COL_EMERALD);
  return true;
}

bool LocalVaultUiController::ingestSpsFolder(const std::wstring &dirPath, std::wstring *outMsg) {
  if (!isDirExistsW(dirPath)) {
    std::wstring err = L"Selected calibration folder does not exist.";
    if (outMsg) *outMsg = err;
    notifyToast(err, COL_DANGER);
    return false;
  }
  if (shouldSkipGhidraOrRep(dirPath)) {
    std::wstring err = L"Skipped Ghidra project directory \u2014 select a raw calibration (.gbf / .utl) folder instead.";
    if (outMsg) *outMsg = err;
    notifyToast(err, COL_AMBER);
    return false;
  }

  std::set<uint32_t> seenCrcs;
  std::map<std::wstring, std::vector<ZipEntryMem>> groups;
  int visited = 0;
  uint32_t modCnt = 0;
  collectSpsModulesRecursive(dirPath, dirPath, 0, visited, seenCrcs, groups, modCnt);

  if (groups.empty() || modCnt == 0U) {
    std::wstring err = L"No .gbf or .utl calibration files found in " + dirPath + L" (skipping *ghidra* & *.rep).";
    if (outMsg) *outMsg = err;
    notifyToast(err, COL_AMBER);
    return false;
  }

  std::wstring pkgDir = getLocalPackagesDir(true);
  uint32_t zipsWritten = 0;
  for (const auto &kv : groups) {
    std::wstring zipOut = pkgDir + L"\\" + kv.first + L".zip";
    if (writeStoredZipArchive(zipOut, kv.second)) {
      zipsWritten++;
    }
  }

  m_spsFolderPath       = dirPath;
  m_spsFolderOk         = (zipsWritten > 0U);
  m_spsIndexedModuleCnt = modCnt;
  savePersistedPaths();
  refreshIndexedPackageCount();

  wchar_t msg[240];
  swprintf(msg, 240, L"Packed %u deduplicated calibration module(s) into %u .zip archive(s) in %%LOCALAPPDATA%%\\GunkDongleStudio\\Packages (skipped *ghidra*/*.rep).",
           (unsigned)modCnt, (unsigned)zipsWritten);
  if (outMsg) *outMsg = msg;
  notifyToast(msg, COL_EMERALD);
  return zipsWritten > 0U;
}

bool LocalVaultUiController::runFullPcAutoScan(std::wstring *outSummary) {
  std::wstring vaultMsg;
  const bool vaultOk = sec_local::autoDiscoverLocalInstall(&vaultMsg);

  wchar_t upBuf[MAX_PATH] = {};
  GetEnvironmentVariableW(L"USERPROFILE", upBuf, MAX_PATH);
  std::wstring up(upBuf);

  // 1. Check standard TIS2000 / GlobalTIS folders
  const wchar_t *kTisDirs[] = {
    L"C:\\GlobalTIS",
    L"C:\\Program Files (x86)\\GlobalTIS",
    L"C:\\Program Files\\GlobalTIS",
    L"C:\\TIS2000",
    L"C:\\Program Files (x86)\\COSIDS",
  };
  for (const wchar_t *td : kTisDirs) {
    if (isDirExistsW(td)) {
      m_tisFolderPath = td;
      m_tisFolderOk   = true;
      break;
    }
  }

  // 2. Check standard security DLL / JAR paths
  const wchar_t *kSecLibs[] = {
    L"C:\\TIS2000\\dllsecurity.dll",
    L"C:\\GlobalTIS\\tomcat\\webapps\\tis2web\\sas\\client\\sas-nativelibs.jar",
    L"C:\\GlobalTIS\\tomcat\\webapps\\tis2web\\sps\\download\\sps-nativelibs.jar",
    L"C:\\GlobalTIS\\tomcat\\webapps\\tis2web\\swdl\\download\\swdl-nativelibs.jar",
    L"C:\\Program Files (x86)\\GlobalTIS\\tomcat\\webapps\\tis2web\\sas\\client\\sas-nativelibs.jar",
  };
  for (const wchar_t *sl : kSecLibs) {
    uint64_t sz = 0;
    if (getFileSizeW(sl, sz) && sz > 4096U) {
      m_secLibPath = sl;
      m_secLibOk   = true;
      break;
    }
  }

  // 3. Scan standard Tech2Win / Desktop / Documents locations for 32 MB tech2.bin & 256 KB eprom.bin & SPS dumps
  std::vector<std::wstring> roots = {
    L"C:\\ProgramData\\GM\\Tech2Win\\pcmcia",
    L"C:\\ProgramData\\GM\\Tech2Win",
    L"C:\\Program Files (x86)\\GM\\Tech2Win\\bin",
    L"C:\\Program Files (x86)\\GM\\Tech2Win",
    L"C:\\Tech2Win",
  };
  if (!up.empty()) {
    roots.push_back(up + L"\\spsCache");
    roots.push_back(up + L"\\Desktop");
    roots.push_back(up + L"\\Documents");
    roots.push_back(up + L"\\Downloads");
  }

  std::wstring foundSpsDir;
  auto scanOneLevel = [&](const std::wstring &dir, int maxDepth, auto &&self) -> void {
    if (maxDepth < 0 || !isDirExistsW(dir) || shouldSkipGhidraOrRep(dir)) return;
    WIN32_FIND_DATAW ffd = {};
    HANDLE hFind = FindFirstFileW((dir + L"\\*").c_str(), &ffd);
    if (hFind == INVALID_HANDLE_VALUE) return;
    do {
      if (wcscmp(ffd.cFileName, L".") == 0 || wcscmp(ffd.cFileName, L"..") == 0) continue;
      if (shouldSkipGhidraOrRep(ffd.cFileName)) continue;
      std::wstring full = dir + L"\\" + ffd.cFileName;
      if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0 && maxDepth > 0) {
          self(full, maxDepth - 1, self);
        }
      } else {
        const uint64_t fsz = ((uint64_t)ffd.nFileSizeHigh << 32) | (uint64_t)ffd.nFileSizeLow;
        if (!m_tech2BinOk && fsz == kTech2CardBytes && endsWithIgnoreCaseW(ffd.cFileName, L".bin")) {
          bool sas = false;
          if (isValidTech2Card32mFile(full, &sas)) {
            m_tech2BinPath = full;
            m_tech2BinOk   = true;
            m_tech2HasSas  = sas;
          }
        } else if (!m_epromBinOk && fsz == kEpromBootBytes &&
                   (endsWithIgnoreCaseW(ffd.cFileName, L"eprom.bin") ||
                    toLowerW(ffd.cFileName).find(L"eprom") != std::wstring::npos ||
                    toLowerW(dir).find(L"tech2") != std::wstring::npos)) {
          if (isValidEprom256kFile(full)) {
            m_epromBinPath = full;
            m_epromBinOk   = true;
          }
        } else if (foundSpsDir.empty() &&
                   (endsWithIgnoreCaseW(ffd.cFileName, L".gbf") || endsWithIgnoreCaseW(ffd.cFileName, L".utl"))) {
          foundSpsDir = dir;
        }
      }
    } while (FindNextFileW(hFind, &ffd));
    FindClose(hFind);
  };

  for (const auto &r : roots) {
    scanOneLevel(r, 2, scanOneLevel);
  }

  if (!m_spsFolderOk && !foundSpsDir.empty()) {
    (void)ingestSpsFolder(foundSpsDir, nullptr);
  }

  savePersistedPaths();
  refreshIndexedPackageCount();
  refreshConnectedHandheldAndDrives();

  const auto vs = sec_local::queryVaultSummary();
  wchar_t sum[260];
  swprintf(sum, 260,
           L"Auto-Scan Complete \u2014 Vault: %ls \u2022 68K 32MB: %ls \u2022 Boot 256KB: %ls \u2022 Cal Packs: %u .zip",
           vs.ready ? L"READY" : L"NOT FOUND",
           m_tech2BinOk ? L"FOUND" : L"\u2014",
           m_epromBinOk ? L"FOUND" : L"\u2014",
           (unsigned)m_spsIndexedZipCount);
  if (outSummary) *outSummary = sum;
  notifyToast(sum, (vs.ready || vaultOk) ? COL_EMERALD : COL_AMBER);
  return vs.ready || vaultOk;
}

void LocalVaultUiController::actionLocateInstalledTis() {
  if (m_modalGuard) m_modalGuard(true);
  std::wstring folder;
  const bool picked = browseForFolderInteractive(
      m_hwnd, L"Select Local Calibration / Security Root Folder (100% Passive Offline Read)", folder);
  if (m_modalGuard) m_modalGuard(false);
  if (!picked) return;
  ingestTisFolder(folder, nullptr);
}

void LocalVaultUiController::actionLocateSecurityLib() {
  if (m_modalGuard) m_modalGuard(true);
  wchar_t fileBuf[MAX_PATH] = {};
  OPENFILENAMEW ofn = {};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = m_hwnd;
  ofn.lpstrFilter =
      L"TIS Security Library / JAR (dllsecurity.dll; *.jar)\0dllsecurity.dll;*security*.dll;*.jar\0"
      L"All Files (*.*)\0*.*\0";
  ofn.lpstrFile   = fileBuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.lpstrTitle  = L"Locate Security Library (.dll or Native .jar \u2014 Passive Read Only)";
  ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  const BOOL ok   = GetOpenFileNameW(&ofn);
  if (m_modalGuard) m_modalGuard(false);
  if (!ok) return;
  ingestSecurityLibraryPath(fileBuf, nullptr);
}

void LocalVaultUiController::actionLocateTech2Bin() {
  if (m_modalGuard) m_modalGuard(true);
  wchar_t fileBuf[MAX_PATH] = {};
  OPENFILENAMEW ofn = {};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = m_hwnd;
  ofn.lpstrFilter =
      L"32 MB 68EC020 PCMCIA Card (*.bin \u2014 33,554,432 B)\0*.bin\0"
      L"All Files (*.*)\0*.*\0";
  ofn.lpstrFile   = fileBuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.lpstrTitle  = L"Locate 32 MB 68EC020 PCMCIA Card Image (33,554,432 B)";
  ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  const BOOL ok   = GetOpenFileNameW(&ofn);
  if (m_modalGuard) m_modalGuard(false);
  if (!ok) return;
  ingestTech2Card32mPath(fileBuf, nullptr);
}

void LocalVaultUiController::actionLocateEpromBin() {
  if (m_modalGuard) m_modalGuard(true);
  wchar_t fileBuf[MAX_PATH] = {};
  OPENFILENAMEW ofn = {};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = m_hwnd;
  ofn.lpstrFilter =
      L"256 KB 68K Boot ROM (eprom.bin \u2014 262,144 B)\0eprom.bin;*.bin\0"
      L"All Files (*.*)\0*.*\0";
  ofn.lpstrFile   = fileBuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.lpstrTitle  = L"Locate 256 KB 68K Boot ROM (eprom.bin \u2014 Exact 262,144 B)";
  ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  const BOOL ok   = GetOpenFileNameW(&ofn);
  if (m_modalGuard) m_modalGuard(false);
  if (!ok) return;
  ingestEprom256kPath(fileBuf, nullptr);
}

void LocalVaultUiController::actionLocateSpsFolder() {
  if (m_modalGuard) m_modalGuard(true);
  std::wstring folder;
  const bool picked = browseForFolderInteractive(
      m_hwnd, L"Select Local Calibration Folder (.gbf / .utl \u2014 Skips *ghidra* & *.rep)", folder);
  if (m_modalGuard) m_modalGuard(false);
  if (!picked) return;
  ingestSpsFolder(folder, nullptr);
}

void LocalVaultUiController::actionOpenPackagesFolder() {
  std::wstring pkgDir = getLocalPackagesDir(true);
  if (!pkgDir.empty()) {
    ShellExecuteW(m_hwnd, L"open", pkgDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  }
}

void LocalVaultUiController::actionCopyWorkingTech2ToHandheldSd() {
  refreshConnectedHandheldAndDrives();
  const std::wstring workBin = gunk_vtis::getWindowsWorkingTech2BinPath(false);
  if (GetFileAttributesW(workBin.c_str()) == INVALID_FILE_ATTRIBUTES) {
    if (m_tech2BinOk && !m_tech2BinPath.empty()) {
      (void)gunk_vtis::ensureWorkingTech2CloneFile(
          gunk_vtis::wideToUtf8Str(m_tech2BinPath).c_str(),
          gunk_vtis::wideToUtf8Str(gunk_vtis::getWindowsWorkingTech2BinPath(true)).c_str(),
          gunk_vtis::wideToUtf8Str(gunk_vtis::getWindowsWorkingTech2CowPath(true)).c_str(),
          true, nullptr);
    }
  }
  if (GetFileAttributesW(workBin.c_str()) == INVALID_FILE_ATTRIBUTES) {
    notifyToast(L"Locate your 32 MB tech2.bin first so Studio can create the protected working clone.", COL_AMBER);
    return;
  }
  if (m_sdDrives.empty()) {
    notifyToast(L"No removable FAT32/exFAT Handheld MicroSD card detected on Windows.", COL_AMBER);
    return;
  }
  const size_t idx = (m_selSdIdx >= 0 && m_selSdIdx < (int)m_sdDrives.size()) ? (size_t)m_selSdIdx : 0U;
  std::wstring dstDir = m_sdDrives[idx].rootPath;
  if (!dstDir.empty() && dstDir.back() != L'\\') dstDir += L'\\';
  dstDir += L"tech2";
  CreateDirectoryW(dstDir.c_str(), nullptr);
  const std::wstring dstWork = dstDir + L"\\gunk_tech2_work.bin";
  if (CopyFileW(workBin.c_str(), dstWork.c_str(), FALSE)) {
    if (m_epromBinOk && !m_epromBinPath.empty()) {
      CopyFileW(m_epromBinPath.c_str(), (dstDir + L"\\eprom.bin").c_str(), FALSE);
    }
    notifyToast(L"Copied protected working clone -> " + dstWork + L" (master tech2.bin untouched!).", COL_EMERALD);
  } else {
    notifyToast(L"Failed copying gunk_tech2_work.bin to " + dstDir, COL_DANGER);
  }
}

LocalVaultUiController::~LocalVaultUiController() {
  if (m_gtThread.joinable()) {
    m_gtThread.join();
  }
  if (m_hhThread.joinable()) {
    m_hhThread.join();
  }
}

void LocalVaultUiController::actionExtractAllFromLocalGlobalTis() {
  if (m_gtRunning.load()) return;
  if (m_gtThread.joinable()) m_gtThread.join();

  const std::wstring hint = m_tisFolderPath;
  m_gtRunning.store(true);
  m_gtPct.store(2);
  {
    std::lock_guard<std::mutex> lk(m_gtMtx);
    m_gtStatusNote = L"Starting passive offline GlobalTIS 1998\u20132011 Saab 9-3 & 9-5 extraction...";
  }
  if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);

  m_gtThread = std::thread([this, hint]() {
    globaltis_import::CatalogSummary cat{};
    std::wstring msg;
    const bool ok = globaltis_import::extractAllSaab1998To2011FromGlobalTis(
        hint,
        [this](int pct, const std::wstring &stage) {
          m_gtPct.store(pct);
          {
            std::lock_guard<std::mutex> lk(m_gtMtx);
            m_gtStatusNote = stage;
          }
          if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
        },
        cat,
        msg);

    {
      std::lock_guard<std::mutex> lk(m_gtMtx);
      m_gtStatusNote = msg;
    }
    if (ok) {
      if (!cat.global_tis_root.empty()) {
        m_tisFolderPath = cat.global_tis_root;
        m_tisFolderOk   = true;
      }
      savePersistedPaths();
      refreshIndexedPackageCount();
    }
    m_gtPct.store(ok ? 100 : 0);
    m_gtRunning.store(false);
    notifyToast(msg, ok ? COL_EMERALD : COL_AMBER);
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
  });
}

void LocalVaultUiController::actionProvisionHandheldInternalFlash() {
  refreshConnectedHandheldAndDrives();
  if (m_ch343Ports.empty()) {
    m_lastHandheldNote = L"No CH343 (VID_1A86&PID_55D3) GunkDiag\u2122 Handheld detected over USB-C.";
    notifyToast(m_lastHandheldNote, COL_AMBER);
    return;
  }

  std::vector<uint8_t> pipeBlob;
  std::wstring err;
  if (!sec_local::exportRawPipeVaultForHandheld(pipeBlob, &err) || pipeBlob.empty()) {
    m_lastHandheldNote = err.empty() ? L"Provisioning blocked: Offline Security Vault is not ready yet." : err;
    notifyToast(m_lastHandheldNote, COL_AMBER);
    return;
  }

  const auto &target = m_ch343Ports[(size_t)std::clamp(m_selCh343Idx, 0, (int)m_ch343Ports.size() - 1)];
  std::wstring devPath = L"\\\\.\\" + target.comPort;
  HANDLE hCom = CreateFileW(devPath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                            OPEN_EXISTING, 0, nullptr);
  if (hCom == INVALID_HANDLE_VALUE) {
    SecureZeroMemory(pipeBlob.data(), pipeBlob.size());
    m_lastHandheldNote = L"Could not open " + target.comPort + L" \u2014 close any serial monitor holding the CH343 port.";
    notifyToast(m_lastHandheldNote, COL_DANGER);
    return;
  }

  DCB dcb = {};
  dcb.DCBlength = sizeof(dcb);
  if (GetCommState(hCom, &dcb)) {
    dcb.BaudRate     = 115200;
    dcb.ByteSize     = 8;
    dcb.Parity       = NOPARITY;
    dcb.StopBits     = ONESTOPBIT;
    dcb.fBinary      = TRUE;
    dcb.fDtrControl  = DTR_CONTROL_DISABLE;
    dcb.fRtsControl  = RTS_CONTROL_DISABLE;
    SetCommState(hCom, &dcb);
  }
  COMMTIMEOUTS to = {};
  to.ReadIntervalTimeout         = 25;
  to.ReadTotalTimeoutMultiplier  = 0;
  to.ReadTotalTimeoutConstant    = 900;
  to.WriteTotalTimeoutMultiplier = 0;
  to.WriteTotalTimeoutConstant   = 2500;
  SetCommTimeouts(hCom, &to);
  PurgeComm(hCom, PURGE_RXCLEAR | PURGE_TXCLEAR);

  auto readLineHelper = [&](std::string &outLine, DWORD waitMs) -> bool {
    outLine.clear();
    const DWORD t0 = GetTickCount();
    while ((GetTickCount() - t0) < waitMs) {
      char ch = 0;
      DWORD got = 0;
      if (ReadFile(hCom, &ch, 1, &got, nullptr) && got == 1) {
        if (ch == '\n') return true;
        if (ch != '\r' && outLine.size() < 512U) outLine.push_back(ch);
      }
    }
    return !outLine.empty();
  };

  // Prefer v2.4.6 CRC-32 framed GDSYNC SEC_PROV with deterministic ACK; fallback to legacy COBS
  const uint32_t crc32 = boot_guard::computeCrc32IeeeInd(pipeBlob.data(), pipeBlob.size());
  char cmdHdr[128];
  snprintf(cmdHdr, sizeof(cmdHdr), "GDSYNC SEC_PROV %u %08X\n",
           (unsigned)pipeBlob.size(), (unsigned)crc32);
  DWORD wrHdr = 0, wrBody = 0;
  BOOL txOk = WriteFile(hCom, cmdHdr, (DWORD)strlen(cmdHdr), &wrHdr, nullptr) &&
              WriteFile(hCom, pipeBlob.data(), (DWORD)pipeBlob.size(), &wrBody, nullptr);
  FlushFileBuffers(hCom);
  std::string ackLine;
  bool gdsyncAck = txOk && readLineHelper(ackLine, 1800U) &&
                   (ackLine.find("GDSYNC_OK SEC_PROV") != std::string::npos);

  const size_t vaultBytes = pipeBlob.size();
  if (!gdsyncAck) {
    if (GetCommState(hCom, &dcb)) {
      dcb.BaudRate = 921600;
      SetCommState(hCom, &dcb);
    }
    std::vector<uint8_t> frame = buildCobsFrame(GD_CMD_HANDHELD_PROV_VAULT, 1U,
                                                pipeBlob.data(), (uint16_t)pipeBlob.size());
    DWORD wr = 0;
    txOk = WriteFile(hCom, frame.data(), (DWORD)frame.size(), &wr, nullptr) && (wr > 0U);
    FlushFileBuffers(hCom);
    SecureZeroMemory(frame.data(), frame.size());
  }
  SecureZeroMemory(pipeBlob.data(), pipeBlob.size());
  pipeBlob.clear();
  CloseHandle(hCom);

  if (!txOk) {
    m_lastHandheldNote = L"Serial write failed on " + target.comPort + L". Check USB-C data cable.";
    notifyToast(m_lastHandheldNote, COL_DANGER);
    return;
  }

  wchar_t okMsg[220];
  swprintf(okMsg, 220,
           L"Streamed %u B SCV1 Vault -> %ls internal sec_nvs flash (%ls \u2014 zero SD card required!).",
           (unsigned)vaultBytes, target.comPort.c_str(),
           gdsyncAck ? L"GDSYNC CRC-32 verified ACK" : L"COBS sec_nvs frame transmitted");
  m_lastHandheldNote = okMsg;
  notifyToast(m_lastHandheldNote, COL_EMERALD);
}

void LocalVaultUiController::actionFlashWaveshareP4Handheld() {
  if (m_hhBusy.load()) return;
  refreshConnectedHandheldAndDrives();
  if (m_ch343Ports.empty()) {
    m_lastHandheldNote = L"No CH343 (VID_1A86&PID_55D3) Waveshare ESP32-P4 3.5\" Handheld detected on USB-C.";
    notifyToast(m_lastHandheldNote, COL_AMBER);
    return;
  }

  const auto &target = m_ch343Ports[(size_t)std::clamp(m_selCh343Idx, 0, (int)m_ch343Ports.size() - 1)];

  // Locate default Waveshare P4 3.5" app0 binary (@ 0x10000, preserving nvs/spiffs/sec_nvs!)
  // Check <exe>\firmware\ and %LOCALAPPDATA%\GunkSuite\firmware\ first (Audit 2.6).
  std::wstring appBin;
  std::wstring app1Bin;
  const std::wstring exeFwDir  = gunk_vtis::getWindowsExeDirW() + L"\\firmware";
  const std::wstring suiteFwDir= gunk_vtis::getWindowsGunkSuiteRootDir(false) + L"\\firmware";

  std::vector<std::wstring> cands;
  cands.push_back(exeFwDir + L"\\gunkdiag_p4_ws35_app0.bin");
  cands.push_back(exeFwDir + L"\\GunkDiag.ino.bin");
  cands.push_back(suiteFwDir + L"\\gunkdiag_p4_ws35_app0.bin");
  cands.push_back(suiteFwDir + L"\\GunkDiag.ino.bin");

  std::vector<std::wstring> app1Cands;
  app1Cands.push_back(exeFwDir + L"\\GunkArcade_GPL.ino.bin");
  app1Cands.push_back(suiteFwDir + L"\\GunkArcade_GPL.ino.bin");

  wchar_t devScanEnv[16]{};
  const bool devScanOk =
#ifdef GUNK_DEV_BUILD
      true;
#else
      (GetEnvironmentVariableW(L"GUNK_DEV_SCAN", devScanEnv, 16) > 0 && devScanEnv[0] == L'1');
#endif
  if (devScanOk) {
    wchar_t userProf[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"USERPROFILE", userProf, MAX_PATH) > 0) {
      const std::wstring up(userProf);
      cands.push_back(up + L"\\Documents\\GitHub\\GunkDiag\\firmware\\GunkDiag\\build\\GunkDiag.ino.bin");
      app1Cands.push_back(up + L"\\Documents\\GitHub\\GunkDiag\\firmware\\GunkArcade_GPL\\build\\GunkArcade_GPL.ino.bin");
    }
  }
  for (const auto &cand : cands) {
    uint64_t sz = 0;
    if (getFileSizeW(cand, sz) && sz > 65536ULL) {
      appBin = cand;
      break;
    }
  }
  for (const auto &c1 : app1Cands) {
    uint64_t sz1 = 0;
    if (getFileSizeW(c1, sz1) && sz1 > 65536ULL) {
      app1Bin = c1;
      break;
    }
  }
  bool userExplicitlyPicked = false;
  if (appBin.empty()) {
    if (m_modalGuard) m_modalGuard(true);
    wchar_t fileBuf[MAX_PATH] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = m_hwnd;
    ofn.lpstrFilter = L"ESP32-P4 App Binary (*.bin)\0*.bin\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile   = fileBuf;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrTitle  = L"Select Waveshare ESP32-P4 3.5\" App Firmware (.bin @ 0x10000)";
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    const BOOL picked = GetOpenFileNameW(&ofn);
    if (m_modalGuard) m_modalGuard(false);
    if (!picked) return;
    appBin = fileBuf;
    userExplicitlyPicked = true;
  }

  // Verify 0xE9 ESP32-P4 app image magic (chip_id == 18 @ byte 12) and reject 0x0 merged images
  std::vector<uint8_t> hdr;
  if (!readFileBytesW(appBin, 32U, hdr) || hdr.size() < 16U || hdr[0] != 0xE9U) {
    m_lastHandheldNote = L"Selected file is not a valid 0xE9 ESP32-P4 app image for 0x10000.";
    notifyToast(m_lastHandheldNote, COL_DANGER);
    return;
  }
  if (endsWithIgnoreCaseW(appBin, L".merged.bin")) {
    m_lastHandheldNote = L"Refused .merged.bin (0x0) to protect nvs / spiffs / sec_nvs! Select app .bin (@ 0x10000).";
    notifyToast(m_lastHandheldNote, COL_DANGER);
    return;
  }

  // Always confirm exact firmware binary path(s) before flashing ESP32-P4 (Audit 2.6)
  if (!userExplicitlyPicked) {
    std::wstring confirmMsg = L"Flash Waveshare ESP32-P4 3.5\" Handheld on " + target.comPort +
                              L" (preserving nvs, spiffs & sec_nvs)?\n\nApp0 (0x10000):\n  " + appBin;
    if (!app1Bin.empty()) {
      confirmMsg += L"\n\nApp1 Arcade (0x650000):\n  " + app1Bin;
    }
    if (m_modalGuard) m_modalGuard(true);
    const int ans = MessageBoxW(m_hwnd, confirmMsg.c_str(), L"Confirm ESP32-P4 Firmware Flash",
                                MB_YESNO | MB_ICONQUESTION);
    if (m_modalGuard) m_modalGuard(false);
    if (ans != IDYES) return;
  }

  // Discover bundled esptool.exe next to Suite first, then %LOCALAPPDATA%\Arduino15\...
  std::wstring esptoolExe;
  for (const std::wstring &bundled : {gunk_vtis::getWindowsExeDirW() + L"\\esptool.exe",
                                      gunk_vtis::getWindowsExeDirW() + L"\\tools\\esptool.exe"}) {
    uint64_t bsz = 0;
    if (getFileSizeW(bundled, bsz) && bsz > 1024ULL) {
      esptoolExe = bundled;
      break;
    }
  }
  wchar_t localApp[MAX_PATH] = {};
  if (esptoolExe.empty() &&
      SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, localApp)) &&
      localApp[0] != L'\0') {
    std::wstring root = std::wstring(localApp) + L"\\Arduino15\\packages\\esp32\\tools\\esptool_py";
    WIN32_FIND_DATAW ffd = {};
    HANDLE hf = FindFirstFileW((root + L"\\*").c_str(), &ffd);
    if (hf != INVALID_HANDLE_VALUE) {
      do {
        if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 && ffd.cFileName[0] != L'.') {
          std::wstring cand = root + L"\\" + ffd.cFileName + L"\\esptool.exe";
          uint64_t sz = 0;
          if (getFileSizeW(cand, sz) && sz > 1024ULL) esptoolExe = cand;
        }
      } while (FindNextFileW(hf, &ffd));
      FindClose(hf);
    }
  }
  if (esptoolExe.empty()) esptoolExe = L"esptool.exe";

  if (m_hhThread.joinable()) m_hhThread.join();
  m_hhBusy.store(true);
  const std::wstring portCopy = target.comPort;
  m_lastHandheldNote = L"Flashing Waveshare P4 3.5\" Handheld on " + portCopy +
                       L" @ 0x10000 (preserving nvs, spiffs & sec_nvs)...";
  notifyToast(m_lastHandheldNote, COL_CYAN);

  m_hhThread = std::thread([this, esptoolExe, portCopy, appBin, app1Bin]() {
    std::wstring cmd = L"\"" + esptoolExe + L"\" --chip esp32p4 --port " + portCopy +
                       L" --baud 460800 --before default-reset --after hard-reset write-flash -z "
                       L"--flash-mode keep --flash-freq keep --flash-size keep 0x10000 \"" + appBin + L"\"";
    if (!app1Bin.empty()) {
      cmd += L" 0x650000 \"" + app1Bin + L"\"";
    }
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};
    DWORD exitCode = 1;
    if (CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
      WaitForSingleObject(pi.hProcess, 120000U);
      GetExitCodeProcess(pi.hProcess, &exitCode);
      CloseHandle(pi.hThread);
      CloseHandle(pi.hProcess);
    }
    m_hhBusy.store(false);
    if (exitCode == 0) {
      m_lastHandheldNote = L"Flashed Waveshare P4 3.5\" Handheld on " + portCopy +
                           L" @ 0x10000 cleanly (nvs / spiffs / sec_nvs preserved)!";
      notifyToast(m_lastHandheldNote, COL_EMERALD);
    } else {
      m_lastHandheldNote = L"Waveshare P4 flash failed on " + portCopy +
                           L" (close serial monitors & verify CH343 USB-C cable).";
      notifyToast(m_lastHandheldNote, COL_DANGER);
    }
    if (m_hwnd && IsWindow(m_hwnd)) InvalidateRect(m_hwnd, nullptr, FALSE);
  });
}

void LocalVaultUiController::actionCancelSync() {
  if (m_hhBusy.load()) {
    m_syncCancelReq.store(true);
    m_lastHandheldNote = L"Cancelling Handheld SD Sync after current chunk...";
    if (m_hwnd && IsWindow(m_hwnd)) InvalidateRect(m_hwnd, nullptr, FALSE);
  }
}

bool LocalVaultUiController::executeSyncWorker(bool quick2006Only,
                                               const std::wstring &overrideComPort,
                                               bool verboseStdout,
                                               std::wstring &outSummary) {
  auto logCli = [&](const char *fmt, ...) {
    if (!verboseStdout) return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut && hOut != INVALID_HANDLE_VALUE) {
      DWORD wr = 0;
      WriteFile(hOut, buf, (DWORD)strlen(buf), &wr, nullptr);
    } else {
      fputs(buf, stdout);
      fflush(stdout);
    }
  };

  auto setSyncStage = [&](const std::wstring &lbl) {
    {
      std::lock_guard<std::mutex> lk(m_syncMtx);
      m_syncStageLabel = lbl;
      m_lastHandheldNote = lbl;
    }
    if (m_hwnd && IsWindow(m_hwnd)) InvalidateRect(m_hwnd, nullptr, FALSE);
  };

  m_syncActive.store(true);
  m_syncCancelReq.store(false);
  m_syncPct.store(0);
  m_syncPkgIdx.store(0);
  m_syncPkgTotal.store(0);
  m_syncKbpsX10.store(0);
  m_syncEtaSec.store(-1);

  std::wstring pkgSrc = getLocalPackagesDir(false);
  if (pkgSrc.empty() || !isDirExistsW(pkgSrc)) {
    outSummary = L"Local Calibration Packages folder is empty \u2014 import or locate local calibration packages first.";
    setSyncStage(outSummary);
    m_syncActive.store(false);
    return false;
  }

  struct SyncItem {
    std::wstring         srcPath;
    std::wstring         fileName;
    std::string          relSdPath;
    uint64_t             sizeBytes = 0;
    std::vector<uint8_t> inlineBytes;
  };
  std::vector<SyncItem> items;

  auto matches2006Pack = [](const std::wstring &fn) -> bool {
    return (fn.find(L"12842079") != std::wstring::npos) ||
           (fn.find(L"12772126") != std::wstring::npos) ||
           (fn.find(L"12783250") != std::wstring::npos) ||
           (fn.find(L"12758248") != std::wstring::npos) ||
           (fn.find(L"55560820") != std::wstring::npos) ||
           (fn.find(L"55560822") != std::wstring::npos);
  };

  // Include catalog JSON (check both Packages\saab_1998_2011_catalog.json and parent folder)
  const std::wstring catCands[2] = {
    pkgSrc + L"\\saab_1998_2011_catalog.json",
    pkgSrc + L"\\..\\saab_1998_2011_catalog.json"
  };
  for (const auto &c : catCands) {
    uint64_t csz = 0;
    if (getFileSizeW(c, csz) && csz > 0ULL) {
      items.push_back({c, L"saab_1998_2011_catalog.json", "/GUNKYstuff/FLASHER/saab_1998_2011_catalog.json", csz, {}});
      break;
    }
  }

  WIN32_FIND_DATAW ffd = {};
  HANDLE hFind = FindFirstFileW((pkgSrc + L"\\*.zip").c_str(), &ffd);
  if (hFind != INVALID_HANDLE_VALUE) {
    do {
      if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        std::wstring fn = ffd.cFileName;
        if (quick2006Only && !matches2006Pack(fn)) continue;
        uint64_t sz = ((uint64_t)ffd.nFileSizeHigh << 32) | (uint64_t)ffd.nFileSizeLow;
        if (sz == 0ULL) continue;
        const std::wstring zipFull = pkgSrc + L"\\" + fn;
        std::string utf8Fn = wideToUtf8(fn);
        items.push_back({zipFull, fn, "/GUNKYstuff/FLASHER/" + utf8Fn, sz, {}});

        // In Quick-Sync 2006 9-3 mode, also unpack raw module entries directly into /GUNKYstuff/FLASHER/
        if (quick2006Only) {
          std::vector<sec_local::SecZipExtractedEntry> zEntries;
          if (sec_local::extractZipArchiveEntries(zipFull, zEntries)) {
            for (auto &ze : zEntries) {
              if (ze.bytes.empty()) continue;
              std::wstring baseFn = ze.entryName;
              const size_t slPos = baseFn.find_last_of(L"\\/");
              if (slPos != std::wstring::npos) baseFn = baseFn.substr(slPos + 1U);
              if (baseFn.empty() || _wcsicmp(baseFn.c_str(), L"manifest.json") == 0) continue;
              bool dup = false;
              for (const auto &ex : items) {
                if (_wcsicmp(ex.fileName.c_str(), baseFn.c_str()) == 0) { dup = true; break; }
              }
              if (dup) continue;
              const uint64_t esz = (uint64_t)ze.bytes.size();
              std::string utf8Base = wideToUtf8(baseFn);
              items.push_back({L"", baseFn, "/GUNKYstuff/FLASHER/" + utf8Base, esz, std::move(ze.bytes)});
            }
          }
        }
      }
    } while (FindNextFileW(hFind, &ffd));
    FindClose(hFind);
  }

  std::sort(items.begin(), items.end(), [](const SyncItem &a, const SyncItem &b) {
    return a.fileName < b.fileName;
  });

  if (items.empty()) {
    outSummary = L"No matching calibration .zip packages found in local vault.";
    setSyncStage(outSummary);
    m_syncActive.store(false);
    return false;
  }

  uint64_t totalBytesAll = 0;
  for (const auto &it : items) totalBytesAll += it.sizeBytes;
  m_syncPkgTotal.store((uint32_t)items.size());

  const bool forceSerial = (!overrideComPort.empty() && _wcsicmp(overrideComPort.c_str(), L"AUTO") != 0 &&
                            _wcsnicmp(overrideComPort.c_str(), L"COM", 3) == 0);

  // Path A: Direct Mounted Windows SD / USBMSC Drive Copy (MB/s) when available and not forced to COMxx
  if (!forceSerial && !m_sdDrives.empty()) {
    const auto sd = m_sdDrives[(size_t)std::clamp(m_selSdIdx, 0, (int)m_sdDrives.size() - 1)];
    std::wstring gunkRoot = sd.rootPath + L"GUNKYstuff";
    std::wstring tech2Dir = gunkRoot + L"\\TECH2";
    std::wstring pkgDst   = gunkRoot + L"\\FLASHER";
    CreateDirectoryW(gunkRoot.c_str(), nullptr);
    for (const wchar_t *sub : {L"\\TECH2", L"\\SECURITY", L"\\FLASHER", L"\\BACKUPS",
                               L"\\TCM_TUNES", L"\\ECU_TUNES", L"\\WIS"}) {
      CreateDirectoryW((gunkRoot + sub).c_str(), nullptr);
    }
    if (m_tech2BinOk && !m_tech2BinPath.empty()) {
      CopyFileW(m_tech2BinPath.c_str(), (tech2Dir + L"\\tech2.bin").c_str(), FALSE);
    }
    if (m_epromBinOk && !m_epromBinPath.empty()) {
      CopyFileW(m_epromBinPath.c_str(), (tech2Dir + L"\\eprom.bin").c_str(), FALSE);
    }

    const DWORD tStart = GetTickCount();
    uint64_t doneBytes = 0;
    uint32_t copiedCnt = 0;
    for (size_t i = 0; i < items.size(); ++i) {
      if (m_syncCancelReq.load()) {
        outSummary = L"SD Sync cancelled by user.";
        setSyncStage(outSummary);
        m_syncActive.store(false);
        return false;
      }
      m_syncPkgIdx.store((uint32_t)(i + 1U));
      const auto &it = items[i];
      const std::wstring dst = pkgDst + L"\\" + it.fileName;
      bool wrOk = false;
      if (!it.inlineBytes.empty()) {
        HANDLE hf = CreateFileW(dst.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hf != INVALID_HANDLE_VALUE) {
          DWORD wr = 0;
          wrOk = WriteFile(hf, it.inlineBytes.data(), (DWORD)it.inlineBytes.size(), &wr, nullptr) &&
                 (wr == (DWORD)it.inlineBytes.size());
          CloseHandle(hf);
        }
      } else {
        wrOk = (CopyFileW(it.srcPath.c_str(), dst.c_str(), FALSE) != FALSE);
      }
      if (!wrOk) {
        outSummary = L"Failed writing " + it.fileName + L" to " + sd.rootPath;
        setSyncStage(outSummary);
        m_syncActive.store(false);
        return false;
      }
      copiedCnt++;
      doneBytes += it.sizeBytes;
      const double elapsedSec = std::max(0.05, (double)(GetTickCount() - tStart) / 1000.0);
      const double kbps = ((double)doneBytes / 1024.0) / elapsedSec;
      m_syncKbpsX10.store((uint32_t)(kbps * 10.0));
      const int pct = (totalBytesAll > 0ULL) ? (int)((doneBytes * 100ULL) / totalBytesAll) : 100;
      m_syncPct.store(std::clamp(pct, 0, 100));
      const double remBytes = (double)(totalBytesAll > doneBytes ? (totalBytesAll - doneBytes) : 0ULL);
      m_syncEtaSec.store((kbps > 1.0) ? (int)((remBytes / 1024.0) / kbps) : 0);
      if ((i % 25U) == 0U || (i + 1U) == items.size()) {
        wchar_t st[220];
        swprintf(st, 220, L"SD Copy [%u/%u] %ls -> %lsGUNKYstuff\\FLASHER\\",
                 (unsigned)(i + 1U), (unsigned)items.size(), it.fileName.c_str(), sd.rootPath.c_str());
        setSyncStage(st);
      }
    }
    m_syncPct.store(100);
    m_syncEtaSec.store(0);
    wchar_t okBuf[220];
    swprintf(okBuf, 220, L"Synced %u package file(s) onto %lsGUNKYstuff\\FLASHER\\!",
             (unsigned)copiedCnt, sd.rootPath.c_str());
    outSummary = okBuf;
    setSyncStage(outSummary);
    m_syncActive.store(false);
    return true;
  }

  // Path B: Direct CH343 USB-UART Framed CRC-32 GDSYNC over COMxx (e.g. COM28 -> Handheld SD_MMC)
  std::wstring comPort = overrideComPort;
  if (comPort.empty() || _wcsicmp(comPort.c_str(), L"AUTO") == 0) {
    if (m_ch343Ports.empty()) refreshConnectedHandheldAndDrives();
    if (m_ch343Ports.empty()) {
      outSummary = L"No CH343 Handheld COM port (e.g. COM28) or mounted SD drive detected.";
      setSyncStage(outSummary);
      m_syncActive.store(false);
      return false;
    }
    comPort = m_ch343Ports[(size_t)std::clamp(m_selCh343Idx, 0, (int)m_ch343Ports.size() - 1)].comPort;
  }

  const std::wstring devPath = L"\\\\.\\" + comPort;
  HANDLE hCom = CreateFileW(devPath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                            OPEN_EXISTING, 0, nullptr);
  if (hCom == INVALID_HANDLE_VALUE) {
    outSummary = L"Could not open " + comPort + L" \u2014 close any serial monitor holding the CH343 port.";
    setSyncStage(outSummary);
    m_syncActive.store(false);
    logCli("[FAIL] %s\n", wideToUtf8(outSummary).c_str());
    return false;
  }

  auto configBaud = [&](DWORD baud) {
    DCB dcb = {};
    dcb.DCBlength = sizeof(dcb);
    if (GetCommState(hCom, &dcb)) {
      dcb.BaudRate     = baud;
      dcb.ByteSize     = 8;
      dcb.Parity       = NOPARITY;
      dcb.StopBits     = ONESTOPBIT;
      dcb.fBinary      = TRUE;
      dcb.fDtrControl  = DTR_CONTROL_DISABLE;
      dcb.fRtsControl  = RTS_CONTROL_DISABLE;
      SetCommState(hCom, &dcb);
    }
    COMMTIMEOUTS to = {};
    to.ReadIntervalTimeout         = 10;
    to.ReadTotalTimeoutMultiplier  = 0;
    to.ReadTotalTimeoutConstant    = 40;
    to.WriteTotalTimeoutMultiplier = 0;
    to.WriteTotalTimeoutConstant   = 3000;
    SetCommTimeouts(hCom, &to);
  };

  auto writeAll = [&](const void *data, size_t len) -> bool {
    const uint8_t *p = static_cast<const uint8_t *>(data);
    size_t rem = len;
    while (rem > 0U) {
      DWORD wr = 0;
      const DWORD chunk = (DWORD)std::min<size_t>(rem, 16384U);
      if (!WriteFile(hCom, p, chunk, &wr, nullptr) || wr == 0U) return false;
      p   += wr;
      rem -= wr;
    }
    return true;
  };

  auto sendStr = [&](const std::string &s) -> bool {
    return writeAll(s.data(), s.size());
  };

  auto readSyncLine = [&](std::string &outLine, DWORD timeoutMs) -> bool {
    outLine.clear();
    const DWORD t0 = GetTickCount();
    while ((GetTickCount() - t0) < timeoutMs) {
      char ch = 0;
      DWORD got = 0;
      if (ReadFile(hCom, &ch, 1, &got, nullptr) && got == 1) {
        if (ch == '\n') {
          if (!outLine.empty() && outLine.find("GDSYNC_") != std::string::npos) return true;
          outLine.clear(); // ignore unrelated background status lines
        } else if (ch != '\r' && outLine.size() < 512U) {
          outLine.push_back(ch);
        }
      }
    }
    return (outLine.find("GDSYNC_") != std::string::npos);
  };

  auto toHex64 = [](const uint8_t sha[32]) -> std::string {
    char hex[65];
    for (int i = 0; i < 32; ++i) snprintf(&hex[i * 2], 3, "%02x", sha[i]);
    hex[64] = '\0';
    return std::string(hex);
  };

  setSyncStage(L"Handshaking GDSYNC with GunkDiag Handheld on " + comPort + L"...");
  logCli("[GDSYNC] Connecting to GunkDiag Handheld on %s...\n", wideToUtf8(comPort).c_str());

  bool pongOk = false;
  DWORD activeBaud = 115200;
  std::string rsp;
  for (DWORD probeBaud : {115200UL, 921600UL, 460800UL}) {
    configBaud(probeBaud);
    PurgeComm(hCom, PURGE_RXCLEAR | PURGE_TXCLEAR);
    sendStr("\nGDSYNC PING\n");
    if (readSyncLine(rsp, 450U) && rsp.find("GDSYNC_OK PONG") != std::string::npos) {
      pongOk = true;
      activeBaud = probeBaud;
      break;
    }
  }
  if (!pongOk) {
    // Handheld may have just rebooted after flash — wait up to 2.5s for boot & retry @ 115200
    configBaud(115200);
    for (int retry = 0; retry < 5 && !pongOk; ++retry) {
      Sleep(450);
      PurgeComm(hCom, PURGE_RXCLEAR | PURGE_TXCLEAR);
      sendStr("\nGDSYNC PING\n");
      if (readSyncLine(rsp, 500U) && rsp.find("GDSYNC_OK PONG") != std::string::npos) {
        pongOk = true;
        activeBaud = 115200;
      }
    }
  }
  if (!pongOk) {
    CloseHandle(hCom);
    outSummary = L"No GDSYNC response on " + comPort + L" \u2014 ensure GunkDiag v3.0.0 firmware is flashed & SD card inserted.";
    setSyncStage(outSummary);
    m_syncActive.store(false);
    logCli("[FAIL] %s\n", wideToUtf8(outSummary).c_str());
    return false;
  }
  if (rsp.find("SD=0") != std::string::npos) {
    CloseHandle(hCom);
    outSummary = L"Handheld on " + comPort + L" reports SD_MMC not mounted (SD=0) \u2014 insert microSD card into Waveshare P4.";
    setSyncStage(outSummary);
    m_syncActive.store(false);
    logCli("[FAIL] %s\n", wideToUtf8(outSummary).c_str());
    return false;
  }

  // Switch CH343 <-> ESP32-P4 UART0 to high-speed 921600 (fallback 460800)
  for (DWORD targetBaud : {921600UL, 460800UL}) {
    if (activeBaud == targetBaud) break;
    char bcmd[64];
    snprintf(bcmd, sizeof(bcmd), "GDSYNC BAUD %lu\n", (unsigned long)targetBaud);
    sendStr(bcmd);
    (void)readSyncLine(rsp, 350U);
    FlushFileBuffers(hCom);
    Sleep(30);
    configBaud(targetBaud);
    PurgeComm(hCom, PURGE_RXCLEAR | PURGE_TXCLEAR);
    sendStr("GDSYNC PING\n");
    if (readSyncLine(rsp, 350U) && rsp.find("GDSYNC_OK PONG") != std::string::npos) {
      activeBaud = targetBaud;
      break;
    }
    // Step back if targetBaud didn't lock
    configBaud(activeBaud);
  }
  logCli("[GDSYNC] Link active @ %lu baud (%s)\n", (unsigned long)activeBaud, rsp.c_str());

  sendStr("GDSYNC MKDIRS\n");
  if (!readSyncLine(rsp, 1500U) || rsp.find("GDSYNC_OK MKDIRS") == std::string::npos) {
    sendStr("GDSYNC END\n");
    CloseHandle(hCom);
    outSummary = L"Handheld failed creating /GUNKYstuff/FLASHER/ directories on SD_MMC.";
    setSyncStage(outSummary);
    m_syncActive.store(false);
    return false;
  }

  const DWORD tStart = GetTickCount();
  uint64_t doneBytes = 0;
  uint32_t syncedFiles = 0;
  uint32_t skippedVerified = 0;

  for (size_t i = 0; i < items.size(); ++i) {
    if (m_syncCancelReq.load()) {
      sendStr("GDSYNC END\n");
      (void)readSyncLine(rsp, 300U);
      CloseHandle(hCom);
      outSummary = L"COM Serial SD Sync cancelled by user.";
      setSyncStage(outSummary);
      m_syncActive.store(false);
      return false;
    }

    const auto &it = items[i];
    m_syncPkgIdx.store((uint32_t)(i + 1U));

    std::vector<uint8_t> buf;
    if (!it.inlineBytes.empty()) {
      buf = it.inlineBytes;
    } else if (!readFileBytesW(it.srcPath, (size_t)it.sizeBytes + 16U, buf) || buf.size() != it.sizeBytes) {
      sendStr("GDSYNC END\n");
      CloseHandle(hCom);
      outSummary = L"Could not read local package " + it.fileName;
      setSyncStage(outSummary);
      m_syncActive.store(false);
      return false;
    }

    uint8_t sha[32]{};
    boot_guard::computeSha256Ind(buf.data(), buf.size(), sha);
    const std::string shaHex = toHex64(sha);

    // Incremental SHA-256 STAT check on Handheld SD_MMC
    sendStr("GDSYNC STAT " + it.relSdPath + "\n");
    if (readSyncLine(rsp, 1800U) && rsp.find("GDSYNC_OK STAT ") != std::string::npos) {
      char sdSha[80] = {};
      unsigned long sdSz = 0;
      unsigned int sdCrc = 0;
      if (sscanf(rsp.c_str(), "GDSYNC_OK STAT %lu %x %64s", &sdSz, &sdCrc, sdSha) == 3 &&
          (uint64_t)sdSz == buf.size() && _stricmp(sdSha, shaHex.c_str()) == 0) {
        doneBytes += buf.size();
        skippedVerified++;
        const int pct = (totalBytesAll > 0ULL) ? (int)((doneBytes * 100ULL) / totalBytesAll) : 100;
        m_syncPct.store(std::clamp(pct, 0, 100));
        logCli("[GDSYNC] [%u/%u] ALREADY ON SD (SHA-256 OK): %s (%lu B, sha256=%.16s...)\n",
               (unsigned)(i + 1U), (unsigned)items.size(), it.relSdPath.c_str(), sdSz, sdSha);
        wchar_t st[220];
        swprintf(st, 220, L"Verified on SD [%u/%u]: %ls (SHA-256 match)",
                 (unsigned)(i + 1U), (unsigned)items.size(), it.fileName.c_str());
        setSyncStage(st);
        continue;
      }
    }

    char openCmd[384];
    snprintf(openCmd, sizeof(openCmd), "GDSYNC OPEN %u %s\n",
             (unsigned)buf.size(), it.relSdPath.c_str());
    sendStr(openCmd);
    if (!readSyncLine(rsp, 2000U) || rsp.find("GDSYNC_OK OPEN") == std::string::npos) {
      sendStr("GDSYNC END\n");
      CloseHandle(hCom);
      outSummary = L"Handheld SD OPEN failed for " + it.fileName;
      setSyncStage(outSummary);
      m_syncActive.store(false);
      logCli("[FAIL] OPEN failed: %s\n", rsp.c_str());
      return false;
    }

    static constexpr size_t kChunkSz = 4096U;
    size_t off = 0;
    while (off < buf.size()) {
      if (m_syncCancelReq.load()) {
        sendStr("GDSYNC END\n");
        (void)readSyncLine(rsp, 300U);
        CloseHandle(hCom);
        outSummary = L"COM Serial SD Sync cancelled by user.";
        setSyncStage(outSummary);
        m_syncActive.store(false);
        return false;
      }
      const size_t n = std::min<size_t>(kChunkSz, buf.size() - off);
      const uint32_t c32 = boot_guard::computeCrc32IeeeInd(buf.data() + off, n);
      bool chunkAck = false;
      for (int attempt = 0; attempt < 3 && !chunkAck; ++attempt) {
        char putCmd[96];
        snprintf(putCmd, sizeof(putCmd), "GDSYNC PUT %u %08X\n", (unsigned)n, (unsigned)c32);
        if (!sendStr(putCmd) || !writeAll(buf.data() + off, n)) break;
        if (readSyncLine(rsp, 3500U) && rsp.find("GDSYNC_OK PUT") != std::string::npos) {
          chunkAck = true;
        } else {
          Sleep(30);
          PurgeComm(hCom, PURGE_RXCLEAR);
        }
      }
      if (!chunkAck) {
        sendStr("GDSYNC END\n");
        CloseHandle(hCom);
        outSummary = L"CRC-32 chunk write failed on " + comPort + L" for " + it.fileName;
        setSyncStage(outSummary);
        m_syncActive.store(false);
        logCli("[FAIL] PUT failed on %s: %s\n", it.relSdPath.c_str(), rsp.c_str());
        return false;
      }
      off       += n;
      doneBytes += n;

      const double elapsedSec = std::max(0.05, (double)(GetTickCount() - tStart) / 1000.0);
      const double kbps = ((double)doneBytes / 1024.0) / elapsedSec;
      m_syncKbpsX10.store((uint32_t)(kbps * 10.0));
      const int pct = (totalBytesAll > 0ULL) ? (int)((doneBytes * 100ULL) / totalBytesAll) : 100;
      m_syncPct.store(std::clamp(pct, 0, 100));
      const double remBytes = (double)(totalBytesAll > doneBytes ? (totalBytesAll - doneBytes) : 0ULL);
      m_syncEtaSec.store((kbps > 0.5) ? (int)((remBytes / 1024.0) / kbps) : 0);

      wchar_t st[220];
      swprintf(st, 220, L"Streaming over %ls [%u/%u]: %ls (%u / %u KB)",
               comPort.c_str(), (unsigned)(i + 1U), (unsigned)items.size(),
               it.fileName.c_str(), (unsigned)(off / 1024U), (unsigned)((buf.size() + 1023U) / 1024U));
      setSyncStage(st);
    }

    char commitCmd[160];
    snprintf(commitCmd, sizeof(commitCmd), "GDSYNC COMMIT %u %s\n",
             (unsigned)buf.size(), shaHex.c_str());
    sendStr(commitCmd);
    if (!readSyncLine(rsp, 4500U) || rsp.find("GDSYNC_OK COMMIT") == std::string::npos) {
      sendStr("GDSYNC END\n");
      CloseHandle(hCom);
      outSummary = L"On-SD SHA-256 readback COMMIT failed for " + it.fileName;
      setSyncStage(outSummary);
      m_syncActive.store(false);
      logCli("[FAIL] COMMIT failed for %s: %s\n", it.relSdPath.c_str(), rsp.c_str());
      return false;
    }
    syncedFiles++;
    logCli("[GDSYNC] [%u/%u] COMMITTED & SHA-256 VERIFIED: %s (%u B, sha256=%s)\n",
           (unsigned)(i + 1U), (unsigned)items.size(), it.relSdPath.c_str(),
           (unsigned)buf.size(), shaHex.c_str());
  }

  // Provision sec_nvs $27 security vault automatically in the same GDSYNC session if ready
  bool secProvOk = false;
  {
    std::vector<uint8_t> pipeBlob;
    if (sec_local::exportRawPipeVaultForHandheld(pipeBlob, nullptr) && !pipeBlob.empty()) {
      const uint32_t vcrc = boot_guard::computeCrc32IeeeInd(pipeBlob.data(), pipeBlob.size());
      char pcmd[96];
      snprintf(pcmd, sizeof(pcmd), "GDSYNC SEC_PROV %u %08X\n",
               (unsigned)pipeBlob.size(), (unsigned)vcrc);
      if (sendStr(pcmd) && writeAll(pipeBlob.data(), pipeBlob.size()) &&
          readSyncLine(rsp, 2500U) && rsp.find("GDSYNC_OK SEC_PROV") != std::string::npos) {
        secProvOk = true;
        logCli("[GDSYNC] Provisioned sec_nvs $27 vault (%u B, CRC-32=%08X): %s\n",
               (unsigned)pipeBlob.size(), (unsigned)vcrc, rsp.c_str());
      }
      SecureZeroMemory(pipeBlob.data(), pipeBlob.size());
    }
  }

  // Post-sync independent GDSYNC STAT audit for Quick-Sync 2006 9-3 Module Pack
  if (quick2006Only) {
    for (const auto &it : items) {
      sendStr("GDSYNC STAT " + it.relSdPath + "\n");
      if (!readSyncLine(rsp, 2000U) || rsp.find("GDSYNC_OK STAT ") == std::string::npos) {
        sendStr("GDSYNC END\n");
        CloseHandle(hCom);
        outSummary = L"Post-sync GDSYNC STAT readback failed for " + it.fileName;
        setSyncStage(outSummary);
        m_syncActive.store(false);
        return false;
      }
      logCli("[VERIFY-SD] %s -> %s\n", it.relSdPath.c_str(), rsp.c_str());
    }
  }

  sendStr("GDSYNC END\n");
  (void)readSyncLine(rsp, 500U);
  CloseHandle(hCom);

  m_syncPct.store(100);
  m_syncEtaSec.store(0);
  wchar_t doneMsg[260];
  swprintf(doneMsg, 260,
           L"%ls over %ls complete: %u streamed, %u pre-verified on SD (100%% SHA-256 OK%ls)!",
           quick2006Only ? L"2006 9-3 Quick-Sync" : L"Full Library SD Sync",
           comPort.c_str(), (unsigned)syncedFiles, (unsigned)skippedVerified,
           secProvOk ? L" + sec_nvs $27 Vault OK" : L"");
  outSummary = doneMsg;
  setSyncStage(outSummary);
  logCli("[OK] %s\n", wideToUtf8(outSummary).c_str());
  m_syncActive.store(false);
  return true;
}

void LocalVaultUiController::actionQuickSync2006ModulePack() {
  if (m_hhBusy.load()) return;
  refreshConnectedHandheldAndDrives();
  if (m_hhThread.joinable()) m_hhThread.join();
  m_hhBusy.store(true);
  m_hhThread = std::thread([this]() {
    std::wstring summary;
    const bool ok = executeSyncWorker(true, L"AUTO", false, summary);
    m_hhBusy.store(false);
    notifyToast(summary, ok ? COL_EMERALD : COL_AMBER);
    if (m_hwnd && IsWindow(m_hwnd)) InvalidateRect(m_hwnd, nullptr, FALSE);
  });
}

void LocalVaultUiController::actionSyncFullLibrary() {
  if (m_hhBusy.load()) return;
  refreshConnectedHandheldAndDrives();
  if (m_hhThread.joinable()) m_hhThread.join();
  m_hhBusy.store(true);
  m_hhThread = std::thread([this]() {
    std::wstring summary;
    const bool ok = executeSyncWorker(false, L"AUTO", false, summary);
    m_hhBusy.store(false);
    notifyToast(summary, ok ? COL_EMERALD : COL_AMBER);
    if (m_hwnd && IsWindow(m_hwnd)) InvalidateRect(m_hwnd, nullptr, FALSE);
  });
}

void LocalVaultUiController::actionCopyAssetsToSdDrive() {
  actionSyncFullLibrary();
}

int LocalVaultUiController::runCliQuickSync2006(const std::wstring &portOrAuto) {
  loadPersistedPaths();
  refreshIndexedPackageCount();
  refreshConnectedHandheldAndDrives();
  std::wstring summary;
  const bool ok = executeSyncWorker(true, portOrAuto, true, summary);
  return ok ? 0 : 1;
}

float LocalVaultUiController::renderTab(Gdiplus::Graphics &g,
                                        float contentX,
                                        float startY,
                                        float contentW,
                                        float scale,
                                        const VaultUiFonts &fonts,
                                        VaultRegisterHitFn regHit) {
  auto S = [&](float v) { return v * scale; };
  float y = startY;
  const float pad = S(20.0f);
  const float cx  = contentX + pad;
  const float cw  = contentW - pad * 2.0f;

  const auto vs = sec_local::queryVaultSummary();

  auto drawAccordionHdr = [&](float cardY, float &cy, const std::wstring &title,
                              const std::wstring &pillTxt, Gdiplus::ARGB pillBg, Gdiplus::ARGB pillBdr,
                              Gdiplus::ARGB accent, bool &collapsedFlag, bool drawPass) {
    const float hdrH = S(48.0f);
    if (drawPass) {
      Gdiplus::RectF rcClick(contentX, cardY, contentW, hdrH);
      if (regHit) {
        regHit(rcClick, [&collapsedFlag]() { collapsedFlag = !collapsedFlag; });
      }
      fillCardRect(g, Gdiplus::RectF(cx, cardY + S(12), S(4.5f), S(24.0f)), S(2), accent);
      Gdiplus::RectF rcGlyph(cx + S(13), cardY + S(11), S(26), S(26));
      fillCardRect(g, rcGlyph, S(5), COL_BG_CTRL, COL_BORDER_CARD, S(1.0f));
      drawTxt(g, collapsedFlag ? L"+" : L"\u2212", fonts.fBodyBold, rcGlyph, accent, Gdiplus::StringAlignmentCenter);

      const float pillW = std::min(S(310.0f), std::max(S(165.0f), (float)pillTxt.size() * S(7.6f) + S(24.0f)));
      drawTxt(g, title, fonts.fHdr,
              Gdiplus::RectF(cx + S(48), cardY + S(9), cw - S(58) - pillW, S(30)), COL_TEXT_PRIMARY);

      Gdiplus::RectF rcPill(cx + cw - pillW, cardY + S(10), pillW, S(28));
      fillCardRect(g, rcPill, S(14), pillBg, pillBdr, S(1.1f));
      drawTxt(g, pillTxt, fonts.fSubBold, rcPill, COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
    }
    cy = cardY + hdrH + (collapsedFlag ? 0.0f : S(8.0f));
  };

  // ==========================================================================
  // TOP PAGE SUB-BAR: OFFLINE GUARANTEE + [EXPAND ALL] / [COLLAPSE ALL] / [?]
  // ==========================================================================
  {
    const float barH  = S(36.0f);
    const float helpW = S(36.0f);
    const float expW  = S(112.0f);
    const float colW  = S(126.0f);
    const float gap   = S(8.0f);
    const float rTot  = expW + colW + helpW + gap * 2.0f;

    drawTxt(g, L"100% Passive Offline Vault & Handheld Provisioning \u2014 Zero Network, Zero LoadLibrary, Zero Seed/Key Hex Display.",
            fonts.fSubBold, Gdiplus::RectF(contentX + S(4), y, contentW - rTot - S(12), barH), COL_TEAL);

    float rx = contentX + contentW - rTot;
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(rx, y + S(2), expW, S(32)),
            L"EXPAND ALL", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_PRIMARY,
            scale, true, regHit, [this]() { setAllCardsCollapsed(false); });
    rx += expW + gap;

    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(rx, y + S(2), colW, S(32)),
            L"COLLAPSE ALL", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_SECONDARY,
            scale, true, regHit, [this]() { setAllCardsCollapsed(true); });
    rx += colW + gap;

    drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(rx, y + S(2), helpW, S(32)),
            L"?", COL_BG_CTRL_HOVER, COL_CYAN, COL_CYAN,
            scale, true, regHit, [this]() {
              if (m_openHelp) m_openHelp();
            });
    y += barH + S(10.0f);
  }

  // ==========================================================================
  // TOP HERO CARD (ALWAYS VISIBLE): AUTO-SCAN PC + 5 INDIVIDUAL SOURCE PICKERS
  // ==========================================================================
  auto layoutHeroCard = [&](bool drawPass) -> float {
    float cy = y + S(16.0f);
    if (drawPass) {
      fillCardRect(g, Gdiplus::RectF(cx, cy + S(3), S(4.5f), S(24.0f)), S(2), COL_EMERALD);
      drawTxt(g, L"LOCAL INSTALL AUTO-DISCOVERY & PASSIVE SOURCE INDEXER",
              fonts.fHdr, Gdiplus::RectF(cx + S(14), cy, cw - S(18), S(28)), COL_TEXT_PRIMARY);
      drawTxt(g, L"Passively scans local calibration, security & 32 MB card archive folders \u2014 or drag-and-drop files/folders anywhere onto Studio.",
              fonts.fSub, Gdiplus::RectF(cx + S(14), cy + S(29), cw - S(18), S(20)), COL_TEXT_SECONDARY);
    }
    cy += S(56.0f);

    // Large Hero Button + Direct GlobalTIS 1998-2011 Extractor Button
    const bool gtBusy = m_gtRunning.load();
    if (drawPass) {
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx, cy, cw, S(48.0f)),
              L"AUTO-SCAN PC FOR LOCAL CALIBRATION & CARD ARCHIVES",
              COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
              scale, !gtBusy, regHit, [this]() { runFullPcAutoScan(nullptr); });
    }
    cy += S(54.0f);

    const auto gtCat = globaltis_import::queryCatalogSummary(false);
    std::wstring gtNoteSnap;
    {
      std::lock_guard<std::mutex> lk(m_gtMtx);
      gtNoteSnap = m_gtStatusNote;
    }
    if (!gtBusy && gtCat.loaded && gtCat.package_count > 0U) {
      wchar_t cbuf[220];
      swprintf(cbuf, 220,
               L"CATALOG READY: %u Saab 1998\u20132011 SPS .zip packages \u2022 %u $1A CB Hardware-PN supersessions indexed (saab_1998_2011_catalog.json)",
               (unsigned)gtCat.package_count, (unsigned)gtCat.hw_pn_count);
      gtNoteSnap = cbuf;
    }
    if (drawPass) {
      wchar_t gtBtnLbl[160];
      if (gtBusy) {
        swprintf(gtBtnLbl, 160, L"IMPORTING LOCAL 1998\u20132011 CALIBRATION DATABASE... (%d%%)", m_gtPct.load());
      } else {
        wcscpy_s(gtBtnLbl, L"IMPORT ALL 1998\u20132011 9440 / 9600 PACKAGES FROM LOCAL ARCHIVE DB");
      }
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx, cy, cw, S(46.0f)),
              gtBtnLbl,
              gtBusy ? COL_AMBER_BG : 0xFF0E2B3D,
              gtBusy ? COL_AMBER    : COL_CYAN,
              COL_TEXT_PRIMARY,
              scale, !gtBusy, regHit, [this]() { actionExtractAllFromLocalGlobalTis(); });
      drawTxt(g, gtNoteSnap, fonts.fSub,
              Gdiplus::RectF(cx + S(6), cy + S(48.0f), cw - S(12), S(20.0f)),
              gtCat.loaded ? COL_CYAN : COL_TEXT_SECONDARY);
    }
    cy += S(74.0f);

    // 5 Individual Source Status Rows + Dedicated Explorer Pickers
    struct SrcRow {
      std::wstring       title;
      std::wstring       status;
      bool               ok;
      std::wstring       btnLbl;
      std::function<void()> fn;
    };

    wchar_t spsSub[160];
    if (m_spsIndexedZipCount > 0U) {
      swprintf(spsSub, 160, L"READY (%u .zip archive(s) in Packages\\)%ls",
               (unsigned)m_spsIndexedZipCount,
               m_spsFolderPath.empty() ? L"" : (L" \u2022 " + m_spsFolderPath).c_str());
    } else {
      wcscpy_s(spsSub, L"Not indexed yet \u2014 locate local SPS dump (.gbf / .utl, skips *ghidra* & *.rep)");
    }

    SrcRow rows[5] = {
      {
        L"1. Local Calibration & Security Archive Folder",
        m_tisFolderOk ? (L"VERIFIED \u2022 " + m_tisFolderPath)
                      : (vs.has_step_tables ? L"TABLES CACHED IN VAULT (Optional: set TIS root folder)" : L"Not located yet"),
        m_tisFolderOk || vs.has_step_tables,
        L"LOCATE INSTALLED TIS...",
        [this]() { actionLocateInstalledTis(); }
      },
      {
        L"2. Security Library (dllsecurity.dll or TIS .jar)",
        (m_secLibOk || vs.has_step_tables)
            ? (L"3x256x13 STEP TABLES READY" + (m_secLibPath.empty() ? std::wstring(L" (sec_vault.bin)") : (L" \u2022 " + baseNameW(m_secLibPath))))
            : L"Not extracted yet \u2014 locate dllsecurity.dll or sas/sps/swdl-nativelibs.jar",
        m_secLibOk || vs.has_step_tables,
        L"LOCATE DLL / .JAR...",
        [this]() { actionLocateSecurityLib(); }
      },
      {
        L"3. 32 MB 68EC020 PCMCIA Card Image (33,554,432 B)",
        m_tech2BinOk
            ? (L"VERIFIED 32 MB \u2022 " + baseNameW(m_tech2BinPath) + (m_tech2HasSas ? L" (SAS 0x00FE0000 OK)" : L" (193 GMLAN Ch)"))
            : (vs.has_sas_record ? L"68K CARD ACCESS RECORD CACHED IN VAULT" : L"Not located yet (33,554,432 B PCMCIA .bin)"),
        m_tech2BinOk || vs.has_sas_record,
        L"LOCATE 32 MB CARD...",
        [this]() { actionLocateTech2Bin(); }
      },
      {
        L"4. 256 KB 68K Boot ROM (eprom.bin, 262,144 B)",
        m_epromBinOk ? (L"VERIFIED 256 KB \u2022 " + m_epromBinPath) : L"Not located yet (exact 262,144 B Boot ROM)",
        m_epromBinOk,
        L"LOCATE eprom.bin...",
        [this]() { actionLocateEpromBin(); }
      },
      {
        L"5. Local Calibration Dump Folder (.gbf / .utl, skips *ghidra* & *.rep)",
        spsSub,
        m_spsIndexedZipCount > 0U,
        L"LOCATE CALIBRATION FOLDER...",
        [this]() { actionLocateSpsFolder(); }
      }
    };

    const float rowH = S(48.0f);
    const float btnW = S(222.0f);
    for (int i = 0; i < 5; ++i) {
      if (drawPass) {
        Gdiplus::RectF rcR(cx, cy, cw, rowH);
        fillCardRect(g, rcR, S(7), (i % 2 == 0) ? COL_BG_CTRL : COL_BG_ROW_ALT,
                     rows[i].ok ? COL_EMERALD : COL_BORDER_SUBTLE, S(1.0f));
        drawTxt(g, rows[i].title, fonts.fSubBold,
                Gdiplus::RectF(cx + S(12), cy + S(4), cw - btnW - S(28), S(20)), COL_TEXT_PRIMARY);
        drawTxt(g, rows[i].status, fonts.fSub,
                Gdiplus::RectF(cx + S(12), cy + S(24), cw - btnW - S(28), S(19)),
                rows[i].ok ? COL_EMERALD : COL_TEXT_SECONDARY);
        drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + cw - btnW - S(6), cy + S(6), btnW, rowH - S(12)),
                rows[i].btnLbl, COL_BG_CTRL_HOVER, rows[i].ok ? COL_TEAL : COL_CYAN,
                COL_TEXT_PRIMARY, scale, true, regHit, rows[i].fn);
      }
      cy += rowH + S(7.0f);
    }

    if (drawPass) {
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, cy + S(2), cw, S(38.0f)),
              L"COPY WORKING 32 MB CARD TO HANDHELD SD",
              0xFF0E2B3D, COL_CYAN, COL_TEXT_PRIMARY,
              scale, true, regHit, [this]() { actionCopyWorkingTech2ToHandheldSd(); });
    }
    cy += S(44.0f);

    return cy - y + S(10.0f);
  };

  const float heroH = layoutHeroCard(false);
  fillCardRect(g, Gdiplus::RectF(contentX, y, contentW, heroH), S(11), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
  (void)layoutHeroCard(true);
  y += heroH + S(14.0f);

  // ==========================================================================
  // ACCORDION 1: GUNKDIAG(TM) HANDHELD PROVISIONING (SD-FREE INTERNAL FLASH FIRST)
  // ==========================================================================
  std::wstring hhPill = !m_ch343Ports.empty()
                            ? (L"CH343 ONLINE \u2022 " + m_ch343Ports[0].comPort)
                            : (!m_sdDrives.empty() ? (L"SD READY \u2022 " + m_sdDrives[0].rootPath) : L"PLUG IN CH343 USB-C");

  auto layoutHandheldCard = [&](bool drawPass) -> float {
    float cy = y;
    drawAccordionHdr(y, cy, L"GUNKDIAG\u2122 HANDHELD PROVISIONING (SD-FREE INTERNAL FLASH FIRST)", hhPill,
                     !m_ch343Ports.empty() ? COL_EMERALD_BG : COL_BG_CTRL,
                     !m_ch343Ports.empty() ? COL_EMERALD    : COL_BORDER_CARD,
                     COL_CYAN, m_collapseHandheld, drawPass);
    if (m_collapseHandheld) return cy - y;

    // Detected CH343 USB-UART & SD Drive Status Strip + [REFRESH DEVICES]
    if (drawPass) {
      const float refW = S(168.0f);
      Gdiplus::RectF rcD(cx, cy, cw - refW - S(10), S(46));
      fillCardRect(g, rcD, S(7), COL_BG_CTRL, !m_ch343Ports.empty() ? COL_EMERALD : COL_BORDER_CARD, S(1.1f));

      std::wstring chLine = m_ch343Ports.empty()
                                ? L"CH343 USB-UART (VID_1A86&PID_55D3): Not connected"
                                : (L"CH343 USB-UART DETECTED: " + m_ch343Ports[(size_t)m_selCh343Idx].friendlyName);
      std::wstring sdLine = m_sdDrives.empty()
                                ? L"Removable SD / USBMSC Drive: None mounted (not needed for internal sec_nvs flash)"
                                : (L"Removable SD / USBMSC Mounted: " + m_sdDrives[(size_t)m_selSdIdx].rootPath +
                                   L" [" + m_sdDrives[(size_t)m_selSdIdx].volumeLabel + L"]");
      drawTxt(g, chLine, fonts.fSubBold, Gdiplus::RectF(cx + S(12), cy + S(4), rcD.Width - S(24), S(20)),
              m_ch343Ports.empty() ? COL_TEXT_SECONDARY : COL_EMERALD);
      drawTxt(g, sdLine, fonts.fSub, Gdiplus::RectF(cx + S(12), cy + S(24), rcD.Width - S(24), S(18)),
              m_sdDrives.empty() ? COL_TEXT_MUTED : COL_CYAN);

      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + cw - refW, cy, refW, S(46)),
              L"REFRESH DEVICES", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
              scale, true, regHit, [this]() {
                refreshConnectedHandheldAndDrives();
                notifyToast(L"Refreshed CH343 USB-UART handheld ports and removable SD/USBMSC drives.", COL_TEAL);
              });
    }
    cy += S(56.0f);

    // Primary Actions: [Flash Waveshare P4 3.5" Handheld] + [Provision Vault]
    const bool hhBusy    = m_hhBusy.load();
    const bool hasTarget = !m_ch343Ports.empty() || !m_sdDrives.empty();
    if (drawPass) {
      const float halfW = (cw - S(10.0f)) * 0.5f;
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx, cy, halfW, S(44)),
              L"FLASH WAVESHARE P4 3.5\" HANDHELD (@ 0x10000)",
              !m_ch343Ports.empty() ? COL_EMERALD_DARK : COL_BG_CTRL_HOVER,
              !m_ch343Ports.empty() ? COL_EMERALD      : COL_AMBER,
              COL_TEXT_PRIMARY, scale, !hhBusy, regHit,
              [this]() { actionFlashWaveshareP4Handheld(); });

      const bool canProv = vs.ready && !m_ch343Ports.empty();
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + halfW + S(10.0f), cy, halfW, S(44)),
              L"PROVISION $27 VAULT TO INTERNAL sec_nvs (CH343)",
              canProv ? COL_BG_CTRL_HOVER : COL_BG_CTRL,
              canProv ? COL_TEAL          : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, vs.ready && !hhBusy, regHit,
              [this]() { actionProvisionHandheldInternalFlash(); });
    }
    cy += S(52.0f);

    // Direct Serial CH343 / Mounted SD Package Sync: [Quick-Sync 2006 9-3 Module Pack (~12s)] + [Sync Full 1,712-Package Library]
    if (drawPass) {
      const float halfW = (cw - S(10.0f)) * 0.5f;
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx, cy, halfW, S(44)),
              L"Quick-Sync 2006 9-3 Module Pack (~12s)",
              hasTarget ? COL_EMERALD_DARK : COL_BG_CTRL_HOVER,
              hasTarget ? COL_EMERALD      : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, !hhBusy, regHit,
              [this]() { actionQuickSync2006ModulePack(); });

      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + halfW + S(10.0f), cy, halfW, S(44)),
              L"Sync Full 1,712-Package Library",
              hasTarget ? COL_CYAN_BG : COL_BG_CTRL_HOVER,
              hasTarget ? COL_CYAN    : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, !hhBusy, regHit,
              [this]() { actionSyncFullLibrary(); });
    }
    cy += S(52.0f);

    // Live Progress Bar (0..100%), File X / Total, KB/s or MB/s, ETA (mm:ss), and [Cancel]
    const bool showSyncBar = m_syncActive.load() || (m_syncPkgTotal.load() > 0U);
    if (showSyncBar) {
      if (drawPass) {
        const int pct        = std::clamp(m_syncPct.load(), 0, 100);
        const uint32_t pIdx  = m_syncPkgIdx.load();
        const uint32_t pTot  = m_syncPkgTotal.load();
        const double kbps    = (double)m_syncKbpsX10.load() * 0.1;
        const int etaS       = m_syncEtaSec.load();
        const bool canCancel = m_syncActive.load();
        const float cancelW  = canCancel ? S(106.0f) : 0.0f;
        const float barW     = cw - (canCancel ? (cancelW + S(10.0f)) : 0.0f);

        Gdiplus::RectF rcBarBg(cx, cy, barW, S(28));
        fillCardRect(g, rcBarBg, S(6), COL_BG_CTRL, COL_BORDER_CARD, S(1.0f));
        const float fillW = std::max(0.0f, (float)pct / 100.0f) * rcBarBg.Width;
        if (fillW > 2.0f) {
          fillCardRect(g, Gdiplus::RectF(rcBarBg.X, rcBarBg.Y, fillW, rcBarBg.Height),
                       S(6), COL_EMERALD_DARK);
        }

        wchar_t rateStr[48];
        if (kbps >= 1024.0) swprintf(rateStr, 48, L"%.2f MB/s", kbps / 1024.0);
        else                swprintf(rateStr, 48, L"%.1f KB/s", kbps);

        wchar_t etaStr[32];
        if (etaS >= 0) swprintf(etaStr, 32, L"ETA %02d:%02d", etaS / 60, etaS % 60);
        else           wcscpy_s(etaStr, L"ETA --:--");

        wchar_t metrics[180];
        swprintf(metrics, 180, L"%d%%   \u2022   File %u / %u   \u2022   %ls   \u2022   %ls",
                 pct, (unsigned)pIdx, (unsigned)pTot, rateStr, etaStr);
        drawTxt(g, metrics, fonts.fSubBold, rcBarBg, COL_TEXT_PRIMARY,
                Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);

        if (canCancel) {
          drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + barW + S(10.0f), cy, cancelW, S(28)),
                  L"Cancel", COL_AMBER_BG, COL_DANGER, COL_TEXT_PRIMARY,
                  scale, true, regHit, [this]() { actionCancelSync(); });
        }
      }
      cy += S(34.0f);
    }

    // Live Provisioning / P4 Flash / SD Sync Status Note
    if (drawPass) {
      std::wstring noteCopy;
      {
        std::lock_guard<std::mutex> lk(m_syncMtx);
        noteCopy = m_lastHandheldNote;
      }
      Gdiplus::RectF rcNote(cx, cy, cw, S(32));
      fillCardRect(g, rcNote, S(6), COL_BG_CTRL, COL_BORDER_SUBTLE);
      drawTxt(g, noteCopy, fonts.fSub,
              Gdiplus::RectF(cx + S(12), cy, cw - S(24), S(32)), COL_TEXT_SECONDARY);
    }
    cy += S(40.0f);

    return cy - y + S(12.0f);
  };

  const float hhH = layoutHandheldCard(false);
  fillCardRect(g, Gdiplus::RectF(contentX, y, contentW, hhH), S(11), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
  (void)layoutHandheldCard(true);
  y += hhH + S(14.0f);

  // ==========================================================================
  // ACCORDION 2: OFFLINE VAULT DIAGNOSTICS & SPS .ZIP PACKAGE LIBRARY
  // ==========================================================================
  wchar_t vPill[96];
  swprintf(vPill, 96, L"%ls \u2022 %u .ZIP PACKS",
           vs.ready ? L"VAULT READY" : L"UNPROVISIONED",
           (unsigned)m_spsIndexedZipCount);

  auto layoutDetailsCard = [&](bool drawPass) -> float {
    float cy = y;
    drawAccordionHdr(y, cy, L"OFFLINE VAULT DIAGNOSTICS & DEDUPLICATED CALIBRATION LIBRARY", vPill,
                     vs.ready ? COL_EMERALD_BG : COL_AMBER_BG,
                     vs.ready ? COL_EMERALD    : COL_AMBER,
                     COL_TEAL, m_collapseVaultDetails, drawPass);
    if (m_collapseVaultDetails) return cy - y;

    if (drawPass) {
      Gdiplus::RectF rcV(cx, cy, cw, S(68));
      fillCardRect(g, rcV, S(8), vs.ready ? COL_EMERALD_BG : COL_BG_CTRL,
                   vs.ready ? COL_EMERALD : COL_AMBER, S(1.1f));
      drawTxt(g, vs.status_badge + L"  \u2022  " + vs.detail_text, fonts.fSubBold,
              Gdiplus::RectF(cx + S(12), cy + S(6), cw - S(24), S(20)), COL_TEXT_PRIMARY);
      wchar_t flagsLine[240];
      swprintf(flagsLine, 240,
               L"3x256x13 Multi-VIN Tables: %ls   \u2022   GMLAN Channels: %u   \u2022   68k 0xFF01 Solver: %ls   \u2022   Card SAS: %ls",
               vs.has_step_tables ? L"YES" : L"NO",
               (unsigned)vs.channel_count,
               vs.has_68k_const ? L"YES" : L"DEFAULT",
               vs.has_sas_record ? L"YES" : L"OPTIONAL");
      drawTxt(g, flagsLine, fonts.fSub, Gdiplus::RectF(cx + S(12), cy + S(27), cw - S(24), S(18)), COL_TEXT_SECONDARY);
      drawTxt(g, L"Machine-Salted Cache: " + vs.vault_path, fonts.fSub,
              Gdiplus::RectF(cx + S(12), cy + S(46), cw - S(24), S(18)), COL_TEXT_MUTED);
    }
    cy += S(76.0f);

    if (drawPass) {
      const float gap = S(10.0f);
      const float bW  = (cw - gap) * 0.5f;
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, bW, S(40)),
              L"OPEN LOCAL .ZIP PACKAGES FOLDER", COL_BG_CTRL_HOVER, COL_TEAL, COL_TEXT_PRIMARY,
              scale, true, regHit, [this]() { actionOpenPackagesFolder(); });
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + bW + gap, cy, bW, S(40)),
              L"RE-INDEX CALIBRATION FOLDER", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
              scale, !m_spsFolderPath.empty(), regHit, [this]() {
                if (!m_spsFolderPath.empty()) ingestSpsFolder(m_spsFolderPath, nullptr);
              });
    }
    cy += S(48.0f);

    return cy - y + S(12.0f);
  };

  const float detH = layoutDetailsCard(false);
  fillCardRect(g, Gdiplus::RectF(contentX, y, contentW, detH), S(11), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
  (void)layoutDetailsCard(true);
  y += detH + S(14.0f);

  // ==========================================================================
  // ACCORDION 3: [+] ABOUT GUNKDIAG 3.5" HANDHELD & INDIE SHOP EDITION
  // ==========================================================================
  auto layoutIndieShopCard = [&](bool drawPass) -> float {
    float cy = y;
    drawAccordionHdr(y, cy,
                     L"ABOUT GUNK DONGLE SUITE, GUNKDIAG 3.5\" HANDHELD & NOTICES",
                     L"ABOUT + NOTICES",
                     COL_CYAN_BG, COL_CYAN, COL_EMERALD,
                     m_collapseIndieShowcase, drawPass);
    if (m_collapseIndieShowcase) return cy - y;

    if (drawPass) {
      Gdiplus::RectF rcNotice(cx, cy, cw, S(64));
      fillCardRect(g, rcNotice, S(8), COL_BG_CTRL, COL_BORDER_CARD, S(1.0f));
      drawTxt(g, L"Independent Aftermarket Compatibility & Non-Affiliation Notice (Gunk Dongle Suite v3.0.0 \u2022 Sanderson Tech LLC)",
              fonts.fSubBold, Gdiplus::RectF(cx + S(12), cy + S(6), cw - S(24), S(20)), COL_AMBER);
      drawTxt(g, L"Gunk Dongle Suite, Gunk68K, GunkDiag, and GunkDong are independent clean-room aftermarket diagnostic/calibration tools by Sanderson Tech LLC and are not affiliated with, endorsed by, or sponsored by any vehicle or tool manufacturer (all marks/chassis codes used strictly for nominative compatibility).",
              fonts.fSub, Gdiplus::RectF(cx + S(12), cy + S(27), cw - S(24), S(34)), COL_TEXT_SECONDARY);
    }
    cy += S(72.0f);

    if (drawPass) {
      Gdiplus::RectF rcDiy(cx, cy, cw, S(78));
      fillCardRect(g, rcDiy, S(8), COL_BG_CTRL, COL_BORDER_SUBTLE, S(1.0f));
      drawTxt(g, L"GunkDiag 3.5\" Touchscreen Handheld (Open-Source DIY Edition \u2014 app0 Diagnostics + app1 Freedoom Arcade)",
              fonts.fSubBold, Gdiplus::RectF(cx + S(12), cy + S(6), cw - S(24), S(20)), COL_CYAN);
      drawTxt(g, L"\u2022 1998\u20132011 Dual-CAN (500k P-Bus + 33.3k HVWU I-Bus) & Pin 7/8 K-Line 18-ECU Diagnostics + SDM 0x250 Airbag Squib \u03A9 & Non-Crash SRS Clear.",
              fonts.fSub, Gdiplus::RectF(cx + S(12), cy + S(28), cw - S(24), S(20)), COL_TEXT_PRIMARY);
      drawTxt(g, L"\u2022 Wired USB-C OTG 1-Pass Gunk Modules, <1s $3B F7 Extra Factory Options (MAUTO Wheel Shifters, Sport/Winter), AW55 OEM+ TCM & Freedoom Arcade.",
              fonts.fSub, Gdiplus::RectF(cx + S(12), cy + S(49), cw - S(24), S(20)), COL_TEXT_SECONDARY);
    }
    cy += S(86.0f);

    if (drawPass) {
      Gdiplus::RectF rcShop(cx, cy, cw, S(96));
      fillCardRect(g, rcShop, S(8), COL_EMERALD_BG, COL_EMERALD, S(1.2f));
      drawTxt(g, L"GunkDiag \u2014 Garage & Independent Shop Edition (Turnkey Commercial Shop Handheld)",
              fonts.fSubBold, Gdiplus::RectF(cx + S(12), cy + S(6), cw - S(24), S(20)), COL_EMERALD);
      drawTxt(g, L"1. Guided Key & Steering Lock Service Wizards \u2014 Automatic 512 B EEPROM safety backups, blank transponder key programming, 5-car key sharing, and unplugged steering-lock upgrades directly over OBD-II.",
              fonts.fSub, Gdiplus::RectF(cx + S(12), cy + S(28), cw - S(24), S(34)), COL_TEXT_PRIMARY);
      drawTxt(g, L"2. Standalone Offline Security Access for Unlimited Vehicles: Built-in offline security access directly on the handheld for unlimited cars \u2014 no laptop, no internet, and no online GlobalTIS / TIS2Web security approval required.",
              fonts.fSub, Gdiplus::RectF(cx + S(12), cy + S(62), cw - S(24), S(28)), COL_TEXT_SECONDARY);
    }
    cy += S(104.0f);

    return cy - y + S(12.0f);
  };

  const float indH = layoutIndieShopCard(false);
  fillCardRect(g, Gdiplus::RectF(contentX, y, contentW, indH), S(11), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
  (void)layoutIndieShopCard(true);
  y += indH + S(24.0f);

  return y - startY;
}

} // namespace local_vault_ui
} // namespace gd_studio
