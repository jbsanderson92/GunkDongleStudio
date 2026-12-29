/*
 * GunkDongleStudio(TM) v2.4 - "My Garage" Auto-Cache & Read-Only Vehicle/93LC66A Snapshot Viewer
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "studio_garage.h"
#include "studio_globaltis_import.h"
#include "studio_local_vault_ui.h"
#include "studio_sec_local.h"

#include <shlwapi.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sstream>

#include "studio_theme_v246.h"

namespace gd_studio {
namespace garage {

namespace {

STUDIO_USE_ACTIVE_THEME_COLORS();

void addRoundPath(Gdiplus::GraphicsPath &p, const Gdiplus::RectF &r, float rad) {
  const float d = std::min({rad * 2.0f, r.Width, r.Height});
  if (d <= 0.5f) { p.AddRectangle(r); return; }
  p.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
  p.AddArc(r.GetRight() - d, r.Y, d, d, 270.0f, 90.0f);
  p.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0.0f, 90.0f);
  p.AddArc(r.X, r.GetBottom() - d, d, d, 90.0f, 90.0f);
  p.CloseFigure();
}

void fillCard(Gdiplus::Graphics &g, const Gdiplus::RectF &r, float rad,
              Gdiplus::ARGB bg, Gdiplus::ARGB bdr = 0, float bw = 1.0f) {
  Gdiplus::GraphicsPath p;
  addRoundPath(p, r, rad);
  Gdiplus::SolidBrush br((Gdiplus::Color(bg)));
  g.FillPath(&br, &p);
  if (bdr != 0) {
    Gdiplus::Pen pen(Gdiplus::Color(bdr), bw);
    g.DrawPath(&pen, &p);
  }
}

void drawTxt(Gdiplus::Graphics &g, const std::wstring &s, Gdiplus::Font *f,
             const Gdiplus::RectF &r, Gdiplus::ARGB col,
             Gdiplus::StringAlignment align = Gdiplus::StringAlignmentNear) {
  if (!f || s.empty()) return;
  Gdiplus::StringFormat sf;
  sf.SetAlignment(align);
  sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  sf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  Gdiplus::SolidBrush br((Gdiplus::Color(col)));
  g.DrawString(s.c_str(), -1, f, r, &sf, &br);
}

void drawBtn(Gdiplus::Graphics &g, Gdiplus::Font *f, const Gdiplus::RectF &r,
             const std::wstring &lbl, Gdiplus::ARGB bg, Gdiplus::ARGB bdr, Gdiplus::ARGB fg,
             float scale, bool en, GarageRegisterHitFn regHit, std::function<void()> fn) {
  fillCard(g, r, 6.0f * scale, en ? bg : COL_BG_CTRL, en ? bdr : COL_BORDER_CARD, 1.1f * scale);
  drawTxt(g, lbl, f, r, en ? fg : COL_TEXT_MUTED, Gdiplus::StringAlignmentCenter);
  if (en && regHit && fn) regHit(r, std::move(fn));
}

bool isCleanVin17(const std::string &v) {
  if (v.size() != 17U) return false;
  for (char c : v) {
    const unsigned char uc = (unsigned char)c;
    if (!std::isalnum(uc)) return false;
  }
  return true;
}

std::string sanitizeVinToken(const char *raw, size_t maxN) {
  std::string out;
  for (size_t i = 0; i < maxN && raw[i] != '\0'; ++i) {
    const unsigned char c = (unsigned char)raw[i];
    if (std::isalnum(c)) out.push_back((char)std::toupper(c));
  }
  if (out.size() > 17U) out.resize(17U);
  return out;
}

std::string escJsonStr(const std::string &s) {
  std::string o;
  for (char c : s) {
    if (c == '\\') o += "\\\\";
    else if (c == '"') o += "\\\"";
    else if ((unsigned char)c >= 0x20U) o.push_back(c);
  }
  return o;
}

std::string jsonFieldStr(const std::string &ln, const char *key) {
  const std::string pat = std::string("\"") + key + "\":\"";
  const size_t p = ln.find(pat);
  if (p == std::string::npos) return "";
  size_t cur = p + pat.size();
  std::string out;
  while (cur < ln.size()) {
    if (ln[cur] == '\\' && cur + 1U < ln.size()) {
      out.push_back(ln[cur + 1U]);
      cur += 2U;
    } else if (ln[cur] == '"') {
      break;
    } else {
      out.push_back(ln[cur++]);
    }
  }
  return out;
}

uint32_t jsonFieldU32(const std::string &ln, const char *key) {
  const std::string pat = std::string("\"") + key + "\":";
  const size_t p = ln.find(pat);
  if (p == std::string::npos) return 0U;
  size_t cur = p + pat.size();
  while (cur < ln.size() && (ln[cur] == ' ' || ln[cur] == '"')) ++cur;
  uint32_t v = 0U;
  while (cur < ln.size() && std::isdigit((unsigned char)ln[cur])) {
    v = v * 10U + (uint32_t)(ln[cur] - '0');
    ++cur;
  }
  return v;
}

std::string bytesToHexUpper(const std::vector<uint8_t> &b) {
  static const char *kHex = "0123456789ABCDEF";
  std::string s;
  s.reserve(b.size() * 2U);
  for (uint8_t v : b) {
    s.push_back(kHex[(v >> 4) & 0x0FU]);
    s.push_back(kHex[v & 0x0FU]);
  }
  return s;
}

bool hexToBytes(const std::string &hex, std::vector<uint8_t> &out) {
  out.clear();
  std::string clean;
  for (char c : hex) {
    if (std::isxdigit((unsigned char)c)) clean.push_back(c);
  }
  if (clean.empty() || (clean.size() & 1U) != 0U) return false;
  auto nib = [](char c) -> uint8_t {
    if (c >= '0' && c <= '9') return (uint8_t)(c - '0');
    if (c >= 'A' && c <= 'F') return (uint8_t)(10 + c - 'A');
    if (c >= 'a' && c <= 'f') return (uint8_t)(10 + c - 'a');
    return 0U;
  };
  for (size_t i = 0; i < clean.size(); i += 2U) {
    out.push_back((uint8_t)((nib(clean[i]) << 4) | nib(clean[i + 1U])));
  }
  return true;
}

std::string nowUtcIso() {
  std::time_t t = std::time(nullptr);
  std::tm gmt{};
  gmtime_s(&gmt, &t);
  char buf[32]{};
  std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &gmt);
  return buf;
}

bool readBinPassive(const std::wstring &p, std::vector<uint8_t> &out, size_t maxSz = 1048576U) {
  out.clear();
  HANDLE hf = CreateFileW(p.c_str(), GENERIC_READ,
                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER sz{};
  if (!GetFileSizeEx(hf, &sz) || sz.QuadPart <= 0 || (size_t)sz.QuadPart > maxSz) {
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

GarageVehicleRecord makePlatformTemplate(GaragePlatform plat) {
  GarageVehicleRecord r{};
  r.is_template = true;
  r.platform    = plat;
  switch (plat) {
    case PLAT_93_03_06:
      r.vin         = "TEMPLATE_93_03_06";
      r.model_year  = 2006;
      r.model_label = "Saab 9-3 (9440)";
      r.trim_engine = "2.0T B207 \u2022 MCP 1.0";
      r.gearbox     = "AW55-50SN / Manual";
      r.icm_present = true;
      break;
    case PLAT_93_07_11:
      r.vin         = "TEMPLATE_93_07_11";
      r.model_year  = 2008;
      r.model_label = "Saab 9-3 Facelift";
      r.trim_engine = "2.0T / Aero \u2022 MCP 1.1";
      r.gearbox     = "AW55 / AF40-6 / Manual";
      r.icm_present = false;
      break;
    case PLAT_OG95_98_10:
      r.vin         = "TEMPLATE_OG95_9810";
      r.model_year  = 2004;
      r.model_label = "Saab OG 9-5 (9600)";
      r.trim_engine = "2.3T B235R \u2022 Trionic 7";
      r.gearbox     = "AW55-50SN / F35 Manual";
      r.icm_present = false;
      break;
    case PLAT_OG93_98_02:
      r.vin         = "TEMPLATE_OG93_9802";
      r.model_year  = 2001;
      r.model_label = "Saab OG 9-3 (9400)";
      r.trim_engine = "2.0T B205R \u2022 Trionic 7";
      r.gearbox     = "4-Spd Auto / F35 Manual";
      r.icm_present = false;
      break;
    case PLAT_NG95_10_11:
      r.vin         = "TEMPLATE_NG95_1011";
      r.model_year  = 2011;
      r.model_label = "Saab NG 9-5 (9650)";
      r.trim_engine = "2.0T / 2.8T V6 Global-A";
      r.gearbox     = "AF40-6 / F40 Manual";
      r.icm_present = false;
      break;
  }
  return r;
}

} // namespace

std::wstring getGarageDir(bool createDirs) {
  wchar_t buf[MAX_PATH]{};
  if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, buf)) || buf[0] == L'\0') {
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH) == 0) return L"";
  }
  std::wstring root = std::wstring(buf) + L"\\GunkDongleStudio";
  if (createDirs) CreateDirectoryW(root.c_str(), nullptr);
  std::wstring gdir = root + L"\\Garage";
  if (createDirs) CreateDirectoryW(gdir.c_str(), nullptr);
  return gdir;
}

void decodeSaabVinMetadata(const std::string &vin17,
                           uint16_t &outYear,
                           GaragePlatform &outPlat,
                           std::string &outModel,
                           std::string &outTrimEngine) {
  outYear       = 2006;
  outPlat       = PLAT_93_03_06;
  outModel      = "9-3 (9440)";
  outTrimEngine = "2.0T B207";
  if (vin17.size() < 11U) return;

  // VIN Position 10 (index 9): Model Year
  const char yc = (char)std::toupper((unsigned char)vin17[9]);
  if      (yc == 'W') outYear = 1998;
  else if (yc == 'X') outYear = 1999;
  else if (yc == 'Y') outYear = 2000;
  else if (yc >= '1' && yc <= '9') outYear = (uint16_t)(2000 + (yc - '0'));
  else if (yc == 'A') outYear = 2010;
  else if (yc == 'B') outYear = 2011;
  else if (yc == 'C') outYear = 2012;

  // VIN Position 4 (index 3): Saab Model Line (D = 9-3 9400, E = 9-5 9600, F = 9-3 9440, G = 9-5 9650)
  const char ml = (char)std::toupper((unsigned char)vin17[3]);
  // VIN Position 8 (index 7): Engine Code
  const char ec = (char)std::toupper((unsigned char)vin17[7]);

  if (ml == 'D' || (ml == 'F' && outYear <= 2002 && ec == 'K')) {
    outPlat       = PLAT_OG93_98_02;
    outModel      = "OG 9-3 (9400)";
    outTrimEngine = (ec == 'G') ? "2.3T Viggen B235R \u2022 T7" : "2.0T B205 \u2022 Trionic 7";
  } else if (ml == 'E') {
    outPlat       = PLAT_OG95_98_10;
    outModel      = "OG 9-5 (9600)";
    outTrimEngine = (ec == 'G') ? "2.3T Aero B235R \u2022 T7"
                  : (ec == 'E') ? "2.3t B235E \u2022 T7"
                                : "2.0t/2.3T \u2022 Trionic 7";
  } else if (ml == 'G') {
    outPlat       = PLAT_NG95_10_11;
    outModel      = "NG 9-5 (9650)";
    outTrimEngine = "Global-A Turbo";
  } else {
    // 9440 Saab 9-3 (2003-2011)
    if (outYear >= 2007) {
      outPlat  = PLAT_93_07_11;
      outModel = "9-3 Facelift";
      outTrimEngine = (ec == 'U' || ec == 'R') ? "2.8T V6 B284"
                    : (ec == 'Y')              ? "2.0T B207R \u2022 MCP 1.1"
                                               : "2.0T B207 \u2022 MCP 1.1";
    } else {
      outPlat  = PLAT_93_03_06;
      outModel = "9-3 (03-06)";
      outTrimEngine = (ec == 'U') ? "2.8T V6 Aero"
                    : (ec == 'Y') ? "2.0T Aero B207R \u2022 MCP 1.0"
                    : (ec == 'N') ? "2.0t B207L \u2022 MCP 1.0"
                                  : "2.0t B207E/L \u2022 MCP 1.0";
    }
  }
}

GarageController::GarageController() {
  m_active = makePlatformTemplate(PLAT_93_03_06);
}

void GarageController::init(HWND hwnd, GarageNotifyFn notifyCb) {
  m_hwnd   = hwnd;
  m_notify = std::move(notifyCb);
  reloadSavedGarage();
}

void GarageController::reloadSavedGarage() {
  std::lock_guard<std::mutex> lk(m_mtx);
  m_savedCars.clear();
  const std::wstring gdir = getGarageDir(false);
  if (!gdir.empty()) {
    WIN32_FIND_DATAW ffd{};
    HANDLE hf = FindFirstFileW((gdir + L"\\*.json").c_str(), &ffd);
    if (hf != INVALID_HANDLE_VALUE) {
      do {
        if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
        GarageVehicleRecord rec{};
        if (loadVehicleJsonFile(gdir + L"\\" + ffd.cFileName, rec) && !rec.vin.empty()) {
          m_savedCars.push_back(std::move(rec));
        }
      } while (FindNextFileW(hf, &ffd));
      FindClose(hf);
    }
  }

  const std::string lastVin = loadLastVinPrefLocked();
  bool matched = false;
  if (!lastVin.empty()) {
    for (const auto &c : m_savedCars) {
      if (c.vin == lastVin) {
        m_active = c;
        matched  = true;
        break;
      }
    }
    if (!matched) {
      if (lastVin == "TEMPLATE_93_07_11")   { m_active = makePlatformTemplate(PLAT_93_07_11); matched = true; }
      if (lastVin == "TEMPLATE_OG95_9810")  { m_active = makePlatformTemplate(PLAT_OG95_98_10); matched = true; }
      if (lastVin == "TEMPLATE_OG93_9802")  { m_active = makePlatformTemplate(PLAT_OG93_98_02); matched = true; }
      if (lastVin == "TEMPLATE_NG95_1011")  { m_active = makePlatformTemplate(PLAT_NG95_10_11); matched = true; }
    }
  }
  if (!matched && !m_savedCars.empty()) {
    m_active = m_savedCars.front();
  }
  refreshReadOnly93Lc66SnapshotLocked();
}

bool GarageController::autoProbeConnectedVehicle(DongleSession &session, const GunkDongTelemetryRsp &telem) {
  if (!session.isConnected()) return false;
  const DWORD tStart = GetTickCount();

  // 1. Passive VIN from GunkDong C6 (0.0 ms cost!)
  std::string vin = sanitizeVinToken(telem.snooped_vin, sizeof(telem.snooped_vin));

  // 2. Fast P-Bus $1A 90 VIN probe (< 150 ms budget)
  if (!isCleanVin17(vin)) {
    const uint32_t kPbusPairs[3][2] = {{0x245U, 0x645U}, {0x7E0U, 0x7E8U}, {0x7E1U, 0x7E9U}};
    const uint8_t reqVin[2] = {0x1AU, 0x90U};
    for (int i = 0; i < 3 && (GetTickCount() - tStart) < 340U; ++i) {
      std::vector<uint8_t> rx;
      uint8_t nrc = 0;
      if (session.transceiveHwIsotp(GD_BUS_PBUS_500K, kPbusPairs[i][0], kPbusPairs[i][1],
                                    reqVin, 2U, rx, 110U, false, &nrc) &&
          rx.size() >= 19U && rx[0] == 0x5AU && rx[1] == 0x90U) {
        std::string cand = sanitizeVinToken(reinterpret_cast<const char *>(rx.data() + 2U), 17U);
        if (isCleanVin17(cand)) {
          vin = cand;
          break;
        }
      }
    }
  }

  // 3. Fallback Pin 7 / Pin 8 K-Line KWP2000 $1A 90 for OG 9-5 & OG 9-3 (strictly within < 0.6s total budget!)
  bool sawKlineOg = false;
  if (!isCleanVin17(vin) && (GetTickCount() - tStart) < 380U && !telem.pbus_active) {
    GunkKlineInitReq kinit{};
    kinit.obd_pin       = 7U;
    kinit.init_mode     = GD_KLINE_INIT_KWP_FAST;
    kinit.baud          = 10400U;
    const uint8_t sc[5] = {0x81U, 0x11U, 0xF1U, 0x81U, 0x04U};
    kinit.start_req_len = 5U;
    memcpy(kinit.start_req, sc, 5U);
    GunkKlineInitRsp krsp{};
    if (session.initKline(kinit, krsp, 180U)) {
      sawKlineOg = true;
      const uint8_t kvin[6] = {0x82U, 0x11U, 0xF1U, 0x1AU, 0x90U, 0xBEU};
      std::vector<uint8_t> rx;
      if (session.transceiveKline(7U, kvin, 6U, false, 120U, rx) && rx.size() >= 22U) {
        for (size_t k = 0; k + 17U <= rx.size(); ++k) {
          if (rx[k] == 'Y' && rx[k + 1] == 'S' && rx[k + 2] == '3') {
            std::string cand = sanitizeVinToken(reinterpret_cast<const char *>(rx.data() + k), 17U);
            if (isCleanVin17(cand)) { vin = cand; break; }
          }
        }
      }
    }
  }

  if (!isCleanVin17(vin)) {
    // Classify from dongle passive vehicle profile if available
    if (telem.veh_profile == VEH_SAAB_95_OG || sawKlineOg) {
      selectOfflinePlatformTemplate(PLAT_OG95_98_10);
      return true;
    }
    if (telem.veh_profile == VEH_SAAB_93_NG_07_14) {
      selectOfflinePlatformTemplate(PLAT_93_07_11);
      return true;
    }
    return false;
  }

  GarageVehicleRecord rec{};
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    for (const auto &existing : m_savedCars) {
      if (existing.vin == vin) { rec = existing; break; }
    }
  }

  rec.vin           = vin;
  rec.is_template   = false;
  rec.last_seen_utc = nowUtcIso();
  decodeSaabVinMetadata(vin, rec.model_year, rec.platform, rec.model_label, rec.trim_engine);

  // Quick non-intrusive module HW/SW & gearbox/ICM snapshot within remaining <600ms budget
  auto upsertMod = [&](const char *tag, const std::string &hw, const std::string &sw) {
    if (hw.empty() && sw.empty()) return;
    for (auto &m : rec.modules) {
      if (m.tag == tag) {
        if (!hw.empty()) m.hw_pn = hw;
        if (!sw.empty()) m.sw_pn = sw;
        return;
      }
    }
    rec.modules.push_back({tag, hw, sw});
  };

  if (rec.platform == PLAT_93_03_06 || rec.platform == PLAT_93_07_11) {
    std::string hw, sw;
    if ((GetTickCount() - tStart) < 460U &&
        globaltis_import::probeLiveModuleHwAndSwPn(session, GD_BUS_PBUS_500K, 0x245U, 0x645U, hw, sw)) {
      upsertMod("03_CIM", hw, sw);
    }
    hw.clear(); sw.clear();
    if ((GetTickCount() - tStart) < 520U &&
        globaltis_import::probeLiveModuleHwAndSwPn(session, GD_BUS_PBUS_500K, 0x7E0U, 0x7E8U, hw, sw)) {
      upsertMod("01_ECM", hw, sw);
    }
    hw.clear(); sw.clear();
    if ((GetTickCount() - tStart) < 575U &&
        globaltis_import::probeLiveModuleHwAndSwPn(session, GD_BUS_PBUS_500K, 0x7E1U, 0x7E9U, hw, sw)) {
      upsertMod("02_TCM", hw, sw);
      rec.gearbox = (rec.model_year >= 2006 && hw.find("555") == 0) ? "AF40-6 / AW55 Auto" : "AW55-50SN 5-Speed Auto";
    } else if (rec.gearbox.empty()) {
      rec.gearbox = (telem.gear_prndm != 0U) ? "Automatic" : "Manual / Unprobed";
    }
    rec.icm_present = (rec.platform == PLAT_93_03_06);
  } else {
    rec.icm_present = false;
    if (rec.gearbox.empty()) rec.gearbox = "AW55-50SN / Manual";
  }

  // Link any existing GOLDEN_93LC66A backup on disk for this VIN
  const std::wstring bdir = sec_local::getLocalBackupsDir(false);
  if (!bdir.empty()) {
    const std::wstring cand93 = bdir + L"\\CIM_" + utf8ToWide(vin.c_str()) + L"_GOLDEN_93LC66A.bin";
    if (GetFileAttributesW(cand93.c_str()) != INVALID_FILE_ATTRIBUTES) {
      rec.cim_93lc66_backup_path = wideToUtf8(cand93);
    }
  }

  {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_active = rec;
    bool updated = false;
    for (auto &c : m_savedCars) {
      if (c.vin == rec.vin) { c = rec; updated = true; break; }
    }
    if (!updated) m_savedCars.insert(m_savedCars.begin(), rec);
    saveVehicleJsonLocked(rec);
    saveLastVinPrefLocked(rec.vin);
    refreshReadOnly93Lc66SnapshotLocked();
  }
  return true;
}

GarageVehicleRecord GarageController::getActiveVehicle() const {
  std::lock_guard<std::mutex> lk(m_mtx);
  return m_active;
}

GaragePlatform GarageController::getActivePlatform() const {
  std::lock_guard<std::mutex> lk(m_mtx);
  return m_active.platform;
}

std::wstring GarageController::getTopBarPillText() const {
  std::lock_guard<std::mutex> lk(m_mtx);
  wchar_t buf[180];
  if (m_active.is_template) {
    swprintf(buf, 180, L"GARAGE: %u %ls \u2022 %ls \u25BE",
             (unsigned)m_active.model_year,
             utf8ToWide(m_active.model_label.c_str()).c_str(),
             utf8ToWide(m_active.trim_engine.c_str()).c_str());
  } else {
    swprintf(buf, 180, L"GARAGE: %u %ls \u2022 %ls \u2022 %ls \u25BE",
             (unsigned)m_active.model_year,
             utf8ToWide(m_active.model_label.c_str()).c_str(),
             utf8ToWide(m_active.trim_engine.c_str()).c_str(),
             utf8ToWide(m_active.vin.c_str()).c_str());
  }
  return buf;
}

bool GarageController::selectSavedVin(const std::string &vin) {
  std::lock_guard<std::mutex> lk(m_mtx);
  for (const auto &c : m_savedCars) {
    if (c.vin == vin) {
      m_active = c;
      saveLastVinPrefLocked(c.vin);
      refreshReadOnly93Lc66SnapshotLocked();
      return true;
    }
  }
  return false;
}

void GarageController::selectOfflinePlatformTemplate(GaragePlatform plat) {
  std::lock_guard<std::mutex> lk(m_mtx);
  m_active = makePlatformTemplate(plat);
  saveLastVinPrefLocked(m_active.vin);
  refreshReadOnly93Lc66SnapshotLocked();
}

void GarageController::recordBackupFileForActiveVin(const std::wstring &backupPath, bool is93Lc66Eeprom) {
  if (backupPath.empty()) return;
  std::lock_guard<std::mutex> lk(m_mtx);
  const std::string u8 = wideToUtf8(backupPath);
  if (is93Lc66Eeprom) {
    m_active.cim_93lc66_backup_path = u8;
    std::vector<uint8_t> raw;
    if (readBinPassive(backupPath, raw, 2048U) && !raw.empty()) {
      m_active.cim_93lc66_crc32 = gunkdong_crc32_ieee(raw.data(), (uint32_t)raw.size());
    }
  } else {
    if (std::find(m_active.golden_backup_paths.begin(), m_active.golden_backup_paths.end(), u8) ==
        m_active.golden_backup_paths.end()) {
      m_active.golden_backup_paths.push_back(u8);
    }
  }
  if (!m_active.is_template && isCleanVin17(m_active.vin)) {
    saveVehicleJsonLocked(m_active);
    for (auto &c : m_savedCars) {
      if (c.vin == m_active.vin) { c = m_active; break; }
    }
  }
  refreshReadOnly93Lc66SnapshotLocked();
}

void GarageController::saveOriginalCodingHex(const std::string &codingKey,
                                             const std::vector<uint8_t> &rawBytes,
                                             bool overwriteExisting) {
  if (codingKey.empty() || rawBytes.empty()) return;
  std::lock_guard<std::mutex> lk(m_mtx);
  if (!overwriteExisting && m_active.original_coding_hex.count(codingKey) > 0U) {
    return; // Preserve immutable first-read factory coding baseline!
  }
  m_active.original_coding_hex[codingKey] = bytesToHexUpper(rawBytes);
  saveVehicleJsonLocked(m_active);
  for (auto &c : m_savedCars) {
    if (c.vin == m_active.vin) { c = m_active; break; }
  }
}

bool GarageController::loadOriginalCodingHex(const std::string &codingKey, std::vector<uint8_t> &outBytes) const {
  std::lock_guard<std::mutex> lk(m_mtx);
  auto it = m_active.original_coding_hex.find(codingKey);
  if (it == m_active.original_coding_hex.end()) return false;
  return hexToBytes(it->second, outBytes);
}

bool GarageController::hasAnyOriginalCodingBackup() const {
  std::lock_guard<std::mutex> lk(m_mtx);
  return !m_active.original_coding_hex.empty();
}

void GarageController::setViewerOpen(bool open) {
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_viewerOpen = open;
    if (open) refreshReadOnly93Lc66SnapshotLocked();
  }
  if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

void GarageController::saveVehicleJsonLocked(const GarageVehicleRecord &rec) {
  if (rec.vin.empty()) return;
  const std::wstring gdir = getGarageDir(true);
  if (gdir.empty()) return;
  const std::wstring path = gdir + L"\\" + utf8ToWide(rec.vin.c_str()) + L".json";

  std::ostringstream oss;
  oss << "{\n"
      << "  \"vin\":\"" << escJsonStr(rec.vin) << "\",\n"
      << "  \"model_year\":" << rec.model_year << ",\n"
      << "  \"platform\":" << (unsigned)rec.platform << ",\n"
      << "  \"model_label\":\"" << escJsonStr(rec.model_label) << "\",\n"
      << "  \"trim_engine\":\"" << escJsonStr(rec.trim_engine) << "\",\n"
      << "  \"gearbox\":\"" << escJsonStr(rec.gearbox) << "\",\n"
      << "  \"icm_present\":" << (rec.icm_present ? 1 : 0) << ",\n"
      << "  \"is_template\":" << (rec.is_template ? 1 : 0) << ",\n"
      << "  \"last_seen_utc\":\"" << escJsonStr(rec.last_seen_utc) << "\",\n"
      << "  \"cim_93lc66_backup_path\":\"" << escJsonStr(rec.cim_93lc66_backup_path) << "\",\n"
      << "  \"cim_93lc66_crc32\":" << rec.cim_93lc66_crc32 << ",\n"
      << "  \"modules\":[\n";
  for (size_t i = 0; i < rec.modules.size(); ++i) {
    const auto &m = rec.modules[i];
    oss << "    {\"mod_tag\":\"" << escJsonStr(m.tag) << "\",\"hw_pn\":\"" << escJsonStr(m.hw_pn)
        << "\",\"sw_pn\":\"" << escJsonStr(m.sw_pn) << "\"}" << ((i + 1U < rec.modules.size()) ? "," : "") << "\n";
  }
  oss << "  ],\n  \"original_coding\":[\n";
  size_t ci = 0;
  for (const auto &kv : rec.original_coding_hex) {
    ci++;
    oss << "    {\"coding_key\":\"" << escJsonStr(kv.first) << "\",\"coding_hex\":\"" << escJsonStr(kv.second) << "\"}"
        << ((ci < rec.original_coding_hex.size()) ? "," : "") << "\n";
  }
  oss << "  ]\n}\n";

  const std::string body = oss.str();
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf != INVALID_HANDLE_VALUE) {
    DWORD wr = 0;
    (void)WriteFile(hf, body.data(), (DWORD)body.size(), &wr, nullptr);
    CloseHandle(hf);
  }
}

bool GarageController::loadVehicleJsonFile(const std::wstring &path, GarageVehicleRecord &outRec) const {
  std::vector<uint8_t> raw;
  if (!readBinPassive(path, raw, 262144U) || raw.empty()) return false;
  std::string txt(reinterpret_cast<const char *>(raw.data()), raw.size());
  outRec = GarageVehicleRecord{};
  std::istringstream iss(txt);
  std::string ln;
  while (std::getline(iss, ln)) {
    if (ln.find("\"vin\":\"") != std::string::npos) outRec.vin = jsonFieldStr(ln, "vin");
    else if (ln.find("\"model_year\":") != std::string::npos) outRec.model_year = (uint16_t)jsonFieldU32(ln, "model_year");
    else if (ln.find("\"platform\":") != std::string::npos) outRec.platform = (GaragePlatform)std::min<uint32_t>(4U, jsonFieldU32(ln, "platform"));
    else if (ln.find("\"model_label\":\"") != std::string::npos) outRec.model_label = jsonFieldStr(ln, "model_label");
    else if (ln.find("\"trim_engine\":\"") != std::string::npos) outRec.trim_engine = jsonFieldStr(ln, "trim_engine");
    else if (ln.find("\"gearbox\":\"") != std::string::npos) outRec.gearbox = jsonFieldStr(ln, "gearbox");
    else if (ln.find("\"icm_present\":") != std::string::npos) outRec.icm_present = (jsonFieldU32(ln, "icm_present") != 0U);
    else if (ln.find("\"is_template\":") != std::string::npos) outRec.is_template = (jsonFieldU32(ln, "is_template") != 0U);
    else if (ln.find("\"last_seen_utc\":\"") != std::string::npos) outRec.last_seen_utc = jsonFieldStr(ln, "last_seen_utc");
    else if (ln.find("\"cim_93lc66_backup_path\":\"") != std::string::npos) outRec.cim_93lc66_backup_path = jsonFieldStr(ln, "cim_93lc66_backup_path");
    else if (ln.find("\"cim_93lc66_crc32\":") != std::string::npos) outRec.cim_93lc66_crc32 = jsonFieldU32(ln, "cim_93lc66_crc32");
    else if (ln.find("\"mod_tag\":\"") != std::string::npos) {
      outRec.modules.push_back({jsonFieldStr(ln, "mod_tag"), jsonFieldStr(ln, "hw_pn"), jsonFieldStr(ln, "sw_pn")});
    } else if (ln.find("\"coding_key\":\"") != std::string::npos) {
      const std::string k = jsonFieldStr(ln, "coding_key");
      const std::string v = jsonFieldStr(ln, "coding_hex");
      if (!k.empty() && !v.empty()) outRec.original_coding_hex[k] = v;
    }
  }
  return !outRec.vin.empty();
}

void GarageController::saveLastVinPrefLocked(const std::string &vin) const {
  const std::wstring ini = local_vault_ui::getStudioPrefsIniPath(true);
  if (!ini.empty()) {
    WritePrivateProfileStringW(L"Garage", L"LastActiveVin", utf8ToWide(vin.c_str()).c_str(), ini.c_str());
  }
}

std::string GarageController::loadLastVinPrefLocked() const {
  const std::wstring ini = local_vault_ui::getStudioPrefsIniPath(false);
  if (ini.empty()) return "";
  wchar_t buf[128]{};
  GetPrivateProfileStringW(L"Garage", L"LastActiveVin", L"", buf, 128, ini.c_str());
  return wideToUtf8(buf);
}

void GarageController::refreshReadOnly93Lc66SnapshotLocked() {
  m_roEepromValid = false;
  m_roEepromRep   = Cim93Lc66::Report{};
  m_roEepromCrc32 = 0;

  std::wstring targetPath;
  if (!m_active.cim_93lc66_backup_path.empty()) {
    targetPath = utf8ToWide(m_active.cim_93lc66_backup_path.c_str());
  }
  if (targetPath.empty() || GetFileAttributesW(targetPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
    const std::wstring bdir = sec_local::getLocalBackupsDir(false);
    if (!bdir.empty()) {
      if (isCleanVin17(m_active.vin)) {
        const std::wstring cand = bdir + L"\\CIM_" + utf8ToWide(m_active.vin.c_str()) + L"_GOLDEN_93LC66A.bin";
        if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES) targetPath = cand;
      }
      if (targetPath.empty()) {
        WIN32_FIND_DATAW ffd{};
        HANDLE hf = FindFirstFileW((bdir + L"\\*93LC66*.bin").c_str(), &ffd);
        if (hf != INVALID_HANDLE_VALUE) {
          targetPath = bdir + L"\\" + ffd.cFileName;
          FindClose(hf);
        }
      }
    }
  }

  if (targetPath.empty()) {
    m_roEepromFileLabel = L"No saved 512B 93LC66A backup found on disk for this vehicle yet.";
    return;
  }

  std::vector<uint8_t> raw;
  if (!readBinPassive(targetPath, raw, 2048U) || (raw.size() != 512U && raw.size() != 544U)) {
    m_roEepromFileLabel = L"Saved 93LC66A file unreadable or not 512/544 B.";
    return;
  }

  uint8_t plain512[512]{}, scratch512[512]{};
  Cim93Lc66::Report rep{};
  bool ok = false;
  if (raw.size() == 544U) {
    cim_nvm_xor_apply_cyclic(raw.data(), raw.data() + 512U, plain512);
    ok = Cim93Lc66::inspectAndDecode(plain512, plain512, scratch512, rep);
  } else {
    ok = Cim93Lc66::inspectAndDecode(raw.data(), plain512, scratch512, rep);
  }
  SecureZeroMemory(plain512, sizeof(plain512));
  SecureZeroMemory(scratch512, sizeof(scratch512));

  if (ok) {
    m_roEepromValid = true;
    m_roEepromRep   = rep;
    m_roEepromCrc32 = gunkdong_crc32_ieee(raw.data(), (uint32_t)raw.size());
    const wchar_t *bn = PathFindFileNameW(targetPath.c_str());
    wchar_t lbl[220];
    swprintf(lbl, 220, L"%ls  \u2022  IEEE CRC32: 0x%08X  (100%% READ-ONLY OFFLINE SNAPSHOT)",
             bn ? bn : targetPath.c_str(), (unsigned)m_roEepromCrc32);
    m_roEepromFileLabel = lbl;
  } else {
    m_roEepromFileLabel = L"93LC66A snapshot failed MCRF4XX CRC parity verification.";
  }
}

void GarageController::renderOverlayModal(Gdiplus::Graphics &g,
                                          int clientW,
                                          int clientH,
                                          float scale,
                                          const GarageUiFonts &fonts,
                                          GarageRegisterHitFn regHit) {
  auto S = [&](float v) { return v * scale; };
  GarageVehicleRecord active;
  std::vector<GarageVehicleRecord> saved;
  bool roOk = false;
  Cim93Lc66::Report roRep{};
  std::wstring roLbl;
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (!m_viewerOpen) return;
    active = m_active;
    saved  = m_savedCars;
    roOk   = m_roEepromValid;
    roRep  = m_roEepromRep;
    roLbl  = m_roEepromFileLabel;
  }

  // Full-window backdrop (click outside modal closes viewer)
  Gdiplus::RectF rcFull(0.0f, 0.0f, (float)clientW, (float)clientH);
  Gdiplus::SolidBrush dimBr((Gdiplus::Color(COL_BG_MODAL)));
  g.FillRectangle(&dimBr, rcFull);

  const float mw = std::min((float)clientW - S(60.0f), S(1040.0f));
  const float mh = std::min((float)clientH - S(60.0f), S(640.0f));
  const float mx = ((float)clientW - mw) * 0.5f;
  const float my = ((float)clientH - mh) * 0.5f;
  Gdiplus::RectF rcCard(mx, my, mw, mh);

  if (regHit) {
    regHit(rcFull, [this]() { setViewerOpen(false); });
    regHit(rcCard, []() {}); // Consume clicks inside modal card
  }

  fillCard(g, rcCard, S(12.0f), COL_BG_CARD, COL_CYAN, S(1.6f));

  float y = my + S(14.0f);
  const float cx = mx + S(18.0f);
  const float cw = mw - S(36.0f);

  drawTxt(g, L"MY GARAGE \u2014 VEHICLE CACHE, PLATFORM SWITCHER & READ-ONLY 93LC66A SNAPSHOT VIEWER",
          fonts.fHdr, Gdiplus::RectF(cx, y, cw - S(110), S(28)), COL_TEXT_PRIMARY);
  drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + cw - S(96), y, S(96), S(28)),
          L"CLOSE [\u2715]", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_PRIMARY,
          scale, true, regHit, [this]() { setViewerOpen(false); });
  y += S(36.0f);

  // Offline Platform Template Quick-Picker Strip (filters Module Suite ▾ immediately!)
  drawTxt(g, L"Offline Era / Platform Templates (Filters Module Suite \u25BE Dropdown):",
          fonts.fSubBold, Gdiplus::RectF(cx, y, cw, S(18)), COL_CYAN);
  y += S(21.0f);

  struct TplBtn { GaragePlatform p; const wchar_t *lbl; };
  const TplBtn tpls[4] = {
    {PLAT_93_03_06,   L"9-3 (2003\u20132006 \u2022 MCP 1.0)"},
    {PLAT_93_07_11,   L"9-3 Facelift (2007\u20132011 \u2022 MCP 1.1)"},
    {PLAT_OG95_98_10, L"OG 9-5 (1998\u20132010 \u2022 T7 / Pin 8)"},
    {PLAT_OG93_98_02, L"OG 9-3 (1998\u20132002 \u2022 T7 / Pin 8)"}
  };
  const float tw = (cw - S(24.0f)) / 4.0f;
  for (int i = 0; i < 4; ++i) {
    const bool sel = (active.platform == tpls[i].p);
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + (float)i * (tw + S(8.0f)), y, tw, S(32)),
            tpls[i].lbl,
            sel ? COL_EMERALD_DARK : COL_BG_CTRL_HOVER,
            sel ? COL_EMERALD      : COL_BORDER_CARD,
            COL_TEXT_PRIMARY, scale, true, regHit, [this, p = tpls[i].p]() {
              selectOfflinePlatformTemplate(p);
              if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            });
  }
  y += S(40.0f);

  // Saved Cached VINs from %LOCALAPPDATA%\GunkDongleStudio\Garage\*.json
  drawTxt(g, L"Auto-Cached Garage Vehicles (%LOCALAPPDATA%\\GunkDongleStudio\\Garage\\<VIN>.json):",
          fonts.fSubBold, Gdiplus::RectF(cx, y, cw, S(18)), COL_TEAL);
  y += S(20.0f);

  if (saved.empty()) {
    Gdiplus::RectF rEmpty(cx, y, cw, S(34));
    fillCard(g, rEmpty, S(6), COL_BG_CTRL, COL_BORDER_CARD);
    drawTxt(g, L"No live vehicle VIN cached yet \u2014 plug into OBD-II and Studio auto-caches VIN + module HW/SW PNs in <0.6s!",
            fonts.fSub, Gdiplus::RectF(cx + S(10), y, cw - S(20), S(34)), COL_TEXT_SECONDARY);
    y += S(42.0f);
  } else {
    const size_t maxShow = std::min<size_t>(saved.size(), 4U);
    const float vw = (cw - S(8.0f) * (float)(maxShow - 1U)) / (float)maxShow;
    for (size_t i = 0; i < maxShow; ++i) {
      const auto &sv = saved[i];
      const bool isCur = (!active.is_template && active.vin == sv.vin);
      wchar_t vlbl[128];
      swprintf(vlbl, 128, L"%u %ls \u2022 %ls",
               (unsigned)sv.model_year,
               utf8ToWide(sv.model_label.c_str()).c_str(),
               utf8ToWide(sv.vin.c_str()).c_str());
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + (float)i * (vw + S(8.0f)), y, vw, S(34)),
              vlbl, isCur ? COL_CYAN_BG : COL_BG_CTRL_HOVER, isCur ? COL_CYAN : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, true, regHit, [this, v = sv.vin]() {
                selectSavedVin(v);
                if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
              });
    }
    y += S(42.0f);
  }

  // Active Vehicle Summary Card (2 columns: Left = Module & Coding Snapshot, Right = Read-Only 93LC66A XOR Viewer)
  const float colGap = S(12.0f);
  const float colW   = (cw - colGap) * 0.5f;
  const float boxH   = std::max(S(180.0f), (my + mh) - y - S(16.0f));

  // Left Column: Vehicle Metadata, Module HW/SW Inventory & Saved Coding Backups
  Gdiplus::RectF rcLeft(cx, y, colW, boxH);
  fillCard(g, rcLeft, S(8), COL_BG_CTRL, COL_BORDER_CARD);
  float ly = y + S(10.0f);
  drawTxt(g, L"ACTIVE VEHICLE INVENTORY (READ-ONLY)", fonts.fSubBold,
          Gdiplus::RectF(cx + S(12), ly, colW - S(24), S(20)), COL_EMERALD);
  ly += S(24.0f);

  wchar_t meta1[180], meta2[180];
  swprintf(meta1, 180, L"VIN: %ls   \u2022   Year/Model: %u %ls",
           utf8ToWide(active.vin.c_str()).c_str(), (unsigned)active.model_year,
           utf8ToWide(active.model_label.c_str()).c_str());
  swprintf(meta2, 180, L"Powertrain: %ls   \u2022   Gearbox: %ls   \u2022   ICM: %ls",
           utf8ToWide(active.trim_engine.c_str()).c_str(),
           utf8ToWide(active.gearbox.c_str()).c_str(),
           active.icm_present ? L"Present" : L"No-ICM / N/A");
  drawTxt(g, meta1, fonts.fSub, Gdiplus::RectF(cx + S(12), ly, colW - S(24), S(19)), COL_TEXT_PRIMARY);
  ly += S(20.0f);
  drawTxt(g, meta2, fonts.fSub, Gdiplus::RectF(cx + S(12), ly, colW - S(24), S(19)), COL_TEXT_SECONDARY);
  ly += S(24.0f);

  wchar_t codeNote[140];
  swprintf(codeNote, 140, L"Extra Factory Coding Undo Backups Cached: %u module DID record(s)",
           (unsigned)active.original_coding_hex.size());
  drawTxt(g, codeNote, fonts.fSubBold, Gdiplus::RectF(cx + S(12), ly, colW - S(24), S(19)), COL_CYAN);
  ly += S(23.0f);

  if (active.modules.empty()) {
    drawTxt(g, L"Connect to vehicle or run 18-ECU Scan to populate module HW/SW versions here.",
            fonts.fSub, Gdiplus::RectF(cx + S(12), ly, colW - S(24), S(20)), COL_TEXT_MUTED);
  } else {
    for (size_t i = 0; i < std::min<size_t>(active.modules.size(), 8U); ++i) {
      const auto &m = active.modules[i];
      wchar_t ml[160];
      swprintf(ml, 160, L"%ls   \u2022   HW ($1A CB): %ls   \u2022   SW ($1A C1): %ls",
               utf8ToWide(m.tag.c_str()).c_str(),
               utf8ToWide(m.hw_pn.c_str()).c_str(),
               utf8ToWide(m.sw_pn.c_str()).c_str());
      drawTxt(g, ml, fonts.fSub, Gdiplus::RectF(cx + S(12), ly, colW - S(24), S(18)), COL_TEXT_PRIMARY);
      ly += S(19.0f);
    }
  }

  // Right Column: 100% Read-Only 93LC66A XOR Snapshot Viewer (Zero Edit Risk!)
  const float rx = cx + colW + colGap;
  Gdiplus::RectF rcRight(rx, y, colW, boxH);
  fillCard(g, rcRight, S(8), COL_BG_CTRL, roOk ? COL_EMERALD : COL_BORDER_CARD);
  float ry = y + S(10.0f);
  drawTxt(g, L"READ-ONLY 93LC66A DUAL-BANK XOR SNAPSHOT (ZERO EDIT RISK)",
          fonts.fSubBold, Gdiplus::RectF(rx + S(12), ry, colW - S(24), S(20)),
          roOk ? COL_EMERALD : COL_AMBER);
  ry += S(22.0f);
  drawTxt(g, roLbl, fonts.fSub, Gdiplus::RectF(rx + S(12), ry, colW - S(24), S(18)), COL_TEXT_SECONDARY);
  ry += S(22.0f);

  if (roOk) {
    wchar_t b1[180], b2[180];
    swprintf(b1, 180, L"Decoded VIN: %ls   \u2022   Dual-Bank CRCs: %u / 24 Valid",
             utf8ToWide(roRep.vin).c_str(), (unsigned)roRep.validCrcs24);
    swprintf(b2, 180, L"Blocks Valid: %u / 16 (%ls)   \u2022   Programmed Hitag2 Keys: %u / 5",
             (unsigned)roRep.validBlocks16,
             roRep.isXorMasked ? L"32B XOR Solved" : L"Plaintext Shadow",
             (unsigned)roRep.keyCount);
    drawTxt(g, b1, fonts.fSubBold, Gdiplus::RectF(rx + S(12), ry, colW - S(24), S(19)), COL_TEXT_PRIMARY);
    ry += S(20.0f);
    drawTxt(g, b2, fonts.fSub, Gdiplus::RectF(rx + S(12), ry, colW - S(24), S(19)), COL_CYAN);
    ry += S(23.0f);

    for (int k = 0; k < 5; ++k) {
      const uint8_t *id = roRep.keyIds[k];
      const bool empty  = (id[0] == 0 && id[1] == 0 && id[2] == 0 && id[3] == 0) ||
                          (id[0] == 0xFF && id[1] == 0xFF && id[2] == 0xFF && id[3] == 0xFF);
      wchar_t kl[140];
      if (empty) {
        swprintf(kl, 140, L"Key Slot #%d:  [EMPTY / UNUSED]%ls", k + 1, (k == 0) ? L" (MASTER SLOT)" : L"");
      } else {
        swprintf(kl, 140, L"Key Slot #%d:  IDE %02X %02X %02X %02X  %ls",
                 k + 1, id[0], id[1], id[2], id[3],
                 (k == 0) ? L"[KEY #1 \u2014 PERMANENT MASTER / READ-ONLY]" : L"[VIEW-ONLY SNAPSHOT]");
      }
      drawTxt(g, kl, fonts.fSub, Gdiplus::RectF(rx + S(12), ry, colW - S(24), S(18)),
              empty ? COL_TEXT_MUTED : ((k == 0) ? COL_EMERALD : COL_TEXT_PRIMARY));
      ry += S(19.0f);
    }
  } else {
    drawTxt(g, L"Back up CIM 93LC66A in [Module Suite \u25BE -> CIM] to inspect decoded banks & key slots offline here.",
            fonts.fSub, Gdiplus::RectF(rx + S(12), ry + S(12), colW - S(24), S(24)), COL_TEXT_MUTED);
  }
}

} // namespace garage
} // namespace gd_studio
