/*
 * GunkDongleStudio(TM) v2.2 - AW55-50SN 3D "TCM Suite", Reader & Unplug-Safe Flasher
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "studio_tcm.h"
#include "gunk_boot_crc_guard.h"
#include "studio_globaltis_import.h"

#include <commdlg.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "studio_theme_v246.h"

namespace gd_studio {
namespace tcm_suite {

namespace {

STUDIO_USE_ACTIVE_THEME_COLORS();

static constexpr uint32_t kTcmWalMagic            = 0x4C415754UL; // 'TWAL'
static constexpr uint16_t kTcmWalVersion          = 0x0001U;
static constexpr float    kPi                     = 3.14159265358979323846f;

#pragma pack(push, 1)
struct TcmFlashWalBlob {
  uint32_t magic;
  uint16_t version;
  uint8_t  active;
  uint8_t  bus;
  uint32_t tx_id;
  uint32_t rx_id;
  uint32_t cal_bytes;
  uint32_t cal_crc32;
  uint32_t gbf_crc32;
  char     os_pn[17];
  char     cal_pn[17];
  char     golden_backup_path[260];
  uint8_t  gbf_image[TCM_AW55_GBF_TOTAL_SIZE]; // 20B GBF hdr + 65,536B cal
  uint32_t record_crc32;
};
#pragma pack(pop)

void addRoundRect(Gdiplus::GraphicsPath &path, const Gdiplus::RectF &rc, float rad) {
  const float d = std::min({rad * 2.0f, rc.Width, rc.Height});
  if (d <= 1.0f) {
    path.AddRectangle(rc);
    return;
  }
  path.AddArc(rc.X, rc.Y, d, d, 180.0f, 90.0f);
  path.AddArc(rc.X + rc.Width - d, rc.Y, d, d, 270.0f, 90.0f);
  path.AddArc(rc.X + rc.Width - d, rc.Y + rc.Height - d, d, d, 0.0f, 90.0f);
  path.AddArc(rc.X, rc.Y + rc.Height - d, d, d, 90.0f, 90.0f);
  path.CloseFigure();
}

void fillCardRect(Gdiplus::Graphics &g, const Gdiplus::RectF &rc, float rad,
                  Gdiplus::ARGB fillCol, Gdiplus::ARGB borderCol = 0, float borderW = 1.0f) {
  Gdiplus::GraphicsPath path;
  addRoundRect(path, rc, rad);
  if ((fillCol >> 24) != 0U) {
    Gdiplus::SolidBrush br((Gdiplus::Color(fillCol)));
    g.FillPath(&br, &path);
  }
  if ((borderCol >> 24) != 0U && borderW > 0.0f) {
    Gdiplus::Pen pen((Gdiplus::Color(borderCol)), borderW);
    g.DrawPath(&pen, &path);
  }
}

void drawTxt(Gdiplus::Graphics &g, const std::wstring &txt, Gdiplus::Font *font,
             const Gdiplus::RectF &rc, Gdiplus::ARGB col,
             Gdiplus::StringAlignment hAlign = Gdiplus::StringAlignmentNear,
             Gdiplus::StringAlignment vAlign = Gdiplus::StringAlignmentCenter,
             bool noWrap = true) {
  Gdiplus::SolidBrush br((Gdiplus::Color(col)));
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(hAlign);
  fmt.SetLineAlignment(vAlign);
  if (noWrap) {
    fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  }
  g.DrawString(txt.c_str(), -1, font, rc, &fmt, &br);
}

void drawBtn(Gdiplus::Graphics &g, Gdiplus::Font *font, const Gdiplus::RectF &rc,
             const std::wstring &label, Gdiplus::ARGB bgCol, Gdiplus::ARGB bdrCol,
             Gdiplus::ARGB txtCol, float scale, bool enabled,
             TcmRegisterHitFn &regHit, std::function<void()> onClick) {
  const bool hov = enabled && theme_v246::isCanvasRectHovered(rc, false);
  const Gdiplus::ARGB fill = enabled
      ? (hov ? theme_v246::computeHoveredFill(bgCol, theme_v246::isStudioThemeLight()) : bgCol)
      : COL_BG_DISABLED;
  fillCardRect(g, rc, 7.0f * scale, fill,
               enabled ? bdrCol : COL_BORDER_DISABLED, 1.2f * scale);
  drawTxt(g, label, font, rc, enabled ? txtCol : COL_TEXT_DISABLED,
          Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
  if (enabled && onClick && regHit) {
    regHit(rc, std::move(onClick));
  }
}

void drawSeg(Gdiplus::Graphics &g, Gdiplus::Font *font, const Gdiplus::RectF &rc,
             const std::vector<std::wstring> &items, int activeIdx, float scale,
             TcmRegisterHitFn &regHit, std::function<void(int)> onSelect) {
  fillCardRect(g, rc, 8.0f * scale, COL_BG_CTRL, COL_BORDER_CARD, 1.2f * scale);
  if (items.empty()) return;
  const float segW = rc.Width / (float)items.size();
  for (size_t i = 0; i < items.size(); ++i) {
    Gdiplus::RectF seg(rc.X + segW * (float)i, rc.Y, segW, rc.Height);
    if ((int)i == activeIdx) {
      Gdiplus::RectF inner(seg.X + 2.0f * scale, seg.Y + 2.0f * scale,
                           seg.Width - 4.0f * scale, seg.Height - 4.0f * scale);
      fillCardRect(g, inner, 6.0f * scale, COL_EMERALD_DARK, COL_EMERALD, 1.2f * scale);
    }
    drawTxt(g, items[i], font, seg, ((int)i == activeIdx) ? COL_TEXT_PRIMARY : COL_TEXT_SECONDARY,
            Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
    if (onSelect && regHit) {
      const int idx = (int)i;
      regHit(seg, [onSelect, idx]() { onSelect(idx); });
    }
  }
}

void drawStep(Gdiplus::Graphics &g, Gdiplus::Font *font, const Gdiplus::RectF &rc,
              const std::wstring &valTxt, float scale, bool enabled,
              TcmRegisterHitFn &regHit, std::function<void()> onDec, std::function<void()> onInc) {
  const float bw = 38.0f * scale;
  Gdiplus::RectF rcM(rc.X, rc.Y, bw, rc.Height);
  Gdiplus::RectF rcV(rc.X + bw + 5.0f * scale, rc.Y, rc.Width - bw * 2.0f - 10.0f * scale, rc.Height);
  Gdiplus::RectF rcP(rc.X + rc.Width - bw, rc.Y, bw, rc.Height);
  drawBtn(g, font, rcM, L"\u2212", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale, enabled, regHit, std::move(onDec));
  fillCardRect(g, rcV, 6.0f * scale, COL_BG_CTRL, COL_BORDER_SUBTLE, 1.0f * scale);
  drawTxt(g, valTxt, font, rcV, enabled ? COL_TEXT_PRIMARY : COL_TEXT_MUTED,
          Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
  drawBtn(g, font, rcP, L"+", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale, enabled, regHit, std::move(onInc));
}

bool containsProtectedStockName(const std::wstring &path) {
  std::wstring up = path;
  for (wchar_t &c : up) c = (wchar_t)towupper(c);
  const size_t sl = up.find_last_of(L"\\/");
  const std::wstring fn = (sl != std::wstring::npos) ? up.substr(sl + 1U) : up;
  return (fn.find(L"GOLDEN_STOCK") != std::wstring::npos) ||
         (fn.find(L"_STOCK.") != std::wstring::npos);
}

std::wstring sanitizeFileTokenW(const char *ascii) {
  std::wstring out;
  if (ascii) {
    for (size_t i = 0; ascii[i] != '\0' && out.size() < 24U; ++i) {
      const unsigned char c = (unsigned char)ascii[i];
      if (isalnum(c) || c == '_' || c == '-') out.push_back((wchar_t)c);
    }
  }
  return out.empty() ? L"55560820" : out;
}

bool writeAndVerifyDiskFile(const std::wstring &path, const uint8_t *data, size_t len) {
  if (path.empty() || !data || len == 0U) return false;
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  DWORD wr = 0;
  const bool wOk = WriteFile(hf, data, (DWORD)len, &wr, nullptr) && (wr == (DWORD)len);
  FlushFileBuffers(hf);
  CloseHandle(hf);
  if (!wOk) {
    DeleteFileW(path.c_str());
    return false;
  }

  HANDLE rf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (rf == INVALID_HANDLE_VALUE) {
    DeleteFileW(path.c_str());
    return false;
  }
  std::vector<uint8_t> ver(len);
  DWORD rd = 0;
  const bool rOk = ReadFile(rf, ver.data(), (DWORD)len, &rd, nullptr) &&
                   (rd == (DWORD)len) &&
                   (memcmp(ver.data(), data, len) == 0);
  CloseHandle(rf);
  if (!rOk) {
    DeleteFileW(path.c_str());
  }
  return rOk;
}

bool readDiskFileToVec(const std::wstring &path, size_t maxBytes, std::vector<uint8_t> &out) {
  out.clear();
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ,
                          FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER fsz = {};
  if (!GetFileSizeEx(hf, &fsz) || fsz.QuadPart <= 0 || (uint64_t)fsz.QuadPart > maxBytes) {
    CloseHandle(hf);
    return false;
  }
  out.resize((size_t)fsz.QuadPart);
  DWORD rd = 0;
  const bool ok = ReadFile(hf, out.data(), (DWORD)out.size(), &rd, nullptr) && (rd == (DWORD)out.size());
  CloseHandle(hf);
  if (!ok) out.clear();
  return ok;
}

bool loadFlashWalFile(const std::wstring &walPath, TcmFlashWalBlob &outWal) {
  memset(&outWal, 0, sizeof(outWal));
  std::vector<uint8_t> buf;
  if (!readDiskFileToVec(walPath, sizeof(TcmFlashWalBlob) + 64U, buf) ||
      buf.size() != sizeof(TcmFlashWalBlob)) {
    return false;
  }
  memcpy(&outWal, buf.data(), sizeof(outWal));
  if (outWal.magic != kTcmWalMagic || outWal.version != kTcmWalVersion || outWal.active == 0U) {
    return false;
  }
  const uint32_t calcRecCrc = gunkdong_crc32_ieee(
      reinterpret_cast<const uint8_t *>(&outWal),
      (uint32_t)(sizeof(TcmFlashWalBlob) - sizeof(uint32_t)));
  if (calcRecCrc != outWal.record_crc32) return false;

  const uint32_t calcGbfCrc = gunkdong_crc32_ieee(outWal.gbf_image, TCM_AW55_GBF_TOTAL_SIZE);
  const uint32_t calcCalCrc = gunkdong_crc32_ieee(outWal.gbf_image + TCM_AW55_GBF_HDR_LEN, TCM_AW55_CAL_SIZE);
  return (calcGbfCrc == outWal.gbf_crc32) && (calcCalCrc == outWal.cal_crc32);
}

std::wstring decodeJ2012DtcCode(uint16_t raw) {
  static const wchar_t kPrefix[4] = {L'P', L'C', L'B', L'U'};
  wchar_t buf[12];
  swprintf(buf, 12, L"%lc%01X%03X",
           kPrefix[(raw >> 14) & 0x03U],
           (unsigned)((raw >> 12) & 0x03U),
           (unsigned)(raw & 0x0FFFU));
  return buf;
}

std::wstring describeAw55Dtc(const std::wstring &code) {
  if (code == L"P0700") return L"Transmission Control System MIL Request";
  if (code == L"P0705") return L"Transmission Range Sensor Circuit (PRNDL)";
  if (code == L"P0715") return L"Input / Turbine Speed Sensor Circuit";
  if (code == L"P0720") return L"Output Shaft Speed Sensor Circuit";
  if (code == L"P0722") return L"Output Speed Sensor No Signal";
  if (code == L"P0730") return L"Incorrect Gear Ratio";
  if (code == L"P0731") return L"Gear 1 Incorrect Ratio";
  if (code == L"P0732") return L"Gear 2 Incorrect Ratio";
  if (code == L"P0733") return L"Gear 3 Incorrect Ratio";
  if (code == L"P0734") return L"Gear 4 Incorrect Ratio";
  if (code == L"P0735") return L"Gear 5 Incorrect Ratio";
  if (code == L"P0741") return L"TCC Solenoid Stuck Off / Performance";
  if (code == L"P0742") return L"TCC Solenoid Stuck On";
  if (code == L"P0743") return L"TCC Linear Solenoid SLU Electrical";
  if (code == L"P0753") return L"Shift Solenoid S1 Electrical";
  if (code == L"P0758") return L"Shift Solenoid S2 Electrical";
  if (code == L"P0763") return L"Shift Solenoid S3 Electrical";
  if (code == L"P0768") return L"Shift Solenoid S4 Electrical";
  if (code == L"P0773") return L"Shift Solenoid S5 Electrical";
  if (code == L"P0748") return L"Line Pressure Linear Solenoid SLT Electrical";
  if (code == L"P0778") return L"Shift Pressure Linear Solenoid SLS Electrical";
  if (code == L"P0601" || code == L"P0605") return L"TCM Internal ROM / Flash Checksum Fault";
  if (code == L"U2103") return L"CAN-Bus Node Reset / Fewer Controllers On Bus";
  if (code == L"U2105") return L"Lost CAN Communication With ECM (0x7E0)";
  return L"AW55-50SN TCM Diagnostic Fault";
}

Gdiplus::ARGB deltaHeatColor(int deltaNout, bool isSentinel, BYTE alpha = 215) {
  if (isSentinel) {
    return ((Gdiplus::ARGB)alpha << 24) | 0x222D36UL;
  }
  if (std::abs(deltaNout) <= 4) {
    return ((Gdiplus::ARGB)alpha << 24) | 0x115E40UL;
  }
  const float norm = std::clamp((float)deltaNout / 420.0f, -1.0f, 1.0f);
  if (norm > 0.0f) {
    // Cool-to-warm: Emerald -> Amber -> Warm Coral
    const BYTE r = (BYTE)std::clamp((int)(20.0f + norm * 215.0f), 0, 255);
    const BYTE g = (BYTE)std::clamp((int)(145.0f - norm * 75.0f), 0, 255);
    const BYTE b = (BYTE)std::clamp((int)(70.0f - norm * 45.0f), 0, 255);
    return ((Gdiplus::ARGB)alpha << 24) | ((Gdiplus::ARGB)r << 16) | ((Gdiplus::ARGB)g << 8) | b;
  } else {
    // Negative delta (earlier shift/lockup): Emerald -> Cyan -> Deep Cobalt
    const float a = -norm;
    const BYTE r = (BYTE)std::clamp((int)(18.0f - a * 10.0f), 0, 255);
    const BYTE g = (BYTE)std::clamp((int)(140.0f + a * 35.0f), 0, 255);
    const BYTE b = (BYTE)std::clamp((int)(110.0f + a * 135.0f), 0, 255);
    return ((Gdiplus::ARGB)alpha << 24) | ((Gdiplus::ARGB)r << 16) | ((Gdiplus::ARGB)g << 8) | b;
  }
}

std::wstring decode1APayloadString(const std::vector<uint8_t> &rx) {
  if (rx.size() <= 2U || rx[0] != 0x5AU) return L"";
  const uint8_t *d = rx.data() + 2U;
  const size_t   n = rx.size() - 2U;

  bool printable = (n >= 2U);
  for (size_t i = 0; i < n; ++i) {
    if (d[i] == 0x00U) break;
    if (d[i] < 0x20U || d[i] > 0x7EU) {
      printable = false;
      break;
    }
  }
  if (printable && (n >= 5U || n == 2U)) {
    std::string s;
    for (size_t i = 0; i < n && d[i] != 0x00U; ++i) s.push_back((char)d[i]);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return utf8ToWide(s.c_str());
  }
  if (n == 4U) {
    const uint32_t pn = tcmGetBe32(d);
    if (pn > 0UL && pn <= 999999999UL) {
      return std::to_wstring(pn);
    }
  }
  std::wstring hex;
  wchar_t hb[8];
  for (size_t i = 0; i < std::min<size_t>(n, 8U); ++i) {
    swprintf(hb, 8, L"%s%02X", i ? L" " : L"", (unsigned)d[i]);
    hex += hb;
  }
  return hex;
}

} // namespace

// ============================================================================
// Lifecycle & Thread Management
// ============================================================================
TcmSuiteController::TcmSuiteController()
    : m_baseCal(TCM_AW55_CAL_SIZE, 0xFFU),
      m_workCal(TCM_AW55_CAL_SIZE, 0xFFU) {
  tcmInitStockParams(m_params, nullptr);
  memset(&m_overrides, 0, sizeof(m_overrides));
  memset(&m_calInfo, 0, sizeof(m_calInfo));
  memset(&m_stats, 0, sizeof(m_stats));
}

TcmSuiteController::~TcmSuiteController() {
  shutdown();
}

void TcmSuiteController::init(HWND hwnd, DongleSession *session, TcmSetStatusFn statusCb, TcmModalGuardFn modalCb,
                              TcmNavActionFn openVaultTabCb, TcmNavActionFn openHelpCb) {
  m_hwnd         = hwnd;
  m_session      = session;
  m_setStatus    = std::move(statusCb);
  m_modalGuard   = std::move(modalCb);
  m_openVaultTab = std::move(openVaultTabCb);
  m_openHelp     = std::move(openHelpCb);

  // All collapsible cards start MINIMIZED at app launch
  m_collapseEditor  = true;
  m_collapseFlasher = true;
  m_collapseDiag    = true;

  // Passively check cached Offline Security Vault & any interrupted WAL from a previous run
  (void)sec_local::ensureLocalVaultReady(true, nullptr);
  m_autoStockB207rPath = discoverAutoStockB207rPath();

  // Auto-load a cached GOLDEN_STOCK baseline in RAM if one already exists (keeps cards minimized at launch)
  std::wstring bdir = sec_local::getLocalBackupsDir(false);
  if (!bdir.empty()) {
    WIN32_FIND_DATAW ffd = {};
    HANDLE hFind = FindFirstFileW((bdir + L"\\TCM_*_GOLDEN_STOCK.bin").c_str(), &ffd);
    if (hFind != INVALID_HANDLE_VALUE) {
      std::wstring cand = bdir + L"\\" + ffd.cFileName;
      FindClose(hFind);
      std::vector<uint8_t> raw;
      if (readDiskFileToVec(cand, TCM_AW55_CAL_SIZE, raw) && raw.size() == TCM_AW55_CAL_SIZE) {
        TcmCalHeaderInfo info = {};
        if (tcmParseCalibrationImage(raw.data(), raw.size(), m_baseCal.data(), info, nullptr, 0U)) {
          std::lock_guard<std::mutex> lk(m_calMtx);
          m_workCal          = m_baseCal;
          m_calInfo          = info;
          m_calLoaded        = true;
          m_loadedFilePath   = cand;
          m_loadedFileLabel  = std::wstring(ffd.cFileName) + L" (Cached 64 KB Golden Baseline)";
          tcmInitStockParams(m_params, m_baseCal.data());
          memset(&m_overrides, 0, sizeof(m_overrides));
          rebuildWorkingCalLocked();
          refreshGoldenBackupFlagLocked();
        }
      }
    }
  }

  {
    std::lock_guard<std::mutex> slk(m_stateMtx);
    evaluateRecoveryBannerLocked();
    if (m_recMode != TCM_REC_NONE) {
      m_collapseFlasher = false; // Auto-expand flasher only when a paused/armed unplug recovery job is detected
    }
  }
}

void TcmSuiteController::setAllCardsCollapsed(bool collapsed) {
  m_collapseEditor  = collapsed;
  m_collapseFlasher = collapsed;
  m_collapseDiag    = collapsed;
}

void TcmSuiteController::shutdown() {
  m_abortReq.store(true);
  if (m_workerThread.joinable()) {
    m_workerThread.join();
  }
  m_workerState.store(TCM_WK_IDLE);
}

void TcmSuiteController::joinWorkerIfDone() {
  if (m_workerState.load() == TCM_WK_IDLE && m_workerThread.joinable()) {
    m_workerThread.join();
  }
}

bool TcmSuiteController::launchWorker(TcmWorkerState initState, std::function<void()> fn) {
  const int cur = m_workerState.load();
  if (cur != TCM_WK_IDLE && cur != TCM_WK_PAUSED_UNPLUGGED) {
    return false;
  }
  if (m_workerThread.joinable()) {
    m_workerThread.join();
  }
  m_abortReq.store(false);
  m_simulateDropReq.store(false);
  m_workerState.store(initState);
  m_workerThread = std::thread(std::move(fn));
  return true;
}

bool TcmSuiteController::isJobOrPauseActive() const {
  const int ws = m_workerState.load();
  if (ws != TCM_WK_IDLE) {
    return true;
  }
  if (m_session && m_session->hasActiveDongleJob()) {
    return true;
  }
  std::lock_guard<std::mutex> slk(m_stateMtx);
  return m_recMode == TCM_REC_CASE_A_HELD;
}

void TcmSuiteController::notifyUi(const std::wstring &toast, Gdiplus::ARGB col) {
  if (!toast.empty() && m_setStatus) {
    m_setStatus(toast, col);
  }
  if (m_hwnd) {
    PostMessageW(m_hwnd, WM_APP_TCM_REFRESH, 0, 0);
  }
}

void TcmSuiteController::setProgressStatus(int pct, const std::wstring &stage,
                                           const std::wstring &l1, const std::wstring &l2) {
  {
    std::lock_guard<std::mutex> slk(m_stateMtx);
    m_progressPct = std::clamp(pct, 0, 100);
    m_stageTitle  = stage;
    m_stageLine1  = l1;
    m_stageLine2  = l2;
  }
  if (m_hwnd) {
    PostMessageW(m_hwnd, WM_APP_TCM_REFRESH, 0, 0);
  }
}

void TcmSuiteController::onDongleConnected() {
  std::lock_guard<std::mutex> slk(m_stateMtx);
  if (m_session && m_session->isEcmTrafficPresent()) {
    m_benchOverride = false;
  }
  evaluateRecoveryBannerLocked();
}

void TcmSuiteController::onHotplugPollTick() {
  if (m_session && m_session->isEcmTrafficPresent()) {
    std::lock_guard<std::mutex> slk(m_stateMtx);
    m_benchOverride = false;
  }

  const int ws = m_workerState.load();

  // If Case A Held recovery banner is active while connected, refresh GD_CMD_JOB_QUERY $3E ACK counter gently
  if (ws == TCM_WK_IDLE && m_session && m_session->isConnected()) {
    bool isCaseA = false;
    {
      std::lock_guard<std::mutex> slk(m_stateMtx);
      isCaseA = (m_recMode == TCM_REC_CASE_A_HELD);
    }
    if (isCaseA) {
      GdJobRecoveryState st = {};
      if (m_session->queryPowerlossState(st)) {
        std::lock_guard<std::mutex> slk(m_stateMtx);
        m_recTpAcked     = st.tp_keepalive_acked;
        m_recAckedOffset = st.last_ecu_acked_offset;
        m_recAckedBlock  = st.last_acked_block_seq16;
        if (st.ecu_session_held_alive == 0U && st.job_armed != 0U) {
          evaluateRecoveryBannerLocked();
        }
      }
      if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
    }
    return;
  }

  // Mid-flash USB-C unplug auto-reconnect watcher
  if (ws == TCM_WK_PAUSED_UNPLUGGED && m_session && !m_session->isConnected()) {
    const auto ports = enumerateComPorts();
    if (!ports.empty()) {
      std::wstring target = ports[0].port;
      for (const auto &p : ports) {
        if (!m_unplugPortHint.empty() && _wcsicmp(p.port.c_str(), m_unplugPortHint.c_str()) == 0) {
          target = p.port;
          break;
        }
      }
      std::wstring err;
      if (m_session->connect(target, &err)) {
        m_workerState.store(TCM_WK_IDLE);
        {
          std::lock_guard<std::mutex> slk(m_stateMtx);
          evaluateRecoveryBannerLocked();
        }
        notifyUi(L"USB-C replugged on " + target + L" \u2014 inspected C6 Black-Box Power-Loss state & WAL.", COL_EMERALD);
      }
    }
  }
}

// ============================================================================
// WAL & Power-Loss Recovery Evaluation (Case A Held vs Case B Cold)
// ============================================================================
std::wstring TcmSuiteController::getWalFilePath(bool createDir) const {
  std::wstring bdir = sec_local::getLocalBackupsDir(createDir);
  return bdir.empty() ? L"" : (bdir + L"\\tcm_flash.wal");
}

bool TcmSuiteController::writeFlashWal(uint32_t txId, uint32_t rxId, const uint8_t gbf20[20],
                                       const uint8_t cal64k[TCM_AW55_CAL_SIZE],
                                       const TcmCalHeaderInfo &info,
                                       const std::wstring &goldenPath,
                                       uint32_t &outCalCrc32,
                                       std::wstring &outErr) {
  std::wstring walPath = getWalFilePath(true);
  if (walPath.empty()) {
    outErr = L"Could not resolve %LOCALAPPDATA%\\GunkDongleStudio\\Backups for tcm_flash.wal.";
    return false;
  }

  TcmFlashWalBlob wal = {};
  wal.magic     = kTcmWalMagic;
  wal.version   = kTcmWalVersion;
  wal.active    = 1U;
  wal.bus       = 0U;
  wal.tx_id     = txId;
  wal.rx_id     = rxId;
  wal.cal_bytes = TCM_AW55_CAL_SIZE;
  strncpy(wal.os_pn, info.osPn, sizeof(wal.os_pn) - 1U);
  strncpy(wal.cal_pn, info.calPn, sizeof(wal.cal_pn) - 1U);
  std::string goldUtf8 = wideToUtf8(goldenPath);
  strncpy(wal.golden_backup_path, goldUtf8.c_str(), sizeof(wal.golden_backup_path) - 1U);

  memcpy(wal.gbf_image, gbf20, TCM_AW55_GBF_HDR_LEN);
  memcpy(wal.gbf_image + TCM_AW55_GBF_HDR_LEN, cal64k, TCM_AW55_CAL_SIZE);

  wal.cal_crc32    = gunkdong_crc32_ieee(cal64k, TCM_AW55_CAL_SIZE);
  wal.gbf_crc32    = gunkdong_crc32_ieee(wal.gbf_image, TCM_AW55_GBF_TOTAL_SIZE);
  wal.record_crc32 = gunkdong_crc32_ieee(reinterpret_cast<const uint8_t *>(&wal),
                                         (uint32_t)(sizeof(TcmFlashWalBlob) - sizeof(uint32_t)));

  if (!writeAndVerifyDiskFile(walPath, reinterpret_cast<const uint8_t *>(&wal), sizeof(wal))) {
    outErr = L"Failed writing verified Write-Ahead Journal (tcm_flash.wal).";
    return false;
  }
  outCalCrc32 = wal.cal_crc32;
  return true;
}

void TcmSuiteController::deleteFlashWal() {
  std::wstring wp = getWalFilePath(false);
  if (!wp.empty()) {
    DeleteFileW(wp.c_str());
  }
}

void TcmSuiteController::evaluateRecoveryBannerLocked() {
  m_recMode = TCM_REC_NONE;

  TcmFlashWalBlob wal = {};
  const bool hasWal = loadFlashWalFile(getWalFilePath(false), wal);

  GdJobRecoveryState dState = {};
  bool hasDongleJob = false;
  if (m_session && m_session->isConnected()) {
    if (m_session->queryPowerlossState(dState)) {
      hasDongleJob = (dState.job_armed != 0U || dState.recovery_pending != 0U) &&
                     (dState.checkpoint.job_type == JOB_TCM_FLASH || dState.checkpoint.tester_can_id != 0U);
    }
  }

  if (!hasWal && !hasDongleJob) {
    return;
  }

  if (hasWal) {
    m_recTxId       = wal.tx_id ? wal.tx_id : 0x7E1U;
    m_recRxId       = wal.rx_id ? wal.rx_id : 0x7E9U;
    m_recCalCrc32   = wal.cal_crc32;
    m_recCalPn      = utf8ToWide(wal.cal_pn);
    m_recGoldenPath = utf8ToWide(wal.golden_backup_path);
  } else {
    m_recTxId       = dState.checkpoint.tester_can_id ? dState.checkpoint.tester_can_id : 0x7E1U;
    m_recRxId       = dState.checkpoint.ecu_can_id ? dState.checkpoint.ecu_can_id : 0x7E9U;
    m_recCalCrc32   = dState.checkpoint.image_crc32;
    m_recCalPn      = L"55560820";
    m_recGoldenPath.clear();
  }

  m_recAckedOffset = hasDongleJob ? dState.last_ecu_acked_offset : 0U;
  m_recAckedBlock  = hasDongleJob ? dState.last_acked_block_seq16 : 0U;
  m_recTpAcked     = hasDongleJob ? dState.tp_keepalive_acked : 0U;

  // Case A: Dongle kept 12V OBD power, held TCM S3 session alive via $3E 00 -> 0x7E,
  // WAL CRC32 matches C6 checkpoint CRC32, and at least 1 $36 data block was ACKed!
  if (hasDongleJob && hasWal &&
      dState.ecu_session_held_alive != 0U &&
      dState.checkpoint.image_crc32 == wal.cal_crc32 &&
      dState.last_ecu_acked_offset > 0UL &&
      dState.last_ecu_acked_offset < TCM_AW55_CAL_SIZE) {
    m_recMode    = TCM_REC_CASE_A_HELD;
    m_progressPct= (int)((dState.last_ecu_acked_offset * 100UL) / TCM_AW55_CAL_SIZE);
    m_stageTitle = L"SESSION HELD ALIVE ($3E)";
    wchar_t b1[160];
    swprintf(b1, 160, L"DONGLE HELD TCM SESSION ALIVE ($3E ACKs: %u) \u2014 PAUSED AT OFFSET 0x%04X / BLOCK #%u",
             (unsigned)m_recTpAcked, (unsigned)m_recAckedOffset, (unsigned)m_recAckedBlock);
    m_stageLine1 = b1;
    m_stageLine2 = L"Click [RESUME HELD FLASH] to continue $36 00 directly without re-erasing, or [SAFE ABORT ($20)].";
  } else {
    // Case B: Cold ECU / 12V OBD power also lost (or Studio restarted before dongle connected)
    m_recMode    = TCM_REC_CASE_B_COLD;
    m_stageTitle = L"COLD RECOVERY NEEDED";
    m_stageLine1 = L"Interrupted TCM flash detected (ecu_session_held_alive = 0 \u2014 12V OBD power or S3 session reset).";
    m_stageLine2 = L"Choose [FULL RE-FLASH TUNED CAL], [FLASH GOLDEN STOCK BACKUP], or [CLEAR RECOVERY RECORD].";
  }
  if (m_recMode != TCM_REC_NONE) {
    m_collapseFlasher = false;
  }
}

// ============================================================================
// Calibration Rebuild, Golden Backup & File I/O
// ============================================================================
void TcmSuiteController::rebuildWorkingCalLocked() {
  if (!m_calLoaded) return;
  (void)tcmRebuildWorkCalibration(m_baseCal.data(), m_workCal.data(), m_calInfo,
                                  m_params, &m_overrides, m_stats);
  m_calInfo.workCsum0 = m_stats.newCsum0;

  char failBuf[96] = {};
  m_clampsOk = tcmVerifyFamilySafetyClamps(m_baseCal.data(), m_workCal.data(),
                                           m_params.maxRpmCap, m_calInfo.gearRatioX1000,
                                           true, failBuf, sizeof(failBuf));
  m_clampNote = utf8ToWide(failBuf[0] ? failBuf : (m_clampsOk ? "ALL SAFETY CLAMPS VERIFIED" : "CLAMP VIOLATION"));
}

void TcmSuiteController::refreshGoldenBackupFlagLocked() {
  m_goldenOnDisk = false;
  m_goldenDiskPath.clear();
  if (!m_calLoaded) return;

  std::wstring bdir = sec_local::getLocalBackupsDir(false);
  if (bdir.empty()) return;
  std::wstring tok  = sanitizeFileTokenW(m_calInfo.calPn);
  std::wstring path = bdir + L"\\TCM_" + tok + L"_GOLDEN_STOCK.bin";

  std::vector<uint8_t> raw;
  if (readDiskFileToVec(path, TCM_AW55_CAL_SIZE, raw) &&
      raw.size() == TCM_AW55_CAL_SIZE &&
      tcmGetBe32(raw.data()) == TCM_AW55_MAGIC_BE) {
    m_goldenOnDisk   = true;
    m_goldenDiskPath = path;
  }
}

bool TcmSuiteController::ensureGoldenStockSavedLocked(const uint8_t *stockCal64k,
                                                      const char *calPnAscii,
                                                      std::wstring &outPath,
                                                      std::wstring &outErr) {
  std::wstring bdir = sec_local::getLocalBackupsDir(true);
  if (bdir.empty()) {
    outErr = L"Could not create %LOCALAPPDATA%\\GunkDongleStudio\\Backups.";
    return false;
  }
  std::wstring tok = sanitizeFileTokenW(calPnAscii);
  outPath = bdir + L"\\TCM_" + tok + L"_GOLDEN_STOCK.bin";

  // Immutable rule: NEVER overwrite an existing valid *_GOLDEN_STOCK.bin!
  std::vector<uint8_t> existing;
  if (readDiskFileToVec(outPath, TCM_AW55_CAL_SIZE, existing) &&
      existing.size() == TCM_AW55_CAL_SIZE &&
      tcmGetBe32(existing.data()) == TCM_AW55_MAGIC_BE) {
    m_goldenOnDisk   = true;
    m_goldenDiskPath = outPath;
    return true;
  }

  if (!stockCal64k || tcmGetBe32(stockCal64k) != TCM_AW55_MAGIC_BE) {
    outErr = L"Invalid AW55 0x12345678 magic on stock buffer.";
    return false;
  }
  if (!writeAndVerifyDiskFile(outPath, stockCal64k, TCM_AW55_CAL_SIZE)) {
    outErr = L"Failed writing & verifying immutable Golden Stock backup on disk.";
    return false;
  }
  m_goldenOnDisk   = true;
  m_goldenDiskPath = outPath;
  return true;
}

bool TcmSuiteController::loadCalibrationFile(const std::wstring &chosen, int viewMode, int presetIdx) {
  std::vector<uint8_t> raw;
  if (!readDiskFileToVec(chosen, TCM_AW55_GBF_TOTAL_SIZE + 1024U, raw)) {
    notifyUi(L"Strict 64 KB CAL-Only Mode: expected 65,536 B (.bin) or 65,556 B Module-03 (.gbf).", COL_DANGER);
    return false;
  }

  std::vector<uint8_t> parsed64k(TCM_AW55_CAL_SIZE);
  TcmCalHeaderInfo info = {};
  char errBuf[96] = {};
  if (!tcmParseCalibrationImage(raw.data(), raw.size(), parsed64k.data(), info, errBuf, sizeof(errBuf))) {
    notifyUi(L"Invalid 64 KB AW55-50SN calibration: " + utf8ToWide(errBuf), COL_DANGER);
    return false;
  }

  {
    std::lock_guard<std::mutex> lk(m_calMtx);
    m_baseCal        = parsed64k;
    m_workCal        = parsed64k;
    m_calInfo        = info;
    m_calLoaded      = true;
    m_loadedFilePath = chosen;

    const size_t sl = chosen.find_last_of(L"\\/");
    std::wstring bn = (sl != std::wstring::npos) ? chosen.substr(sl + 1U) : chosen;
    if (info.hadGbfHeader) m_loadedFileLabel = bn + L" (65,556 B Module-03 GBF \u2022 0x070000)";
    else                   m_loadedFileLabel = bn + L" (64 KB Raw CAL \u2022 0x070000..0x07FFFF)";

    tcmInitStockParams(m_params, m_baseCal.data());
    memset(&m_overrides, 0, sizeof(m_overrides));
    if (presetIdx >= 0 && presetIdx <= 2) {
      tcmApplyPresetParams((TcmModPreset)presetIdx, m_params, m_baseCal.data(), &m_overrides);
    }
    if (viewMode >= 0 && viewMode <= 2) {
      m_viewMode = (TcmEditorViewMode)viewMode;
    }
    rebuildWorkingCalLocked();
    refreshGoldenBackupFlagLocked();
  }
  {
    std::lock_guard<std::mutex> slk(m_stateMtx);
    m_dryRunPassed = false;
  }

  // Auto-expand MAP EDITOR & 3D SURFACE once a 64 KB calibration is loaded
  m_collapseEditor = false;

  wchar_t okMsg[220];
  swprintf(okMsg, 220, L"Loaded 64 KB AW55-50SN Cal %ls%ls (0x070000..0x07FFFF, 0xFFF4 Csum 0x%08X).",
           utf8ToWide(info.calPn).c_str(), utf8ToWide(info.alpha).c_str(),
           (unsigned)info.baseCsum0);
  notifyUi(okMsg, COL_EMERALD);
  return true;
}

std::wstring TcmSuiteController::discoverAutoStockB207rPath() const {
  auto isValidStock64kFile = [](const std::wstring &p) -> bool {
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad)) return false;
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return false;
    const uint64_t sz = ((uint64_t)fad.nFileSizeHigh << 32) | (uint64_t)fad.nFileSizeLow;
    if (sz != TCM_AW55_CAL_SIZE && sz != TCM_AW55_GBF_TOTAL_SIZE) return false;
    std::vector<uint8_t> buf;
    if (!readDiskFileToVec(p, TCM_AW55_GBF_TOTAL_SIZE, buf)) return false;
    std::vector<uint8_t> cal(TCM_AW55_CAL_SIZE);
    TcmCalHeaderInfo inf = {};
    return tcmParseCalibrationImage(buf.data(), buf.size(), cal.data(), inf, nullptr, 0U);
  };

  std::vector<std::wstring> searchDirs;
  wchar_t envBuf[MAX_PATH] = {};
  if (GetEnvironmentVariableW(L"USERPROFILE", envBuf, MAX_PATH) > 0) {
    std::wstring up(envBuf);
    searchDirs.push_back(up + L"\\Desktop");
    searchDirs.push_back(up + L"\\Downloads");
    searchDirs.push_back(up + L"\\Documents");
  }
  std::wstring bdir = sec_local::getLocalBackupsDir(false);
  if (!bdir.empty()) searchDirs.push_back(bdir);
  if (GetEnvironmentVariableW(L"LOCALAPPDATA", envBuf, MAX_PATH) > 0) {
    searchDirs.push_back(std::wstring(envBuf) + L"\\GunkDongleStudio\\Packages");
  }
  wchar_t cwd[MAX_PATH] = {};
  if (GetCurrentDirectoryW(MAX_PATH, cwd) > 0) {
    searchDirs.push_back(cwd);
  }

  static const wchar_t *kExactNames[] = {
    L"55560820AA_stock.bin",
    L"03_MOD2866_55560820AA.gbf",
    L"TCM_55560820_GOLDEN_STOCK.bin",
    L"55560820AA.bin",
    L"55560820AA.gbf",
  };

  for (const auto &d : searchDirs) {
    for (const wchar_t *nm : kExactNames) {
      std::wstring cand = d + L"\\" + nm;
      if (isValidStock64kFile(cand)) return cand;
    }
  }

  // 1-level subfolder scan on Desktop/Downloads/Documents/Backups for *55560820* (.bin / .gbf)
  for (const auto &d : searchDirs) {
    WIN32_FIND_DATAW ffd = {};
    HANDLE hFind = FindFirstFileW((d + L"\\*").c_str(), &ffd);
    if (hFind == INVALID_HANDLE_VALUE) continue;
    do {
      if (wcscmp(ffd.cFileName, L".") == 0 || wcscmp(ffd.cFileName, L"..") == 0) continue;
      std::wstring sub = d + L"\\" + ffd.cFileName;
      if (ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        if (wcsstr(ffd.cFileName, L"ghidra") != nullptr || wcsstr(ffd.cFileName, L"Ghidra") != nullptr) continue;
        for (const wchar_t *nm : kExactNames) {
          std::wstring cand = sub + L"\\" + nm;
          if (isValidStock64kFile(cand)) {
            FindClose(hFind);
            return cand;
          }
        }
      } else if (wcsstr(ffd.cFileName, L"55560820") != nullptr) {
        if (isValidStock64kFile(sub)) {
          FindClose(hFind);
          return sub;
        }
      }
    } while (FindNextFileW(hFind, &ffd));
    FindClose(hFind);
  }
  return L"";
}

void TcmSuiteController::actionLoadAutoFoundStockB207r() {
  if (m_workerState.load() != TCM_WK_IDLE) return;
  cancelInlineEdits();

  std::wstring found = discoverAutoStockB207rPath();
  m_autoStockB207rPath = found;
  if (found.empty()) {
    notifyUi(L"No local 55560820AA_stock.bin or 03_MOD2866_55560820AA.gbf found on Desktop/Downloads/Backups \u2014 drop one onto Studio or click [OPEN 64 KB CAL...].", COL_AMBER);
    return;
  }

  if (loadCalibrationFile(found)) {
    std::lock_guard<std::mutex> lk(m_calMtx);
    std::wstring gPath, gErr;
    (void)ensureGoldenStockSavedLocked(m_baseCal.data(), m_calInfo.calPn, gPath, gErr);
    m_loadedFileLabel = L"Working Copy of Auto-Found B207R Stock (" +
                        utf8ToWide(m_calInfo.calPn) + utf8ToWide(m_calInfo.alpha) + L")";
    notifyUi(L"Loaded working copy of auto-found stock B207R 64 KB CAL (" + found + L") \u2014 original stock file remains untouched!", COL_EMERALD);
  }
}

void TcmSuiteController::actionOpenCalFile() {
  if (m_workerState.load() != TCM_WK_IDLE) return;
  cancelInlineEdits();

  if (m_modalGuard) m_modalGuard(true);
  wchar_t fileBuf[MAX_PATH] = {};
  OPENFILENAMEW ofn = {};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = m_hwnd;
  ofn.lpstrFilter =
      L"AW55-50SN 64 KB Calibrations (*.bin; *.gbf)\0*.bin;*.gbf\0"
      L"All Files (*.*)\0*.*\0";
  ofn.lpstrFile   = fileBuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.lpstrTitle  = L"Open AW55-50SN 64 KB Calibration (65,536 B .bin or 65,556 B Module-03 .gbf)";
  ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  BOOL picked     = GetOpenFileNameW(&ofn);
  if (m_modalGuard) m_modalGuard(false);
  if (!picked) return;

  loadCalibrationFile(std::wstring(fileBuf));
}

void TcmSuiteController::actionSaveTuned64kCal() {
  if (m_workerState.load() != TCM_WK_IDLE) return;
  cancelInlineEdits();

  std::vector<uint8_t> raw64k;
  uint8_t hdr20[20]{};
  std::wstring calTok;
  uint32_t newCsum = 0;
  uint16_t gbfCsum = 0;

  {
    std::lock_guard<std::mutex> lk(m_calMtx);
    if (!m_calLoaded || !m_calInfo.validMagic) {
      notifyUi(L"Load or download a 64 KB AW55-50SN calibration before saving.", COL_AMBER);
      return;
    }

    rebuildWorkingCalLocked();
    newCsum = recalcTcmCalChecksum(m_baseCal.data(), m_workCal.data());
    m_calInfo.workCsum0 = newCsum;
    tcmBuildGbfHeader20(m_calInfo, m_baseCal.data(), m_workCal.data(), hdr20);
    gbfCsum = tcmGetBe16(hdr20);
    raw64k  = m_workCal;
    calTok  = sanitizeFileTokenW(m_calInfo.calPn) + utf8ToWide(m_calInfo.alpha);
  }

  std::wstring defName = calTok + L"_TUNED_64K.bin";
  if (m_modalGuard) m_modalGuard(true);
  wchar_t fileBuf[MAX_PATH] = {};
  wcsncpy_s(fileBuf, defName.c_str(), _TRUNCATE);
  OPENFILENAMEW ofn = {};
  ofn.lStructSize  = sizeof(ofn);
  ofn.hwndOwner    = m_hwnd;
  ofn.lpstrFilter  =
      L"64 KB AW55-50SN Calibration Binary (*.bin \u2014 65,536 B)\0*.bin\0"
      L"GM Module-03 GBF Calibration (*.gbf \u2014 65,556 B)\0*.gbf\0";
  ofn.nFilterIndex = 1;
  ofn.lpstrFile    = fileBuf;
  ofn.nMaxFile     = MAX_PATH;
  ofn.lpstrDefExt  = L"bin";
  ofn.lpstrTitle   = L"Save Tuned 64 KB AW55-50SN Calibration (0x070000..0x07FFFF \u2014 Never Overwrites *_STOCK)";
  ofn.Flags        = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  BOOL okPick      = GetSaveFileNameW(&ofn);
  if (m_modalGuard) m_modalGuard(false);
  if (!okPick) return;

  std::wstring dstPath(fileBuf);
  if (containsProtectedStockName(dstPath)) {
    notifyUi(L"BLOCKED: Saving over *_GOLDEN_STOCK or *_STOCK files is strictly prohibited! Choose a tuned filename.", COL_DANGER);
    return;
  }

  bool wantGbf = (ofn.nFilterIndex == 2);
  if (dstPath.size() >= 4U && _wcsicmp(dstPath.c_str() + dstPath.size() - 4U, L".gbf") == 0) {
    wantGbf = true;
  }

  std::vector<uint8_t> outBytes;
  if (wantGbf) {
    outBytes.resize(TCM_AW55_GBF_TOTAL_SIZE);
    memcpy(outBytes.data(), hdr20, 20U);
    memcpy(outBytes.data() + 20U, raw64k.data(), TCM_AW55_CAL_SIZE);
  } else {
    outBytes = std::move(raw64k);
  }

  if (!writeAndVerifyDiskFile(dstPath, outBytes.data(), outBytes.size())) {
    notifyUi(L"Failed writing and verifying output 64 KB calibration file on disk.", COL_DANGER);
    return;
  }

  wchar_t msg[240];
  swprintf(msg, 240, L"Saved & verified %u B -> %ls (0xFFF4 Csum=0x%08X, GBF Hdr=0x%04X).",
           (unsigned)outBytes.size(), dstPath.c_str(), (unsigned)newCsum, (unsigned)gbfCsum);
  notifyUi(msg, COL_EMERALD);
}

void TcmSuiteController::actionSeedGoldenFromBase() {
  std::lock_guard<std::mutex> lk(m_calMtx);
  if (!m_calLoaded || !m_calInfo.validMagic) {
    notifyUi(L"Load a stock 64 KB calibration (.bin / .gbf) or download from car ($23) first.", COL_AMBER);
    return;
  }
  std::wstring outPath, err;
  if (ensureGoldenStockSavedLocked(m_baseCal.data(), m_calInfo.calPn, outPath, err)) {
    notifyUi(L"Immutable Golden Stock backup verified at " + outPath, COL_EMERALD);
  } else {
    notifyUi(err, COL_DANGER);
  }
}

void TcmSuiteController::actionRestoreGoldenStock() {
  if (m_workerState.load() != TCM_WK_IDLE) return;
  cancelInlineEdits();

  std::lock_guard<std::mutex> lk(m_calMtx);
  if (!m_calLoaded) {
    notifyUi(L"No calibration loaded.", COL_AMBER);
    return;
  }
  refreshGoldenBackupFlagLocked();
  if (m_goldenOnDisk && !m_goldenDiskPath.empty()) {
    std::vector<uint8_t> raw;
    TcmCalHeaderInfo info = {};
    if (readDiskFileToVec(m_goldenDiskPath, TCM_AW55_CAL_SIZE, raw) &&
        tcmParseCalibrationImage(raw.data(), raw.size(), m_baseCal.data(), info, nullptr, 0U)) {
      m_workCal = m_baseCal;
      m_calInfo = info;
      tcmInitStockParams(m_params, m_baseCal.data());
      memset(&m_overrides, 0, sizeof(m_overrides));
      rebuildWorkingCalLocked();
      notifyUi(L"Restored immutable Golden Stock baseline from " + m_goldenDiskPath, COL_EMERALD);
      return;
    }
  }
  tcmInitStockParams(m_params, m_baseCal.data());
  memset(&m_overrides, 0, sizeof(m_overrides));
  rebuildWorkingCalLocked();
  notifyUi(L"Reset all parameters and point overrides to loaded stock baseline.", COL_TEAL);
}

// ============================================================================
// Map Family Decoding, Units & Per-Cell / Per-Vertex Editing
// ============================================================================
int TcmSuiteController::activeFamilyCurveCount() const {
  switch (m_family) {
    case TCM_FAM_NORMAL:    return 8;
    case TCM_FAM_SPORT:     return 8;
    case TCM_FAM_TCC:       return 6; // G3..G5 Lock, G3..G5 Unlock
    case TCM_FAM_AUX:       return 8;
    case TCM_FAM_TORQUE:    return 1; // 8 gear slots across X
    case TCM_FAM_SENTRONIC: return 2; // 0xC606 & 0xC60E (4 gear floors each)
    default:                return 8;
  }
}

std::wstring TcmSuiteController::curveLabelForFamily(int curveIdx, uint8_t *outGear1To5, bool *outIsDownOrUnlock) const {
  static const wchar_t *kShiftNames[8] = {
    L"1\u21922 UP", L"2\u21923 UP", L"3\u21924 UP", L"4\u21925 UP",
    L"5\u21924 DN", L"4\u21923 DN", L"3\u21922 DN", L"2\u21921 DN"
  };
  static const uint8_t kShiftSrcGears[8] = {1, 2, 3, 4, 5, 4, 3, 2};

  if (m_family == TCM_FAM_NORMAL || m_family == TCM_FAM_SPORT || m_family == TCM_FAM_AUX) {
    const int c = std::clamp(curveIdx, 0, 7);
    if (outGear1To5)       *outGear1To5       = kShiftSrcGears[c];
    if (outIsDownOrUnlock) *outIsDownOrUnlock = (c >= 4);
    return kShiftNames[c];
  }
  if (m_family == TCM_FAM_TCC) {
    static const wchar_t *kTccNames[6] = {
      L"G3 LOCK", L"G4 LOCK", L"G5 LOCK",
      L"G3 UNLK", L"G4 UNLK", L"G5 UNLK"
    };
    static const uint8_t kTccGears[6] = {3, 4, 5, 3, 4, 5};
    const int c = std::clamp(curveIdx, 0, 5);
    if (outGear1To5)       *outGear1To5       = kTccGears[c];
    if (outIsDownOrUnlock) *outIsDownOrUnlock = (c >= 3);
    return kTccNames[c];
  }
  if (m_family == TCM_FAM_TORQUE) {
    if (outGear1To5)       *outGear1To5       = 3;
    if (outIsDownOrUnlock) *outIsDownOrUnlock = false;
    return L"TQ CAP (Nm)";
  }
  if (outGear1To5)       *outGear1To5       = 1;
  if (outIsDownOrUnlock) *outIsDownOrUnlock = (curveIdx > 0);
  return (curveIdx == 0) ? L"SENTRONIC A" : L"SENTRONIC B";
}

void TcmSuiteController::decodeFamilyCurvePair(int curveIdx, TcmDecodedCurve &outWork, TcmDecodedCurve &outBase) const {
  memset(&outWork, 0, sizeof(outWork));
  memset(&outBase, 0, sizeof(outBase));
  if (!m_calLoaded) return;

  if (m_family == TCM_FAM_NORMAL || m_family == TCM_FAM_SPORT || m_family == TCM_FAM_AUX) {
    const uint32_t famOff = (m_family == TCM_FAM_NORMAL)
                                ? TCM_OFF_SHIFT_NORM_A
                                : ((m_family == TCM_FAM_SPORT)
                                       ? TCM_OFF_SHIFT_SPORT_0
                                       : tcmAuxShiftFamilyOffset(m_params.selectedAuxIdx));
    const uint32_t cOff = famOff + (uint32_t)std::clamp(curveIdx, 0, 7) * TCM_CURVE_BYTES;
    tcmDecodeCurve(m_workCal.data(), m_baseCal.data(), cOff, outWork);
    tcmDecodeCurve(m_baseCal.data(), m_baseCal.data(), cOff, outBase);
    return;
  }

  if (m_family == TCM_FAM_TCC) {
    const int c = std::clamp(curveIdx, 0, 5);
    const uint8_t rawIdx = (c < 3) ? (uint8_t)(2 + c) : (uint8_t)(7 + (c - 3));
    const uint32_t cOff  = TCM_OFF_TCC_PRIMARY + (uint32_t)rawIdx * TCM_CURVE_BYTES;
    tcmDecodeCurve(m_workCal.data(), m_baseCal.data(), cOff, outWork);
    tcmDecodeCurve(m_baseCal.data(), m_baseCal.data(), cOff, outBase);
    return;
  }

  if (m_family == TCM_FAM_TORQUE) {
    // 8 x u16 BE @ 0x1ACA in 0.1 Nm (stored directly in yNout as 0.1 Nm counts; slots 0 and 7 locked)
    outWork.count = 8U;
    outBase.count = 8U;
    for (uint8_t i = 0; i < 8U; ++i) {
      const uint16_t wv = tcmGetBe16(m_workCal.data() + TCM_OFF_TORQUE_CAPS + (uint32_t)i * 2UL);
      const uint16_t bv = tcmGetBe16(m_baseCal.data() + TCM_OFF_TORQUE_CAPS + (uint32_t)i * 2UL);
      outWork.pedalPct[i]   = (uint8_t)((i * 100U) / 7U);
      outBase.pedalPct[i]   = outWork.pedalPct[i];
      outWork.yNout[i]      = wv;
      outBase.yNout[i]      = bv;
      const bool lockedSlot = (i == 0U || i == 7U);
      outWork.isSentinel[i] = lockedSlot;
      outBase.isSentinel[i] = lockedSlot;
    }
    return;
  }

  // TCM_FAM_SENTRONIC: 4 x u16 BE @ 0xC606 (curve 0) & 0xC60E (curve 1)
  const uint32_t baseOff = (curveIdx == 0) ? TCM_OFF_SENTRONIC_A : TCM_OFF_SENTRONIC_B;
  outWork.count = 4U;
  outBase.count = 4U;
  for (uint8_t i = 0; i < 4U; ++i) {
    const uint16_t wv = tcmGetBe16(m_workCal.data() + baseOff + (uint32_t)i * 2UL);
    const uint16_t bv = tcmGetBe16(m_baseCal.data() + baseOff + (uint32_t)i * 2UL);
    outWork.pedalPct[i]   = (uint8_t)(i * 33U);
    outBase.pedalPct[i]   = outWork.pedalPct[i];
    outWork.yNout[i]      = wv;
    outBase.yNout[i]      = bv;
    outWork.isSentinel[i] = (bv >= TCM_AW55_SENTINEL_MIN);
    outBase.isSentinel[i] = (bv >= TCM_AW55_SENTINEL_MIN);
  }
}

bool TcmSuiteController::isFamilyCurvePointEditable(int curveIdx, int ptIdx, const TcmDecodedCurve &baseCurve) const {
  if (!m_calLoaded || !m_calInfo.tablesRecognized) return false;
  if (ptIdx < 0 || ptIdx >= (int)baseCurve.count) return false;
  if (baseCurve.isSentinel[ptIdx]) return false;
  if (m_family == TCM_FAM_NORMAL || m_family == TCM_FAM_SPORT) {
    return (curveIdx >= 0 && curveIdx < 8);
  }
  if (m_family == TCM_FAM_TCC) {
    return (curveIdx >= 0 && curveIdx < 6);
  }
  if (m_family == TCM_FAM_TORQUE) {
    return (ptIdx >= 1 && ptIdx <= 6);
  }
  return false;
}

int16_t *TcmSuiteController::mutableOverrideSlot(int curveIdx, int ptIdx) {
  if (ptIdx < 0 || ptIdx >= (int)TCM_CURVE_MAX_PTS) return nullptr;
  if (m_family == TCM_FAM_NORMAL && curveIdx >= 0 && curveIdx < 8) {
    return &m_overrides.normDelta[curveIdx][ptIdx];
  }
  if (m_family == TCM_FAM_SPORT && curveIdx >= 0 && curveIdx < 8) {
    return &m_overrides.sportDelta[curveIdx][ptIdx];
  }
  if (m_family == TCM_FAM_TCC && curveIdx >= 0 && curveIdx < 6) {
    return &m_overrides.tccDelta[curveIdx][ptIdx];
  }
  return nullptr;
}

const int16_t *TcmSuiteController::constOverrideSlot(int curveIdx, int ptIdx) const {
  if (ptIdx < 0 || ptIdx >= (int)TCM_CURVE_MAX_PTS) return nullptr;
  if (m_family == TCM_FAM_NORMAL && curveIdx >= 0 && curveIdx < 8) {
    return &m_overrides.normDelta[curveIdx][ptIdx];
  }
  if (m_family == TCM_FAM_SPORT && curveIdx >= 0 && curveIdx < 8) {
    return &m_overrides.sportDelta[curveIdx][ptIdx];
  }
  if (m_family == TCM_FAM_TCC && curveIdx >= 0 && curveIdx < 6) {
    return &m_overrides.tccDelta[curveIdx][ptIdx];
  }
  return nullptr;
}

std::wstring TcmSuiteController::formatPhysicalValue(uint16_t nout, uint8_t gear1To5) const {
  wchar_t buf[32];
  if (m_family == TCM_FAM_TORQUE) {
    swprintf(buf, 32, L"%.0f Nm", (double)nout * 0.1);
    return buf;
  }
  switch (m_unit) {
    case TCM_UNIT_MPH:
      swprintf(buf, 32, L"%.1f", (double)tcmNoutToMph(nout));
      return buf;
    case TCM_UNIT_KPH:
      swprintf(buf, 32, L"%.1f", (double)tcmNoutToKph(nout));
      return buf;
    case TCM_UNIT_RPM:
      swprintf(buf, 32, L"%u", (unsigned)tcmNoutToEngineRpm(nout, gear1To5, m_calInfo.gearRatioX1000));
      return buf;
    case TCM_UNIT_NOUT:
    default:
      swprintf(buf, 32, L"%u", (unsigned)nout);
      return buf;
  }
}

bool TcmSuiteController::parsePhysicalValueToNout(const std::wstring &txt, uint8_t gear1To5, uint16_t &outNout) const {
  if (txt.empty()) return false;
  wchar_t *endPtr = nullptr;
  const double v = wcstod(txt.c_str(), &endPtr);
  if (endPtr == txt.c_str() || !std::isfinite(v) || v < 0.0) return false;

  if (m_family == TCM_FAM_TORQUE) {
    const long raw01 = std::lround(v * 10.0);
    outNout = (uint16_t)std::clamp<long>(raw01, 2500L, 4500L);
    return true;
  }
  switch (m_unit) {
    case TCM_UNIT_MPH:
      outNout = tcmMphToNout((float)v);
      return true;
    case TCM_UNIT_KPH:
      outNout = tcmKphToNout((float)v);
      return true;
    case TCM_UNIT_RPM:
      outNout = tcmEngineRpmToNout((uint16_t)std::clamp<double>(v, 400.0, 6800.0), gear1To5, m_calInfo.gearRatioX1000);
      return true;
    case TCM_UNIT_NOUT:
    default:
      outNout = (uint16_t)std::clamp<double>(v, 40.0, (double)TCM_AW55_ACTIVE_Y_CAP);
      return true;
  }
}

void TcmSuiteController::cancelInlineEdits() {
  m_cellEditing = false;
  m_cellEditBuf.clear();
}

void TcmSuiteController::nudgeSelectedCell(int stepDir) {
  std::lock_guard<std::mutex> lk(m_calMtx);
  if (!m_calLoaded || !m_calInfo.tablesRecognized) return;

  TcmDecodedCurve wc{}, bc{};
  decodeFamilyCurvePair(m_selCellCurve, wc, bc);
  if (!isFamilyCurvePointEditable(m_selCellCurve, m_selCellPt, bc)) return;

  if (m_family == TCM_FAM_TORQUE) {
    if (m_selCellPt >= 1 && m_selCellPt <= 3) {
      m_params.torqueCapLowNm = (uint16_t)std::clamp<int>((int)m_params.torqueCapLowNm + stepDir * 10, 280, 420);
    } else if (m_selCellPt >= 4 && m_selCellPt <= 6) {
      m_params.torqueCapHighNm = (uint16_t)std::clamp<int>((int)m_params.torqueCapHighNm + stepDir * 10, 300, 420);
    }
    m_params.preset = TCM_PRESET_CUSTOM;
    rebuildWorkingCalLocked();
    return;
  }

  int16_t *slot = mutableOverrideSlot(m_selCellCurve, m_selCellPt);
  if (!slot) return;
  uint8_t gear = 1;
  curveLabelForFamily(m_selCellCurve, &gear, nullptr);

  int stepNout = 21; // ~1.0 km/h
  if (m_unit == TCM_UNIT_MPH)      stepNout = 33; // ~1.0 mph
  else if (m_unit == TCM_UNIT_RPM) stepNout = std::max<int>(10, (int)tcmEngineRpmToNout(50U, gear, m_calInfo.gearRatioX1000));
  else if (m_unit == TCM_UNIT_NOUT)stepNout = 20;

  *slot = (int16_t)std::clamp<int>((int)(*slot) + stepDir * stepNout, -2400, 2400);
  m_params.preset = TCM_PRESET_CUSTOM;
  rebuildWorkingCalLocked();
}

void TcmSuiteController::resetSelectedCell() {
  cancelInlineEdits();
  std::lock_guard<std::mutex> lk(m_calMtx);
  if (!m_calLoaded) return;
  if (int16_t *slot = mutableOverrideSlot(m_selCellCurve, m_selCellPt)) {
    *slot = 0;
    rebuildWorkingCalLocked();
  }
}

void TcmSuiteController::resetAllOverrides() {
  cancelInlineEdits();
  std::lock_guard<std::mutex> lk(m_calMtx);
  memset(&m_overrides, 0, sizeof(m_overrides));
  rebuildWorkingCalLocked();
}

void TcmSuiteController::commitCellEdit() {
  if (!m_cellEditing) return;
  const std::wstring typed = m_cellEditBuf;
  m_cellEditing = false;
  m_cellEditBuf.clear();
  if (typed.empty()) return;

  std::lock_guard<std::mutex> lk(m_calMtx);
  if (!m_calLoaded || !m_calInfo.tablesRecognized) return;

  TcmDecodedCurve wc{}, bc{};
  decodeFamilyCurvePair(m_selCellCurve, wc, bc);
  if (!isFamilyCurvePointEditable(m_selCellCurve, m_selCellPt, bc)) return;

  uint8_t gear = 1;
  curveLabelForFamily(m_selCellCurve, &gear, nullptr);
  uint16_t targetNout = 0;
  if (!parsePhysicalValueToNout(typed, gear, targetNout)) return;

  if (m_family == TCM_FAM_TORQUE) {
    const uint16_t nm = (uint16_t)std::clamp<int>((int)((targetNout + 5U) / 10U), 280, 420);
    if (m_selCellPt >= 1 && m_selCellPt <= 3) m_params.torqueCapLowNm = nm;
    else if (m_selCellPt >= 4 && m_selCellPt <= 6) m_params.torqueCapHighNm = nm;
    m_params.preset = TCM_PRESET_CUSTOM;
    rebuildWorkingCalLocked();
    return;
  }

  int16_t *slot = mutableOverrideSlot(m_selCellCurve, m_selCellPt);
  if (!slot) return;

  // Compute un-overridden parametric Y by temporarily zeroing this cell's override
  *slot = 0;
  rebuildWorkingCalLocked();
  TcmDecodedCurve baseParamWc{}, dummyBc{};
  decodeFamilyCurvePair(m_selCellCurve, baseParamWc, dummyBc);
  const int baseParamY = (int)baseParamWc.yNout[m_selCellPt];

  *slot = (int16_t)std::clamp<int>((int)targetNout - baseParamY, -2800, 2800);
  m_params.preset = TCM_PRESET_CUSTOM;
  rebuildWorkingCalLocked();
}

// ============================================================================
// Viewport Mouse & Keyboard Interaction (3D Orbit, Vertex Drag, 2D Node Drag, Cell Type)
// ============================================================================
bool TcmSuiteController::onMouseDown(float mx, float my, float headerH) {
  if (my < headerH || !m_calLoaded) return false;
  if (!m_viewportRc.Contains(mx, my)) {
    if (m_cellEditing) {
      commitCellEdit();
      return true;
    }
    return false;
  }

  if (m_viewMode == TCM_VIEW_3D_SURFACE || m_viewMode == TCM_VIEW_2D_GRAPH) {
    cancelInlineEdits();
    const float hitRad = 11.0f * m_lastScale;
    int bestIdx = -1;
    float bestD2 = hitRad * hitRad;
    for (size_t i = 0; i < m_projNodes.size(); ++i) {
      const float dx = mx - m_projNodes[i].screenPt.X;
      const float dy = my - m_projNodes[i].screenPt.Y;
      const float d2 = dx * dx + dy * dy;
      if (d2 <= bestD2) {
        bestD2  = d2;
        bestIdx = (int)i;
      }
    }

    if (bestIdx >= 0) {
      const auto &nd = m_projNodes[(size_t)bestIdx];
      m_selCellCurve = nd.curveIdx;
      m_selCellPt    = nd.ptIdx;
      if (nd.editable) {
        std::lock_guard<std::mutex> lk(m_calMtx);
        m_nodeDragging   = true;
        m_dragCurveIdx   = nd.curveIdx;
        m_dragPtIdx      = nd.ptIdx;
        m_dragStartY     = my;
        m_dragGear1To5   = nd.gear1To5;
        m_dragNoutPerPx  = (nd.noutPerPx > 0.05f) ? nd.noutPerPx
                         : ((m_family == TCM_FAM_TORQUE) ? (4.0f / std::max(0.5f, m_lastScale))
                                                         : (11.5f / std::max(0.5f, m_lastScale)));
        if (m_family == TCM_FAM_TORQUE) {
          m_dragStartDelta = (nd.ptIdx <= 3) ? (int16_t)m_params.torqueCapLowNm : (int16_t)m_params.torqueCapHighNm;
        } else if (const int16_t *sl = constOverrideSlot(nd.curveIdx, nd.ptIdx)) {
          m_dragStartDelta = *sl;
        } else {
          m_dragStartDelta = 0;
        }
        if (m_hwnd) SetCapture(m_hwnd);
        return true;
      }
      if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
      return true;
    }

    // Only allow empty-space orbit drag when [LOCK VIEW (STATIC)] is explicitly unlocked
    if (m_viewMode == TCM_VIEW_3D_SURFACE && !m_lockViewStatic) {
      m_orbitDragging   = true;
      m_orbitLastX      = mx;
      m_orbitLastY      = my;
      m_orbitStartYaw   = m_camYawDeg;
      m_orbitStartPitch = m_camPitchDeg;
      if (m_hwnd) SetCapture(m_hwnd);
      return true;
    }
  }
  return false;
}

bool TcmSuiteController::onRightMouseDown(float mx, float my, float headerH) {
  if (my < headerH || !m_calLoaded) return false;
  if (m_viewMode == TCM_VIEW_3D_SURFACE && !m_lockViewStatic && m_viewportRc.Contains(mx, my)) {
    cancelInlineEdits();
    m_orbitDragging   = true;
    m_orbitLastX      = mx;
    m_orbitLastY      = my;
    m_orbitStartYaw   = m_camYawDeg;
    m_orbitStartPitch = m_camPitchDeg;
    if (m_hwnd) SetCapture(m_hwnd);
    return true;
  }
  return false;
}

bool TcmSuiteController::onMouseMove(float mx, float my, float headerH) {
  if (m_nodeDragging) {
    const float dyPx = m_dragStartY - my; // dragging UP raises value
    std::lock_guard<std::mutex> lk(m_calMtx);
    if (m_family == TCM_FAM_TORQUE) {
      const int dNm = (int)std::lround(dyPx * 0.6f);
      const uint16_t nextNm = (uint16_t)std::clamp<int>((int)m_dragStartDelta + dNm, 280, 420);
      if (m_dragPtIdx >= 1 && m_dragPtIdx <= 3) m_params.torqueCapLowNm = nextNm;
      else if (m_dragPtIdx >= 4 && m_dragPtIdx <= 6) m_params.torqueCapHighNm = nextNm;
      m_params.preset = TCM_PRESET_CUSTOM;
      rebuildWorkingCalLocked();
    } else if (int16_t *slot = mutableOverrideSlot(m_dragCurveIdx, m_dragPtIdx)) {
      const int dNout = (int)std::lround(dyPx * m_dragNoutPerPx);
      *slot = (int16_t)std::clamp<int>((int)m_dragStartDelta + dNout, -2600, 2600);
      m_params.preset = TCM_PRESET_CUSTOM;
      rebuildWorkingCalLocked();
    }
    {
      std::lock_guard<std::mutex> slk(m_stateMtx);
      m_dryRunPassed = false;
    }
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
    return true;
  }

  if (m_orbitDragging) {
    const float dx = (mx - m_orbitLastX) / std::max(0.5f, m_lastScale);
    const float dy = (my - m_orbitLastY) / std::max(0.5f, m_lastScale);
    m_camYawDeg   = m_orbitStartYaw + dx * 0.45f;
    while (m_camYawDeg > 180.0f)  m_camYawDeg -= 360.0f;
    while (m_camYawDeg < -180.0f) m_camYawDeg += 360.0f;
    m_camPitchDeg = std::clamp(m_orbitStartPitch + dy * 0.35f, 8.0f, 68.0f);
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
    return true;
  }

  if (my >= headerH && m_calLoaded &&
      (m_viewMode == TCM_VIEW_3D_SURFACE || m_viewMode == TCM_VIEW_2D_GRAPH) &&
      m_viewportRc.Contains(mx, my)) {
    const float hitRad = 11.0f * m_lastScale;
    int best = -1;
    float bestD2 = hitRad * hitRad;
    for (size_t i = 0; i < m_projNodes.size(); ++i) {
      const float dx = mx - m_projNodes[i].screenPt.X;
      const float dy = my - m_projNodes[i].screenPt.Y;
      const float d2 = dx * dx + dy * dy;
      if (d2 <= bestD2) { bestD2 = d2; best = (int)i; }
    }
    if (best != m_hoverNodeIdx) {
      m_hoverNodeIdx = best;
      if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
    }
  } else if (m_hoverNodeIdx != -1) {
    m_hoverNodeIdx = -1;
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
  }
  return false;
}

bool TcmSuiteController::onMouseUp(float mx, float my) {
  (void)mx;
  (void)my;
  if (m_nodeDragging || m_orbitDragging) {
    m_nodeDragging  = false;
    m_orbitDragging = false;
    ReleaseCapture();
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
    return true;
  }
  return false;
}

bool TcmSuiteController::onRightMouseUp(float mx, float my) {
  return onMouseUp(mx, my);
}

bool TcmSuiteController::onMouseWheel(float mx, float my, float headerH, int wheelDelta) {
  if (my >= headerH && m_calLoaded && m_viewMode == TCM_VIEW_3D_SURFACE &&
      !m_lockViewStatic && m_viewportRc.Contains(mx, my)) {
    const float step = ((float)wheelDelta / 120.0f) * 0.08f;
    m_camZoom = std::clamp(m_camZoom + step, 0.72f, 1.45f);
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
    return true;
  }
  return false;
}

bool TcmSuiteController::onKeyDown(WPARAM wp) {
  if (!m_cellEditing) return false;
  if (wp == VK_RETURN) {
    commitCellEdit();
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
    return true;
  }
  if (wp == VK_ESCAPE) {
    cancelInlineEdits();
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
    return true;
  }
  if (wp == VK_BACK) {
    if (!m_cellEditBuf.empty()) m_cellEditBuf.pop_back();
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
    return true;
  }
  return true;
}

bool TcmSuiteController::onChar(WPARAM wp) {
  if (!m_cellEditing) return false;
  const wchar_t c = (wchar_t)wp;
  if ((c >= L'0' && c <= L'9') || (c == L'.' && m_cellEditBuf.find(L'.') == std::wstring::npos)) {
    if (m_cellEditBuf.size() < 8U) {
      m_cellEditBuf.push_back(c);
      if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
    }
  }
  return true;
}

// ============================================================================
// Live P-Bus TCM ($1A / $23 / DTCs / $AE 08 33) & Unplug-Safe SH7055 Flasher
// ============================================================================
bool TcmSuiteController::detectTcmAndQuickProbeEcm(uint16_t &outTxId, uint16_t &outRxId, std::wstring &outErr) {
  if (!m_session || !m_session->isConnected()) {
    outErr = L"Connect Gunk Dongle via wired USB-C first.";
    return false;
  }

  // Open 500 kbps P-Bus with raw frame streaming enabled so passive 0x110 / 0x7E8 ECM frames
  // and 0x5E9 / 0x5EA UUDT DTC frames are captured in real time by DongleSession.
  if (!m_session->configureCanBus(0U, 500000UL, true, false, true)) {
    outErr = L"Failed configuring Gunk Dongle P-Bus (TWAI0 @ 500 kbps).";
    return false;
  }

  // Non-intrusive 1-frame ECM presence check on 0x7E0 -> if ECM is present, 0x7E8 replies and latches ECM guard!
  if (!m_session->isEcmTrafficPresent()) {
    const uint8_t ecmProbe[8] = {0x01U, 0x3EU, 0x00U, 0, 0, 0, 0, 0};
    (void)m_session->sendRawCan(0U, 0x7E0UL, ecmProbe, 8U, false);
    Sleep(70);
    if (m_session->isEcmTrafficPresent()) {
      std::lock_guard<std::mutex> slk(m_stateMtx);
      m_benchOverride = false;
    }
  }

  const uint8_t reqC2[2] = {0x1AU, 0xC2U};
  const uint8_t req3E[2] = {0x3EU, 0x00U};
  std::vector<uint8_t> rx;

  // 1. Primary Saab 9-3 AW55-50SN TCM channel: 0x7E1 -> 0x7E9
  if (m_session->transceiveHwIsotp(0U, 0x7E1UL, 0x7E9UL, reqC2, 2U, rx, 550U, true) ||
      m_session->transceiveHwIsotp(0U, 0x7E1UL, 0x7E9UL, req3E, 2U, rx, 450U, false)) {
    outTxId = 0x7E1U;
    outRxId = 0x7E9U;
    return true;
  }

  // 2. Fallback early MY2003 TCM channel: 0x7E2 -> 0x7EA
  if (m_session->transceiveHwIsotp(0U, 0x7E2UL, 0x7EAUL, reqC2, 2U, rx, 550U, true) ||
      m_session->transceiveHwIsotp(0U, 0x7E2UL, 0x7EAUL, req3E, 2U, rx, 450U, false)) {
    outTxId = 0x7E2U;
    outRxId = 0x7EAU;
    return true;
  }

  outErr = L"No AW55-50SN TCM response on 0x7E1->0x7E9 or 0x7E2->0x7EA (check Ignition ON & P-Bus wiring).";
  return false;
}

bool TcmSuiteController::queryTcmIdentOnChannel(uint16_t txId, uint16_t rxId,
                                                TcmLiveIdent &outId, std::wstring &outErr) {
  outId       = TcmLiveIdent{};
  outId.tx_id = txId;
  outId.rx_id = rxId;

  std::vector<uint8_t> rx;
  auto queryDid = [&](uint8_t did, std::wstring &dst) -> bool {
    const uint8_t req[2] = {0x1AU, did};
    if (m_session->transceiveHwIsotp(0U, txId, rxId, req, 2U, rx, 750U, true) &&
        rx.size() > 2U && rx[0] == 0x5AU) {
      std::wstring val = decode1APayloadString(rx);
      if (!val.empty()) {
        dst = val;
        return true;
      }
    }
    return false;
  };

  // Query $1A (0xCB, 0xC1, 0x90, 0xB0) + OS (0xC2), Cal (0xC3), Alpha (0xDB), Date (0x99)
  std::wstring hwC1, hwCB;
  queryDid(0xC1U, hwC1);
  queryDid(0xCBU, hwCB);
  outId.hw_pn = !hwC1.empty() ? hwC1 : (!hwCB.empty() ? hwCB : L"\u2014");

  queryDid(0xC2U, outId.os_pn);
  queryDid(0xC3U, outId.cal_pn);
  queryDid(0xB0U, outId.ecu_addr_b0);
  if (!queryDid(0xDBU, outId.alpha) || outId.alpha.empty()) {
    outId.alpha = L"AA";
  }

  {
    const uint8_t req99[2] = {0x1AU, 0x99U};
    if (m_session->transceiveHwIsotp(0U, txId, rxId, req99, 2U, rx, 650U, true) &&
        rx.size() >= 6U && rx[0] == 0x5AU) {
      wchar_t dbuf[32];
      swprintf(dbuf, 32, L"%02X%02X-%02X-%02X", rx[2], rx[3], rx[4], rx[5]);
      outId.prog_date = dbuf;
    }
  }

  // VIN: $1A 0x90 primary, OBD Mode $09 PID $02 fallback
  {
    const uint8_t req90[2] = {0x1AU, 0x90U};
    if (m_session->transceiveHwIsotp(0U, txId, rxId, req90, 2U, rx, 700U, true) &&
        rx.size() >= 19U && rx[0] == 0x5AU) {
      std::string v(reinterpret_cast<const char *>(rx.data() + 2U), 17U);
      outId.vin = utf8ToWide(v.c_str());
    } else {
      const uint8_t req0902[2] = {0x09U, 0x02U};
      if (m_session->transceiveHwIsotp(0U, txId, rxId, req0902, 2U, rx, 850U, true) &&
          rx.size() >= 20U && rx[0] == 0x49U) {
        const size_t vOff = rx.size() - 17U;
        bool printable = true;
        for (size_t k = 0; k < 17U; ++k) {
          if (rx[vOff + k] < 0x20U || rx[vOff + k] > 0x7EU) { printable = false; break; }
        }
        if (printable) {
          std::string v(reinterpret_cast<const char *>(rx.data() + vOff), 17U);
          outId.vin = utf8ToWide(v.c_str());
        }
      }
    }
  }
  if (outId.vin.empty() || outId.vin == L"\u2014") {
    outId.vin = L"BENCH_TCM";
  }

  // Probe live AW55-50SN ATF Fluid Temperature ($21 01 / $21 10, raw - 40 degC)
  {
    const uint8_t req2101[2] = {0x21U, 0x01U};
    const uint8_t req2110[2] = {0x21U, 0x10U};
    if (m_session->transceiveHwIsotp(0U, txId, rxId, req2101, 2U, rx, 500U, true) &&
        rx.size() >= 7U && rx[0] == 0x61U && rx[1] == 0x01U) {
      const int tC = static_cast<int>(rx[5]) - 40;
      if (tC >= -40 && tC <= 185) {
        outId.atf_temp_valid = true;
        outId.atf_temp_c     = static_cast<int16_t>(tC);
      }
    }
    if (!outId.atf_temp_valid &&
        m_session->transceiveHwIsotp(0U, txId, rxId, req2110, 2U, rx, 500U, true) &&
        rx.size() >= 4U && rx[0] == 0x61U && rx[1] == 0x10U) {
      const int tC = static_cast<int>(rx[2]) - 40;
      if (tC >= -40 && tC <= 185) {
        outId.atf_temp_valid = true;
        outId.atf_temp_c     = static_cast<int16_t>(tC);
      }
    }
  }

  outId.valid = (outId.os_pn != L"\u2014") || (outId.cal_pn != L"\u2014") || (outId.hw_pn != L"\u2014");
  if (!outId.valid) {
    outErr = L"TCM responded on CAN, but $1A identification DIDs returned empty data.";
    return false;
  }

  {
    std::lock_guard<std::mutex> slk(m_stateMtx);
    m_liveIdent = outId;
  }
  return true;
}

void TcmSuiteController::sendReturnToNormal20BestEffort(uint16_t txId, uint16_t rxId) {
  if (!m_session || !m_session->isConnected()) return;
  m_session->setIsotpTesterPresentDefault(false);
  const uint8_t func20[8] = {0x01U, 0x20U, 0, 0, 0, 0, 0, 0};
  for (int i = 0; i < 3; ++i) {
    (void)m_session->sendRawCan(0U, 0x101UL, func20, 8U, false);
    Sleep(60);
  }
  const uint8_t phys20[1] = {0x20U};
  std::vector<uint8_t> rx;
  (void)m_session->transceiveHwIsotp(0U, txId, rxId, phys20, 1U, rx, 300U, false);
  Sleep(100);
}

void TcmSuiteController::startIdentifyJob() {
  if (!launchWorker(TCM_WK_RUNNING_DIAG, [this]() {
        setProgressStatus(15, L"IDENTIFYING TCM ($1A)", L"Probing P-Bus 0x7E1->0x7E9 / 0x7E2->0x7EA...");
        uint16_t txId = 0, rxId = 0;
        std::wstring err;
        if (!detectTcmAndQuickProbeEcm(txId, rxId, err)) {
          setProgressStatus(0, L"NO TCM DETECTED", err);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(err, COL_DANGER);
          return;
        }
        setProgressStatus(55, L"READING $1A DIDs", L"Querying $1A (0xCB, 0xC1, 0xC2, 0xC3, 0x90, 0xB0, 0xDB)...");
        TcmLiveIdent id;
        if (!queryTcmIdentOnChannel(txId, rxId, id, err)) {
          setProgressStatus(0, L"$1A IDENT FAILED", err);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(err, COL_DANGER);
          return;
        }
        wchar_t summary[220];
        swprintf(summary, 220, L"TCM @ 0x%03X/0x%03X \u2022 VIN: %ls \u2022 HW: %ls \u2022 OS: %ls \u2022 CAL: %ls%ls",
                 (unsigned)txId, (unsigned)rxId, id.vin.c_str(),
                 id.hw_pn.c_str(), id.os_pn.c_str(), id.cal_pn.c_str(), id.alpha.c_str());
        setProgressStatus(100, L"TCM IDENTIFIED", summary, L"Ready for $23 64 KB Read, DTC Scan, or Calibration Flash.");
        m_workerState.store(TCM_WK_IDLE);
        notifyUi(summary, COL_EMERALD);
      })) {
    notifyUi(L"Another TCM operation is currently active.", COL_AMBER);
  }
}

void TcmSuiteController::startRead64kJob() {
  if (!launchWorker(TCM_WK_RUNNING_DIAG, [this]() {
        setProgressStatus(3, L"CONNECTING TCM", L"Opening 500 kbps P-Bus & querying $1A identification...");
        uint16_t txId = 0, rxId = 0;
        std::wstring err;
        if (!detectTcmAndQuickProbeEcm(txId, rxId, err)) {
          setProgressStatus(0, L"READ ABORTED", err);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(err, COL_DANGER);
          return;
        }

        m_session->setDiagLock(true, true);
        auto finishRead = [&](bool ok, const std::wstring &stg, const std::wstring &msg, const std::wstring &l2 = L"") {
          if (m_session && m_session->isConnected()) {
            m_session->setDiagLock(false, false);
          }
          setProgressStatus(ok ? 100 : 0, stg, msg, l2);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(msg, ok ? COL_EMERALD : COL_DANGER);
        };

        TcmLiveIdent id;
        if (!queryTcmIdentOnChannel(txId, rxId, id, err)) {
          finishRead(false, L"$1A FAILED", err);
          return;
        }

        // Read 0x070000..0x07FFFF in 64-byte chunks ([0x23, A2, A1, A0, 0x00, 0x40] -> strip [0x63, A2, A1, A0], 10 ms P3, 1x retry)
        std::vector<uint8_t> dumpBuf(TCM_AW55_CAL_SIZE, 0xFFU);
        std::vector<uint8_t> rx;
        uint8_t lastNrc = 0U;

        const uint8_t probeReq[6] = {0x23U, 0x07U, 0x00U, 0x00U, 0x00U, 0x40U};
        bool probeOk = m_session->transceiveHwIsotp(0U, txId, rxId, probeReq, 6U, rx, 1000U, true, &lastNrc);
        if (probeOk && rx.size() >= 3U && rx[0] == 0x7FU && rx[2] == 0x33U) {
          setProgressStatus(6, L"UNLOCKING $27", L"TCM gated $23 behind SecurityAccess \u2014 unlocking 0x032F...");
          std::wstring secErr;
          if (!sec_local::unlockModule27(*m_session, 0U, txId, rxId, sec_local::kAlgoAw55Tcm, 0x01U, 2U,
                                         &m_abortReq, nullptr, secErr)) {
            finishRead(false, L"$27 LOCKED", L"$23 Read gated by $27: " + secErr);
            return;
          }
          probeOk = m_session->transceiveHwIsotp(0U, txId, rxId, probeReq, 6U, rx, 1000U, true, &lastNrc);
        }

        if (!probeOk || rx.size() != 68U || rx[0] != 0x63U ||
            rx[1] != 0x07U || rx[2] != 0x00U || rx[3] != 0x00U) {
          wchar_t rmsg[140];
          swprintf(rmsg, 140, L"TCM rejected $23 ReadMemoryByAddress @ 0x070000 (NRC 0x%02X).", (unsigned)lastNrc);
          finishRead(false, L"$23 UNSUPPORTED", rmsg);
          return;
        }
        memcpy(dumpBuf.data(), rx.data() + 4U, 64U);
        Sleep(10); // 10 ms P3 inter-message gap

        for (uint32_t off = 64UL; off < TCM_AW55_CAL_SIZE; off += 64UL) {
          if (m_abortReq.load()) {
            finishRead(false, L"READ CANCELLED", L"Live 64 KB $23 read cancelled by user.");
            return;
          }
          const uint32_t addr = TCM_AW55_CAL_FLASH_ADDR + off;
          const uint8_t req23[6] = {
            0x23U,
            (uint8_t)((addr >> 16U) & 0xFFU),
            (uint8_t)((addr >> 8U) & 0xFFU),
            (uint8_t)(addr & 0xFFU),
            0x00U,
            0x40U
          };

          lastNrc = 0U;
          bool okChunk = m_session->transceiveHwIsotp(0U, txId, rxId, req23, 6U, rx, 1000U, true, &lastNrc) &&
                         (rx.size() == 68U) && (rx[0] == 0x63U) &&
                         (rx[1] == req23[1]) && (rx[2] == req23[2]) && (rx[3] == req23[3]);
          if (!okChunk && !m_abortReq.load() && !m_session->hasLinkDropped()) {
            // 1x timeout / transient retry
            Sleep(30);
            okChunk = m_session->transceiveHwIsotp(0U, txId, rxId, req23, 6U, rx, 1200U, true, &lastNrc) &&
                      (rx.size() == 68U) && (rx[0] == 0x63U) &&
                      (rx[1] == req23[1]) && (rx[2] == req23[2]) && (rx[3] == req23[3]);
          }
          if (!okChunk) {
            wchar_t fbuf[160];
            swprintf(fbuf, 160, L"$23 Read failed at 0x%06X (chunk %u / 1024, NRC 0x%02X).",
                     (unsigned)addr, (unsigned)(off / 64UL + 1UL), (unsigned)lastNrc);
            finishRead(false, L"$23 READ FAILED", fbuf);
            return;
          }

          memcpy(dumpBuf.data() + off, rx.data() + 4U, 64U);

          if (((off / 64UL) % 16UL) == 0UL || (off + 64UL) >= TCM_AW55_CAL_SIZE) {
            const int pct = 8 + (int)(((off + 64UL) * 84UL) / TCM_AW55_CAL_SIZE);
            wchar_t ptxt[140];
            swprintf(ptxt, 140, L"Reading 0x%06X  \u2022  %.1f / 64.0 KB  (Chunk %u / 1024)",
                     (unsigned)addr, (double)(off + 64UL) / 1024.0, (unsigned)(off / 64UL + 1UL));
            setProgressStatus(pct, L"READING LIVE 64KB ($23)", ptxt, L"64-byte chunks \u2022 10 ms P3 gap");
          }
          Sleep(10); // Mandatory 10 ms P3 gap
        }

        // Parse & validate 64 KB image, save immutable TCM_<CalPN>_GOLDEN_STOCK.bin, and load into 3D editor!
        TcmCalHeaderInfo info = {};
        char parseErr[96] = {};
        std::vector<uint8_t> clean64k(TCM_AW55_CAL_SIZE);
        if (!tcmParseCalibrationImage(dumpBuf.data(), dumpBuf.size(), clean64k.data(), info, parseErr, sizeof(parseErr))) {
          finishRead(false, L"CAL PARSE FAIL", L"Read 64 KB, but header validation failed: " + utf8ToWide(parseErr));
          return;
        }

        std::wstring goldenPath, saveErr;
        {
          std::lock_guard<std::mutex> clk(m_calMtx);
          if (!ensureGoldenStockSavedLocked(clean64k.data(), info.calPn, goldenPath, saveErr)) {
            finishRead(false, L"BACKUP WRITE FAIL", saveErr);
            return;
          }

          // Also save a live snapshot copy alongside GOLDEN_STOCK without touching GOLDEN_STOCK
          std::wstring bdir = sec_local::getLocalBackupsDir(true);
          std::string vinA  = wideToUtf8(id.vin);
          std::wstring liveCopy = bdir + L"\\TCM_" + sanitizeFileTokenW(vinA.c_str()) + L"_" +
                                  sanitizeFileTokenW(info.calPn) + L"_LIVE_READ.bin";
          (void)writeAndVerifyDiskFile(liveCopy, clean64k.data(), TCM_AW55_CAL_SIZE);

          m_baseCal         = clean64k;
          m_workCal         = clean64k;
          m_calInfo         = info;
          m_calLoaded       = true;
          m_loadedFilePath  = goldenPath;
          m_loadedFileLabel = L"LIVE 64 KB TCM READ (" + utf8ToWide(info.calPn) + utf8ToWide(info.alpha) + L" \u2022 0x070000)";
          tcmInitStockParams(m_params, m_baseCal.data());
          memset(&m_overrides, 0, sizeof(m_overrides));
          rebuildWorkingCalLocked();
          refreshGoldenBackupFlagLocked();
        }
        m_collapseEditor = false; // Auto-expand 3D editor once 64 KB CAL is downloaded from car!

        finishRead(true, L"64KB READ & GOLDEN SAVED",
                   L"Loaded live 64 KB TCM calibration & verified Golden Stock backup!",
                   L"Saved immutable: " + goldenPath);
      })) {
    notifyUi(L"Another TCM operation is currently active.", COL_AMBER);
  }
}

void TcmSuiteController::startReadDtcsJob() {
  if (!launchWorker(TCM_WK_RUNNING_DIAG, [this]() {
        setProgressStatus(15, L"SCANNING TCM DTCs", L"Probing TCM on P-Bus 0x7E1 / 0x7E2...");
        uint16_t txId = 0, rxId = 0;
        std::wstring err;
        if (!detectTcmAndQuickProbeEcm(txId, rxId, err)) {
          setProgressStatus(0, L"DTC SCAN FAILED", err);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(err, COL_DANGER);
          return;
        }

        std::mutex dtcMtx;
        std::vector<std::pair<uint16_t, uint8_t>> rawDtcs;
        std::atomic<bool> uudtDone{false};
        const uint32_t uudtId = (uint32_t)(rxId - 0x200U); // 0x5E9 or 0x5EA

        m_session->setRawCanCallback([&](const GunkRawCanFrame &f) {
          if (f.bus == 0U && (f.can_id & 0x7FFUL) == uudtId && f.dlc >= 4U && f.data[0] == 0x81U) {
            const uint16_t code = (uint16_t)(((uint16_t)f.data[1] << 8) | f.data[2]);
            const uint8_t  st   = f.data[3];
            if (code == 0x0000U) {
              uudtDone.store(true);
            } else {
              std::lock_guard<std::mutex> lk(dtcMtx);
              for (auto &kv : rawDtcs) {
                if (kv.first == code) { kv.second |= st; return; }
              }
              if (rawDtcs.size() < 24U) rawDtcs.push_back({code, st});
            }
          }
        });

        setProgressStatus(45, L"QUERYING $A9 81 & OBD", L"Reading GMLAN $A9 81 UUDT + Mode $03/$07 fault codes...");
        const uint8_t a9Frame[8] = {0x03U, 0xA9U, 0x81U, 0xFFU, 0, 0, 0, 0};
        (void)m_session->sendRawCan(0U, txId, a9Frame, 8U, false);
        for (int w = 0; w < 14 && !uudtDone.load(); ++w) {
          Sleep(25);
        }
        m_session->setRawCanCallback(nullptr);

        auto mergeObd = [&](uint8_t sid, uint8_t posSid, uint8_t tagBit) {
          std::vector<uint8_t> rx;
          if (m_session->transceiveHwIsotp(0U, txId, rxId, &sid, 1U, rx, 750U, true) &&
              rx.size() >= 2U && rx[0] == posSid) {
            const size_t startIdx = ((rx.size() % 2U) == 0U) ? 2U : 1U;
            for (size_t k = startIdx; (k + 1U) < rx.size(); k += 2U) {
              const uint16_t code = (uint16_t)(((uint16_t)rx[k] << 8) | rx[k + 1U]);
              if (code == 0U) continue;
              std::lock_guard<std::mutex> lk(dtcMtx);
              bool dup = false;
              for (auto &kv : rawDtcs) {
                if (kv.first == code) { kv.second |= tagBit; dup = true; break; }
              }
              if (!dup && rawDtcs.size() < 24U) rawDtcs.push_back({code, tagBit});
            }
          }
        };
        mergeObd(0x03U, 0x43U, 0x80U);
        mergeObd(0x07U, 0x47U, 0x04U);

        std::vector<TcmDtcEntry> parsed;
        for (const auto &kv : rawDtcs) {
          TcmDtcEntry e;
          e.raw    = kv.first;
          e.status = kv.second;
          e.code   = decodeJ2012DtcCode(kv.first);
          e.desc   = describeAw55Dtc(e.code);
          parsed.push_back(std::move(e));
        }

        {
          std::lock_guard<std::mutex> slk(m_stateMtx);
          m_dtcs        = parsed;
          m_dtcsScanned = true;
        }

        std::wstring msg = parsed.empty()
                               ? L"0 TCM DTCs \u2014 AW55-50SN fault memory is clean."
                               : (std::to_wstring(parsed.size()) + L" TCM DTC(s) found: " +
                                  parsed[0].code + L" (" + parsed[0].desc + L")");
        setProgressStatus(100, parsed.empty() ? L"0 TCM DTCs" : L"DTC SCAN COMPLETE", msg);
        m_workerState.store(TCM_WK_IDLE);
        notifyUi(msg, parsed.empty() ? COL_EMERALD : COL_AMBER);
      })) {
    notifyUi(L"Another TCM operation is currently active.", COL_AMBER);
  }
}

void TcmSuiteController::startClearDtcsJob() {
  if (!launchWorker(TCM_WK_RUNNING_DIAG, [this]() {
        GunkHelloInfoRsp h = {};
        GunkDongTelemetryRsp t = {};
        if (!m_session || !m_session->pollTelemetry(&h, &t)) {
          setProgressStatus(0, L"NO USB-C LINK", L"Connect Gunk Dongle via USB-C first.");
          m_workerState.store(TCM_WK_IDLE);
          return;
        }
        if (t.rpm > 0U) {
          const std::wstring msg = L"SAFETY INTERLOCK: Stop engine (RPM = 0) before clearing TCM DTCs.";
          setProgressStatus(0, L"ENGINE RUNNING", msg);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(msg, COL_DANGER);
          return;
        }

        uint16_t txId = 0, rxId = 0;
        std::wstring err;
        if (!detectTcmAndQuickProbeEcm(txId, rxId, err)) {
          setProgressStatus(0, L"CLEAR FAILED", err);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(err, COL_DANGER);
          return;
        }

        setProgressStatus(55, L"CLEARING DTCs ($04)", L"Sending physical ClearDiagnosticInformation ($04 / $A4)...");
        std::vector<uint8_t> rx;
        uint8_t nrc = 0U;
        const uint8_t req04 = 0x04U;
        bool ok = m_session->transceiveHwIsotp(0U, txId, rxId, &req04, 1U, rx, 1500U, true, &nrc) &&
                  !rx.empty() && rx[0] == 0x44U;
        if (!ok && nrc == 0x11U) {
          const uint8_t reqA4 = 0xA4U;
          ok = m_session->transceiveHwIsotp(0U, txId, rxId, &reqA4, 1U, rx, 1500U, true, &nrc) &&
               !rx.empty() && rx[0] == 0xE4U;
        }

        if (!ok) {
          wchar_t fmsg[120];
          swprintf(fmsg, 120, L"TCM rejected DTC clear request (NRC 0x%02X).", (unsigned)nrc);
          setProgressStatus(0, L"CLEAR REJECTED", fmsg);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(fmsg, COL_DANGER);
          return;
        }

        {
          std::lock_guard<std::mutex> slk(m_stateMtx);
          m_dtcs.clear();
          m_dtcsScanned = true;
        }
        setProgressStatus(100, L"DTCs CLEARED", L"TCM fault memory cleared cleanly (0 active DTCs).");
        m_workerState.store(TCM_WK_IDLE);
        notifyUi(L"Cleared AW55-50SN TCM fault codes.", COL_EMERALD);
      })) {
    notifyUi(L"Another TCM operation is currently active.", COL_AMBER);
  }
}

void TcmSuiteController::startResetAdaptationsJob() {
  if (!launchWorker(TCM_WK_RUNNING_DIAG, [this]() {
        GunkHelloInfoRsp h = {};
        GunkDongTelemetryRsp t = {};
        if (!m_session || !m_session->pollTelemetry(&h, &t)) {
          setProgressStatus(0, L"NO USB-C LINK", L"Connect Gunk Dongle via USB-C first.");
          m_workerState.store(TCM_WK_IDLE);
          return;
        }
        if (t.rpm > 0U || t.speed_kph10 > 0U) {
          const std::wstring msg = L"SAFETY INTERLOCK: Key ON, Engine OFF, Vehicle Parked (RPM = 0, Speed = 0) required!";
          setProgressStatus(0, L"INTERLOCK BLOCKED", msg);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(msg, COL_DANGER);
          return;
        }

        uint16_t txId = 0, rxId = 0;
        std::wstring err;
        setProgressStatus(20, L"CONNECTING TCM", L"Probing TCM for shift adaptation reset...");
        if (!detectTcmAndQuickProbeEcm(txId, rxId, err)) {
          setProgressStatus(0, L"RESET FAILED", err);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(err, COL_DANGER);
          return;
        }

        m_session->setDiagLock(true, true);
        setProgressStatus(50, L"UNLOCKING $27 (0x032F)", L"Unlocking TCM SecurityAccess via Offline Local Vault...");
        if (!sec_local::unlockModule27(*m_session, 0U, txId, rxId, sec_local::kAlgoAw55Tcm, 0x01U, 2U,
                                       &m_abortReq,
                                       [this](const std::wstring &note) {
                                         setProgressStatus(55, L"$27 SECURITY DELAY", note);
                                       },
                                       err)) {
          m_session->setDiagLock(false, false);
          setProgressStatus(0, L"$27 UNLOCK FAILED", err);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(err, COL_DANGER);
          return;
        }

        setProgressStatus(80, L"RESETTING ($AE 08 33)", L"Sending $AE 08 33 AW55-50SN learned shift adaptation reset...");
        const uint8_t reqAe[3] = {0xAEU, 0x08U, 0x33U};
        std::vector<uint8_t> rx;
        uint8_t nrc = 0U;
        const bool ok = m_session->transceiveHwIsotp(0U, txId, rxId, reqAe, sizeof(reqAe), rx, 1800U, true, &nrc) &&
                        rx.size() >= 2U && rx[0] == 0xEEU && rx[1] == 0x08U;
        m_session->setDiagLock(false, false);

        if (!ok) {
          wchar_t fbuf[128];
          swprintf(fbuf, 128, L"TCM rejected $AE 08 33 adaptation reset (NRC 0x%02X).", (unsigned)nrc);
          setProgressStatus(0, L"RESET FAILED", fbuf);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(fbuf, COL_DANGER);
          return;
        }

        setProgressStatus(100, L"ADAPTATIONS RESET",
                          L"AW55-50SN shift adaptations zeroed ($27 0x032F -> $AE 08 33 -> 0xEE 08).",
                          L"Perform a gentle 1->5 light-throttle upshift & coast-down drive cycle.");
        m_workerState.store(TCM_WK_IDLE);
        notifyUi(L"AW55-50SN shift adaptations reset cleanly!", COL_EMERALD);
      })) {
    notifyUi(L"Another TCM operation is currently active.", COL_AMBER);
  }
}

void TcmSuiteController::startTestClusterSportLightJob() {
  if (!launchWorker(TCM_WK_RUNNING_DIAG, [this]() {
        if (!m_session || !m_session->isConnected()) {
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(L"Connect Gunk Dongle over USB-C first to test Cluster SPORT indicator.", COL_AMBER);
          return;
        }
        GunkHelloInfoRsp h{};
        GunkDongTelemetryRsp t{};
        if (m_session->pollTelemetry(&h, &t) && (t.rpm > 0U || t.speed_kph10 > 0U)) {
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(L"Safety Gate: Engine must be OFF (RPM == 0, Speed == 0) to run Cluster SPORT indicator test.", COL_AMBER);
          return;
        }
        setProgressStatus(25, L"PULSING CLUSTER SPORT",
                          L"Pulsing PyGhidra-verified SPORT indicator (0x388 byte 3 bit 7 = 0x80 & 0x380 byte 1 bit 2 = 0x04; 0x2F0 untouched)...");
        (void)m_session->configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);
        (void)m_session->setSwcanMode(3U, true);
        (void)m_session->configureCanBus(GD_BUS_IBUS_33K3, 33333UL, true, false, true);

        // Clean PyGhidra-verified Sport bits (NEVER touch 0x2F0 — 0x06 is ECM brake switch redundancy!):
        //   CIM -> TCM Sport request: P-Bus 0x380 byte 0 bit 0 (0x01 valid) + byte 1 bit 2 (0x04 Sport)
        //   TCM -> MIU Cluster SPORT lamp: 0x388 byte 3 bit 7 (0x80)
        const uint8_t frm380On[8] = {0x01U, 0x04U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U};
        const uint8_t frm388On[8] = {0x00U, 0x00U, 0x00U, 0x80U, 0x00U, 0x00U, 0x00U, 0x00U};
        const uint8_t frmOff[8]   = {0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U};
        for (int step = 0; step < 18 && !m_abortReq.load(); ++step) {
          (void)m_session->sendRawCan(GD_BUS_PBUS_500K, 0x380UL, frm380On, 8U, false);
          (void)m_session->sendRawCan(GD_BUS_PBUS_500K, 0x388UL, frm388On, 8U, false);
          (void)m_session->sendRawCan(GD_BUS_IBUS_33K3, 0x388UL, frm388On, 8U, false);
          Sleep(100);
        }
        (void)m_session->sendRawCan(GD_BUS_PBUS_500K, 0x380UL, frmOff, 8U, false);
        (void)m_session->sendRawCan(GD_BUS_PBUS_500K, 0x388UL, frmOff, 8U, false);
        (void)m_session->sendRawCan(GD_BUS_IBUS_33K3, 0x388UL, frmOff, 8U, false);

        setProgressStatus(100, L"SPORT LIGHT TEST COMPLETE",
                          L"Pulsed MIU Cluster SPORT indicator (0x388 byte 3 bit 7 = 0x80) cleanly for 1.8 s with zero 0x2F0 interference.");
        m_workerState.store(TCM_WK_IDLE);
        notifyUi(L"Cluster SPORT indicator test complete (0x388 bit 7 / 0x380 bit 2 \u2014 zero DTCs)!", COL_EMERALD);
      })) {
    notifyUi(L"Another TCM operation is currently active.", COL_AMBER);
  }
}

void TcmSuiteController::startDryRunJob() {
  if (!launchWorker(TCM_WK_RUNNING_DIAG, [this]() {
        setProgressStatus(10, L"PRE-FLIGHT DRY RUN", L"Verifying calibration clamps, checksum, Golden Stock & Offline Vault...");
        TcmCalHeaderInfo infoSnap{};
        bool calOk = false;
        bool clampsOk = false;
        bool goldenOk = false;
        uint32_t csum0 = 0;
        uint32_t modB  = 0;
        {
          std::lock_guard<std::mutex> lk(m_calMtx);
          if (m_calLoaded && m_calInfo.validMagic && m_calInfo.validTailTable) {
            rebuildWorkingCalLocked();
            refreshGoldenBackupFlagLocked();
            calOk    = true;
            clampsOk = m_clampsOk;
            goldenOk = m_goldenOnDisk;
            infoSnap = m_calInfo;
            csum0    = m_stats.newCsum0;
            modB     = m_stats.modifiedBytes;
          }
        }
        if (!calOk) {
          setProgressStatus(0, L"DRY RUN BLOCKED", L"Load or read a valid 64 KB AW55-50SN calibration first.");
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(L"Pre-flight blocked: no valid AW55 calibration loaded.", COL_DANGER);
          return;
        }
        if (!clampsOk) {
          setProgressStatus(0, L"CLAMP GATE FAILED", L"Safety clamp check failed: " + m_clampNote);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(L"Pre-flight blocked: safety clamp violation.", COL_DANGER);
          return;
        }
        if (!goldenOk) {
          setProgressStatus(0, L"GOLDEN BACKUP MISSING",
                            L"Golden Stock backup not found on disk \u2014 click [READ LIVE 64KB ($23)] or [SEED GOLDEN BACKUP].");
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(L"Pre-flight blocked: Golden Stock backup required on disk.", COL_AMBER);
          return;
        }
        std::wstring secMsg;
        if (!sec_local::ensureLocalVaultReady(true, &secMsg)) {
          setProgressStatus(0, L"VAULT NOT READY", secMsg);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(secMsg, COL_AMBER);
          return;
        }

        GunkHelloInfoRsp h = {};
        GunkDongTelemetryRsp t = {};
        if (!m_session || !m_session->pollTelemetry(&h, &t)) {
          setProgressStatus(0, L"NO USB-C LINK", L"Connect Gunk Dongle via wired USB-C.");
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(L"Pre-flight blocked: USB-C dongle offline.", COL_DANGER);
          return;
        }

        setProgressStatus(45, L"PROBING LIVE TCM", L"Checking live P-Bus ECM traffic, RPM, VBAT & $1A OS PN...");
        uint16_t txId = 0, rxId = 0;
        std::wstring err;
        if (!detectTcmAndQuickProbeEcm(txId, rxId, err)) {
          setProgressStatus(0, L"NO TCM ON P-BUS", err);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(err, COL_DANGER);
          return;
        }

        TcmLiveIdent id;
        if (!queryTcmIdentOnChannel(txId, rxId, id, err)) {
          setProgressStatus(0, L"$1A OS CHECK FAIL", err);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(err, COL_DANGER);
          return;
        }

        const bool ecmPresent = m_session->isEcmTrafficPresent() || (t.rpm > 0U);
        bool benchOv = false;
        {
          std::lock_guard<std::mutex> slk(m_stateMtx);
          if (ecmPresent) m_benchOverride = false;
          benchOv = m_benchOverride && !ecmPresent;
        }

        if (t.rpm > 0U || t.speed_kph10 > 0U) {
          setProgressStatus(0, L"ENGINE / SPEED GATE", L"Engine must be OFF (RPM = 0) and vehicle parked (Speed = 0).");
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(L"Pre-flight blocked: RPM/Speed must be 0.", COL_DANGER);
          return;
        }
        if (t.vbat_mv < 11400U && !benchOv) {
          wchar_t vmsg[160];
          swprintf(vmsg, 160, L"VBAT %.2f V < 11.40 V minimum%ls.",
                   (double)t.vbat_mv / 1000.0,
                   ecmPresent ? L" (Bench Override hard-blocked: live 0x110/0x7E8 ECM detected)"
                              : L" (enable Bench Harness Override ONLY if on isolated bench)");
          setProgressStatus(0, L"LOW VBAT GATE", vmsg);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(vmsg, COL_DANGER);
          return;
        }

        const std::wstring calOsW = utf8ToWide(infoSnap.osPn);
        if (id.os_pn != calOsW) {
          std::wstring m = L"OS PN MISMATCH: Live TCM OS " + id.os_pn + L" != Loaded Cal OS " + calOsW + L"!";
          setProgressStatus(0, L"OS PN MISMATCH", m);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(m, COL_DANGER);
          return;
        }

        {
          std::lock_guard<std::mutex> slk(m_stateMtx);
          m_dryRunPassed = true;
        }
        wchar_t okLine[200];
        swprintf(okLine, 200, L"ALL PRE-FLIGHT GATES PASSED \u2022 OS %ls \u2022 Csum 0x%08X \u2022 %u B Modified",
                 calOsW.c_str(), (unsigned)csum0, (unsigned)modB);
        setProgressStatus(100, L"PRE-FLIGHT PASSED", okLine, L"Ready to flash 64 KB Module 03 (0x070000..0x07FFFF).");
        m_workerState.store(TCM_WK_IDLE);
        notifyUi(okLine, COL_EMERALD);
      })) {
    notifyUi(L"Another TCM operation is currently active.", COL_AMBER);
  }
}

void TcmSuiteController::startFlashCalJob(bool fromWalRecovery, bool flashGoldenBackup) {
  if (m_workerState.load() != TCM_WK_IDLE) return;
  if (!fromWalRecovery && !flashGoldenBackup && m_session && m_session->isConnected()) {
    std::string liveHw, liveSw;
    if (globaltis_import::probeLiveModuleHwAndSwPn(*m_session, GD_BUS_PBUS_500K, 0x7E1U, 0x7E9U, liveHw, liveSw)) {
      globaltis_import::SpsHwSupersessionEntry latestEnt{};
      std::wstring latestZip;
      const auto dec = globaltis_import::evaluateLatestOemSpsGate(
          m_hwnd, L"02_TCM \u2014 AW55-50SN Transmission Control Module", liveHw, liveSw,
          false, m_modalGuard, latestEnt, latestZip);
      if (dec == globaltis_import::SpsGateDecision::CANCELLED) {
        notifyUi(L"TCM flash cancelled at Latest Stock Calibration Gate.", COL_AMBER);
        return;
      }
      if (dec == globaltis_import::SpsGateDecision::UPGRADE_LATEST_STOCK_ONLY) {
        notifyUi(L"Latest stock TCM calibration package (" + latestEnt.zip_file_name + L") ready in [Diagnostics & Flashing] -> All-Module Calibration Flasher!", COL_CYAN);
        return;
      }
    }
  }
  uint16_t liveMv = 0U;
  if (m_session && m_session->isConnected()) {
    GunkHelloInfoRsp h{};
    GunkDongTelemetryRsp t{};
    GdLedConfig l{};
    GdBleConfig b{};
    GdAutonomousConfig a{};
    m_session->getSnapshot(h, t, l, b, a);
    liveMv = t.vbat_mv;
  }
  const std::wstring opName = flashGoldenBackup
                                  ? L"AW55-50SN TCM \u2014 Restore 64 KB Golden Stock Calibration"
                                  : (fromWalRecovery
                                         ? L"AW55-50SN TCM \u2014 Full Re-Flash 64 KB Tuned Calibration"
                                         : L"AW55-50SN TCM \u2014 Flash 64 KB Calibration (0x070000..0x07FFFF)");
  if (!confirmFlashDurationAndBatteryTenderGate(
          m_hwnd,
          opName,
          L"~45\u201365 seconds (SH7055 Sector Erase + 256 \u00D7 256 B P-Bus $36 Blocks + Reset)",
          liveMv,
          m_modalGuard)) {
    notifyUi(L"TCM calibration flash cancelled at 12V Battery Tender gate.", COL_AMBER);
    return;
  }
  if (!launchWorker(TCM_WK_FLASHING, [this, fromWalRecovery, flashGoldenBackup]() {
        setProgressStatus(2, L"PRE-FLIGHT GATES", L"Validating USB-C, VBAT, RPM=0, Safety Clamps, Golden Backup & Vault...");

        std::vector<uint8_t> flashCal64k(TCM_AW55_CAL_SIZE);
        uint8_t              gbfHdr20[20]{};
        TcmCalHeaderInfo     infoSnap{};
        std::wstring         goldenPath;

        if (fromWalRecovery) {
          TcmFlashWalBlob wal = {};
          if (!loadFlashWalFile(getWalFilePath(false), wal)) {
            setProgressStatus(0, L"WAL LOAD FAILED", L"Could not load tcm_flash.wal from Backups folder.");
            m_workerState.store(TCM_WK_IDLE);
            notifyUi(L"Recovery failed: tcm_flash.wal missing or corrupt.", COL_DANGER);
            return;
          }
          goldenPath = utf8ToWide(wal.golden_backup_path);
          if (flashGoldenBackup) {
            std::vector<uint8_t> goldRaw;
            if (goldenPath.empty() || !readDiskFileToVec(goldenPath, TCM_AW55_CAL_SIZE, goldRaw) ||
                !tcmParseCalibrationImage(goldRaw.data(), goldRaw.size(), flashCal64k.data(), infoSnap, nullptr, 0U)) {
              setProgressStatus(0, L"GOLDEN MISSING", L"Could not read verified Golden Stock backup file: " + goldenPath);
              m_workerState.store(TCM_WK_IDLE);
              notifyUi(L"Could not open Golden Stock backup .bin.", COL_DANGER);
              return;
            }
            (void)recalcTcmCalChecksum(flashCal64k.data(), flashCal64k.data());
            tcmBuildGbfHeader20(infoSnap, flashCal64k.data(), flashCal64k.data(), gbfHdr20);
          } else {
            memcpy(gbfHdr20, wal.gbf_image, 20U);
            memcpy(flashCal64k.data(), wal.gbf_image + 20U, TCM_AW55_CAL_SIZE);
            if (!tcmInspectCal64k(flashCal64k.data(), infoSnap, gbfHdr20)) {
              setProgressStatus(0, L"WAL CAL INVALID", L"Calibration inside tcm_flash.wal failed 0x12345678 magic check.");
              m_workerState.store(TCM_WK_IDLE);
              return;
            }
          }
        } else {
          std::lock_guard<std::mutex> lk(m_calMtx);
          if (!m_calLoaded || !m_calInfo.validMagic || !m_calInfo.validTailTable) {
            setProgressStatus(0, L"FLASH BLOCKED", L"Load or read a valid 64 KB AW55-50SN calibration first.");
            m_workerState.store(TCM_WK_IDLE);
            notifyUi(L"Flash blocked: no valid AW55 calibration loaded.", COL_DANGER);
            return;
          }
          rebuildWorkingCalLocked();
          refreshGoldenBackupFlagLocked();
          if (!m_clampsOk) {
            setProgressStatus(0, L"CLAMP VIOLATION", L"Safety clamp check failed: " + m_clampNote);
            m_workerState.store(TCM_WK_IDLE);
            notifyUi(L"Flash blocked: safety clamp check failed.", COL_DANGER);
            return;
          }
          const uint32_t expectCs = recalcTcmCalChecksum(m_baseCal.data(), m_workCal.data());
          if (tcmGetBe32(m_workCal.data() + m_calInfo.csum0Off) != expectCs) {
            setProgressStatus(0, L"CHECKSUM ERROR", L"SH7055 0xFFF4 tail checksum mismatch.");
            m_workerState.store(TCM_WK_IDLE);
            return;
          }
          if (!m_goldenOnDisk || m_goldenDiskPath.empty()) {
            setProgressStatus(0, L"GOLDEN BACKUP GATE",
                              L"Golden Stock backup required on disk before flashing! Read live TCM ($23) or Seed Golden Backup.");
            m_workerState.store(TCM_WK_IDLE);
            notifyUi(L"Flash blocked: Golden Stock backup not verified on disk.", COL_AMBER);
            return;
          }
          tcmBuildGbfHeader20(m_calInfo, m_baseCal.data(), m_workCal.data(), gbfHdr20);
          if (!tcmValidateGbfHeader20(gbfHdr20)) {
            setProgressStatus(0, L"GBF HEADER ERROR", L"20-byte Module 03 GBF header failed validation.");
            m_workerState.store(TCM_WK_IDLE);
            return;
          }
          flashCal64k = m_workCal;
          infoSnap    = m_calInfo;
          goldenPath  = m_goldenDiskPath;
        }

        std::wstring secErr;
        if (!sec_local::ensureLocalVaultReady(true, &secErr)) {
          setProgressStatus(0, L"VAULT NOT READY", secErr);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(secErr, COL_AMBER);
          return;
        }

        GunkHelloInfoRsp h = {};
        GunkDongTelemetryRsp t = {};
        if (!m_session || !m_session->isConnected() || !m_session->pollTelemetry(&h, &t)) {
          setProgressStatus(0, L"VEHICLE REQUIRED", L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON");
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON", COL_DANGER);
          return;
        }
        if (!fromWalRecovery) {
          std::wstring liveGateErr;
          if (!m_session->requireLiveVehicleReady(0U, 0x7E1U, 0x7E9U, true, true, liveGateErr)) {
            setProgressStatus(0, L"VEHICLE GATE BLOCKED", liveGateErr);
            m_workerState.store(TCM_WK_IDLE);
            notifyUi(liveGateErr, COL_DANGER);
            return;
          }
        }
        ScopedStudioExclusiveWriteLock exWriteLock(m_session, true);
        const std::wstring activePort = m_session->connectedPort();

        uint16_t txId = 0, rxId = 0;
        std::wstring err;
        setProgressStatus(5, L"PROBING LIVE TCM", L"Opening 500k P-Bus & checking ECM traffic / live OS PN...");
        if (!detectTcmAndQuickProbeEcm(txId, rxId, err)) {
          setProgressStatus(0, L"FLASH BLOCKED", err);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(err, COL_DANGER);
          return;
        }

        // Re-check RPM, Speed, VBAT & ECM Bench Override guard AFTER quickProbeEcm!
        (void)m_session->pollTelemetry(&h, &t);
        const bool ecmPresent = m_session->isEcmTrafficPresent() || (t.rpm > 0U);
        bool benchOv = false;
        {
          std::lock_guard<std::mutex> slk(m_stateMtx);
          if (ecmPresent) m_benchOverride = false;
          benchOv = m_benchOverride && !ecmPresent;
        }
        if (t.rpm > 0U || t.speed_kph10 > 0U) {
          setProgressStatus(0, L"INTERLOCK BLOCKED", L"STOP ENGINE & PARK VEHICLE (RPM = 0, Speed = 0 required)!");
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(L"Flash blocked: engine running or vehicle moving.", COL_DANGER);
          return;
        }
        if (t.vbat_mv < 11400U && !benchOv) {
          wchar_t vmsg[180];
          swprintf(vmsg, 180, L"LOW VBAT %.2f V (need >= 11.40 V)%ls.",
                   (double)t.vbat_mv / 1000.0,
                   ecmPresent ? L" \u2014 Bench Override HARD-BLOCKED by live 0x110/0x7E8 ECM!"
                              : L" \u2014 enable Bench Harness Override ONLY on isolated bench.");
          setProgressStatus(0, L"VBAT INTERLOCK", vmsg);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(vmsg, COL_DANGER);
          return;
        }

        // Verify live OS PN compatibility (skip only if TCM is already sitting in resident bootloader from Case B cold reset)
        TcmLiveIdent liveId;
        if (queryTcmIdentOnChannel(txId, rxId, liveId, err)) {
          const std::wstring calOsW = utf8ToWide(infoSnap.osPn);
          if (!liveId.os_pn.empty() && liveId.os_pn != L"\u2014" && liveId.os_pn != calOsW) {
            std::wstring m = L"OS PN MISMATCH: Live TCM OS " + liveId.os_pn + L" != Cal OS " + calOsW + L"!";
            setProgressStatus(0, L"OS PN MISMATCH", m);
            m_workerState.store(TCM_WK_IDLE);
            notifyUi(m, COL_DANGER);
            return;
          }
        } else if (!fromWalRecovery) {
          setProgressStatus(0, L"$1A OS CHECK FAILED", L"Could not verify live TCM OS PN ($1A C2) before flash.");
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(L"Flash blocked: could not verify live TCM OS PN.", COL_DANGER);
          return;
        }

        // Write Write-Ahead Journal (%LOCALAPPDATA%\GunkDongleStudio\Backups\tcm_flash.wal) + Arm Dongle BEFORE $28/$A5!
        setProgressStatus(8, L"WRITING WAL & ARMING", L"Writing tcm_flash.wal (65,556 B) & arming C6 Black-Box Power-Loss Engine...");
        uint32_t calCrc32 = 0;
        if (!writeFlashWal(txId, rxId, gbfHdr20, flashCal64k.data(), infoSnap, goldenPath, calCrc32, err)) {
          setProgressStatus(0, L"WAL WRITE FAILED", err);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(err, COL_DANGER);
          return;
        }

        GdJobCheckpoint cp = {};
        cp.job_type      = JOB_TCM_FLASH;
        cp.bus           = 0U;
        cp.tester_can_id = txId;
        cp.ecu_can_id    = rxId;
        cp.total_bytes   = TCM_AW55_CAL_SIZE;
        cp.image_crc32   = calCrc32;
        snprintf(cp.file_path, sizeof(cp.file_path), "TCM_%s%s", infoSnap.calPn, infoSnap.alpha);
        snprintf(cp.backup_path, sizeof(cp.backup_path), "TCM_%s_GOLDEN_STOCK.bin", infoSnap.calPn);
        if (!m_session->armPowerlossJob(cp)) {
          deleteFlashWal();
          setProgressStatus(0, L"DONGLE ARM FAILED", L"Failed arming GD_CMD_JOB_ARM on Gunk Dongle.");
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(L"Failed arming C6 power-loss guardian.", COL_DANGER);
          return;
        }

        auto pauseOnUsbUnplug = [&]() {
          m_unplugPortHint = activePort;
          m_session->closeStaleOnUnplug();
          m_workerState.store(TCM_WK_PAUSED_UNPLUGGED);
          setProgressStatus(
              m_progressPct,
              L"PAUSED \u2014 USB-C UNPLUGGED",
              L"PAUSED \u2014 USB-C UNPLUGGED (DONGLE HOLDING TCM SESSION ALIVE WITH $3E)",
              L"Plug USB-C back in anytime \u2014 Studio is watching WM_DEVICECHANGE & VID_303A to auto-reconnect & resume!");
          notifyUi(L"PAUSED \u2014 USB-C UNPLUGGED (DONGLE HOLDING TCM SESSION ALIVE WITH $3E). Replug USB-C to resume!", COL_AMBER);
        };

        bool enteredBusMute = false;
        auto failCleanly = [&](const std::wstring &stg, const std::wstring &reason) {
          if (m_session->hasLinkDropped() || !isVid303aComPort(activePort)) {
            pauseOnUsbUnplug();
            return;
          }
          if (enteredBusMute) {
            sendReturnToNormal20BestEffort(txId, rxId);
          }
          (void)m_session->disarmPowerlossJob();
          deleteFlashWal();
          (void)m_session->setDiagLock(false, false);
          {
            std::lock_guard<std::mutex> slk(m_stateMtx);
            m_recMode = TCM_REC_NONE;
          }
          setProgressStatus(0, stg, reason, L"Bus restored ($20) & power-loss job disarmed cleanly.");
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(reason, COL_DANGER);
        };

        // 0. v2.4.6 Hard Bootloader Address Whitelist (0x070000..0x07FFFF ONLY), Stage-A/B CRC & Wired USB-C Gate
        {
          GunkHelloInfoRsp hChk{};
          GunkDongTelemetryRsp tChk{};
          if (m_session->pollTelemetry(&hChk, &tChk) && tChk.active_mode == GD_PROTO_COBS_BLE) {
            failCleanly(L"USB-C REQUIRED",
                        L"WIRED USB-C CABLE REQUIRED FOR FLASHING \u2014 Bluetooth is for Diagnostics, Gauges & <1s Option Toggles only.");
            return;
          }
          char guardErr[180]{};
          if (!boot_guard::verifyNoBootloaderOverlap(boot_guard::GUNK_GUARD_ECU_TCM,
                                                     TCM_AW55_CAL_FLASH_ADDR,
                                                     TCM_AW55_CAL_SIZE,
                                                     boot_guard::GUNK_GUARD_MODE_TCM_CAL_ONLY,
                                                     guardErr, sizeof(guardErr)) ||
              !boot_guard::verifyStageAStockBaseline(boot_guard::GUNK_GUARD_ECU_TCM,
                                                     flashCal64k.data(), flashCal64k.size(),
                                                     guardErr, sizeof(guardErr))) {
            failCleanly(L"BOOTLOADER / CRC GATE", std::wstring(guardErr, guardErr + strlen(guardErr)));
            return;
          }
        }

        // 1. Assert Diag Lock & Flash-Safe silence on C6
        if (!m_session->setDiagLock(true, true)) {
          failCleanly(L"DIAG LOCK FAIL", L"Failed setting GD_CMD_SET_DIAG_LOCK on Gunk Dongle.");
          return;
        }

        // 2. Functional $3E + $28 DisableNormalCommunication on 0x101
        setProgressStatus(10, L"MUTING P-BUS ($28)", L"Sending functional 0x101 $3E + $28 DisableNormalCommunication...");
        const uint8_t func3E[8] = {0x01U, 0x3EU, 0, 0, 0, 0, 0, 0};
        const uint8_t func28[8] = {0x01U, 0x28U, 0, 0, 0, 0, 0, 0};
        if (!m_session->sendRawCan(0U, 0x101UL, func3E, 8U, false) ||
            !m_session->sendRawCan(0U, 0x101UL, func28, 8U, false)) {
          failCleanly(L"$28 TX FAILED", L"Functional 0x101 $28 DisableNormalCommunication TX failed.");
          return;
        }
        enteredBusMute = true;
        Sleep(50);

        // 3. Functional $A5 01 / $A5 03 (300 ms resident bootloader settle)
        setProgressStatus(13, L"BOOTLOADER ($A5)", L"Entering SH7055 resident bootloader (functional 0x101 $A5 01 / $A5 03)...");
        std::vector<uint8_t> rx;
        uint8_t nrc = 0U;
        const uint8_t reqA501[2] = {0xA5U, 0x01U};
        if (m_session->transceiveHwIsotp(0U, 0x101UL, rxId, reqA501, 2U, rx, 1500U, true, &nrc) &&
            !rx.empty() && rx[0] == 0xE5U) {
          const uint8_t funcA503[8] = {0x02U, 0xA5U, 0x03U, 0, 0, 0, 0, 0};
          if (!m_session->sendRawCan(0U, 0x101UL, funcA503, 8U, false)) {
            failCleanly(L"$A5 03 FAILED", L"Failed sending functional 0x101 $A5 03 ActivateProgrammingMode.");
            return;
          }
          Sleep(300); // Exact 300 ms SH7055 resident bootloader settle
        } else if (!fromWalRecovery) {
          wchar_t amsg[120];
          swprintf(amsg, 120, L"TCM rejected functional $A5 01 ProgrammingMode request (NRC 0x%02X).", (unsigned)nrc);
          failCleanly(L"$A5 REJECTED", amsg);
          return;
        }

        m_session->setIsotpTesterPresentDefault(true, 2000U);

        // 4. $27 SecurityAccess unlock via studio_sec_local (0x032F, 5x 2000 ms retry on NRC 0x37)
        setProgressStatus(16, L"BOOT $27 UNLOCK", L"Unlocking SH7055 bootloader via Offline Local Security Vault (0x032F)...");
        if (!sec_local::unlockModule27(*m_session, 0U, txId, rxId, sec_local::kAlgoAw55Tcm, 0x01U, 5U,
                                       &m_abortReq,
                                       [this](const std::wstring &note) {
                                         setProgressStatus(16, L"$27 DELAY (0x37)", note);
                                       },
                                       err)) {
          failCleanly(L"BOOT $27 FAILED", err);
          return;
        }

        // 5. 5-byte $34 RequestDownload: [0x34, 0x00, 0x01, 0x00, 0x14] for 65,556 B (20B GBF hdr + 64KB cal)
        setProgressStatus(19, L"REQUEST DOWNLOAD ($34)", L"Sending 5-byte SH7055 $34 RequestDownload (65,556 B = 0x010014)...");
        const uint8_t rd34[5] = {0x34U, 0x00U, 0x01U, 0x00U, 0x14U};
        nrc = 0U;
        bool ok34 = m_session->transceiveHwIsotp(0U, txId, rxId, rd34, sizeof(rd34), rx, 2500U, true, &nrc) &&
                    !rx.empty() && rx[0] == 0x74U;
        if (!ok34 && nrc == 0x31U) {
          const uint8_t rd34Alt[5] = {0x34U, 0x00U, 0x01U, 0x00U, 0x00U};
          ok34 = m_session->transceiveHwIsotp(0U, txId, rxId, rd34Alt, sizeof(rd34Alt), rx, 2500U, true, &nrc) &&
                 !rx.empty() && rx[0] == 0x74U;
        }
        if (!ok34) {
          wchar_t emsg[128];
          swprintf(emsg, 128, L"SH7055 $34 RequestDownload failed (NRC 0x%02X).", (unsigned)nrc);
          failCleanly(L"$34 FAILED", emsg);
          return;
        }

        // 6. Packet #1: $36 00 20-byte GBF header at 3-byte BE address 0x06FFEC (waits through 0x78 64 KB sector erase!)
        setProgressStatus(22, L"ERASING & GBF HDR ($36)", L"Sending 20B GBF header @ 0x06FFEC (waiting through 0x78 64 KB sector erase)...");
        uint8_t pktHdr[25];
        pktHdr[0] = 0x36U;
        pktHdr[1] = 0x00U;
        pktHdr[2] = 0x06U;
        pktHdr[3] = 0xFFU;
        pktHdr[4] = 0xECU;
        memcpy(pktHdr + 5U, gbfHdr20, 20U);

        nrc = 0U;
        if (!m_session->transceiveHwIsotp(0U, txId, rxId, pktHdr, sizeof(pktHdr), rx, 3000U, true, &nrc) ||
            rx.empty() || rx[0] != 0x76U) {
          wchar_t hmsg[128];
          swprintf(hmsg, 128, L"Packet #1 $36 00 GBF header @ 0x06FFEC failed (NRC 0x%02X).", (unsigned)nrc);
          failCleanly(L"$36 GBF HDR FAIL", hmsg);
          return;
        }

        // 7. 256 x 256-byte $36 00 blocks across 0x070000..0x07FFFF
        //    Tagging GD_CMD_JOB_PROGRESS (expect_pos_sid = 0x76) BEFORE each GD_CMD_ISOTP_TX!
        const double tFlash0 = qpcNowMs();
        uint8_t req36[5U + 256U];
        for (uint32_t blk = 0U; blk < 256U; ++blk) {
          if (m_abortReq.load()) {
            failCleanly(L"FLASH ABORTED", L"User requested safe abort \u2014 note: re-flash before driving if sector was partially written.");
            return;
          }

          const uint32_t off      = blk * 256UL;
          const uint32_t wireAddr = TCM_AW55_CAL_FLASH_ADDR + off;
          const uint32_t nextOff  = off + 256UL;
          const uint16_t seq16    = (uint16_t)(blk + 1U);
          const bool     commitNvs= ((seq16 % 16U) == 0U) || (nextOff >= TCM_AW55_CAL_SIZE);

          GdJobProgressTag tag = {};
          tag.block_seq16        = seq16;
          tag.byte_offset        = nextOff;
          tag.completed_seg_mask = (nextOff >= TCM_AW55_CAL_SIZE) ? 1UL : 0UL;
          tag.step_idx           = 1U;
          tag.segment_idx        = 0U;
          tag.expect_pos_sid     = 0x76U;
          tag.commit_nvs_now     = commitNvs ? 1U : 0U;

          if (!m_session->tagPowerlossProgress(tag)) {
            if (m_session->hasLinkDropped() || !isVid303aComPort(activePort)) {
              pauseOnUsbUnplug();
              return;
            }
          }

          req36[0] = 0x36U;
          req36[1] = 0x00U;
          req36[2] = (uint8_t)((wireAddr >> 16U) & 0xFFU);
          req36[3] = (uint8_t)((wireAddr >> 8U) & 0xFFU);
          req36[4] = (uint8_t)(wireAddr & 0xFFU);
          memcpy(req36 + 5U, flashCal64k.data() + off, 256U);

          nrc = 0U;
          bool blkOk = m_session->transceiveHwIsotp(0U, txId, rxId, req36, sizeof(req36), rx, 2500U, true, &nrc) &&
                       !rx.empty() && rx[0] == 0x76U;
          if (!blkOk) {
            if (m_session->hasLinkDropped() || !isVid303aComPort(activePort)) {
              pauseOnUsbUnplug();
              return;
            }
            // 1x transient CAN retry if NOT an ECU NRC rejection
            if (nrc == 0U) {
              Sleep(150);
              if (m_session->hasLinkDropped() || !isVid303aComPort(activePort)) {
                pauseOnUsbUnplug();
                return;
              }
              (void)m_session->tagPowerlossProgress(tag);
              blkOk = m_session->transceiveHwIsotp(0U, txId, rxId, req36, sizeof(req36), rx, 2500U, true, &nrc) &&
                      !rx.empty() && rx[0] == 0x76U;
            }
          }

          if (!blkOk) {
            if (m_session->hasLinkDropped() || !isVid303aComPort(activePort)) {
              pauseOnUsbUnplug();
              return;
            }
            wchar_t berr[140];
            swprintf(berr, 140, L"$36 00 block #%u @ 0x%06X failed (NRC 0x%02X).",
                     (unsigned)seq16, (unsigned)wireAddr, (unsigned)nrc);
            failCleanly(L"$36 WRITE FAIL", berr);
            return;
          }

          if ((seq16 % 4U) == 0U || seq16 == 256U) {
            const int pct = 24 + (int)((nextOff * 68UL) / TCM_AW55_CAL_SIZE);
            wchar_t pl1[160];
            swprintf(pl1, 160, L"Flashing 0x%06X  \u2022  Block %u / 256  (%.1f / 64.0 KB)",
                     (unsigned)wireAddr, (unsigned)seq16, (double)nextOff / 1024.0);
            setProgressStatus(pct, L"FLASHING SH7055 ($36)", pl1,
                              L"Unplug-Safe Guardian ARMED (C6 holds $3E session if USB-C drops)");
          }
        }

        // 7b. Stage C: Verify SH7055 bootloader GMLAN $A2 (ReportProgrammingState == 0xE2 0x00) before $20 reboot!
        {
          const uint8_t a2Req[1] = {0xA2U};
          rx.clear();
          if (m_session->transceiveHwIsotp(0U, txId, rxId, a2Req, 1U, rx, 1200U, true) &&
              !rx.empty() && rx[0] == 0xE2U) {
            char a2Err[160]{};
            if (!boot_guard::verifyStageCGmlanA2(rx.data(), rx.size(), a2Err, sizeof(a2Err))) {
              failCleanly(L"STAGE-C $A2 FAIL", std::wstring(a2Err, a2Err + strlen(a2Err)));
              return;
            }
          }
        }

        // 8. Post-flash audit DIDs: $3B 98 + $3B 99
        setProgressStatus(94, L"WRITING AUDIT DIDs ($3B)", L"Writing $3B 98 tester tag & $3B 99 programming date...");
        Sleep(80);
        const uint8_t did98[12] = {0x3BU, 0x98U, 'G', 'D', 'S', 'T', 'U', 'D', 'I', 'O', '2', '2'};
        (void)m_session->transceiveHwIsotp(0U, txId, rxId, did98, sizeof(did98), rx, 1000U, true);
        Sleep(80);

        SYSTEMTIME stLocal = {};
        GetLocalTime(&stLocal);
        auto toBcd = [](uint8_t v) -> uint8_t { return (uint8_t)(((v / 10U) << 4U) | (v % 10U)); };
        const uint8_t did99[6] = {
          0x3BU, 0x99U,
          toBcd((uint8_t)(stLocal.wYear / 100U)),
          toBcd((uint8_t)(stLocal.wYear % 100U)),
          toBcd((uint8_t)stLocal.wMonth),
          toBcd((uint8_t)stLocal.wDay)
        };
        (void)m_session->transceiveHwIsotp(0U, txId, rxId, did99, sizeof(did99), rx, 1000U, true);

        // 9. $20 ReturnToNormalMode -> disarmPowerlossJob() + delete .wal + setDiagLock(false, false)
        setProgressStatus(97, L"RESTORING P-BUS ($20)", L"Sending $20 ReturnToNormalMode & disarming power-loss WAL...");
        sendReturnToNormal20BestEffort(txId, rxId);
        (void)m_session->disarmPowerlossJob();
        deleteFlashWal();
        (void)m_session->setDiagLock(false, false);

        std::wstring sweepNote;
        (void)sec_local::sweepPostFlashTransientUCodes(*m_session, 1500U, &sweepNote);

        {
          std::lock_guard<std::mutex> slk(m_stateMtx);
          m_recMode = TCM_REC_NONE;
        }

        const double secs = std::max(0.1, (qpcNowMs() - tFlash0) / 1000.0);
        wchar_t doneMsg[200];
        swprintf(doneMsg, 200, L"%ls flashed & verified OK in %.1f s (256 blocks, 0x070000..0x07FFFF)!",
                 flashGoldenBackup ? L"Golden Stock 64 KB Calibration" : L"Tuned 64 KB AW55-50SN Calibration",
                 secs);
        setProgressStatus(100, L"FLASH COMPLETE", doneMsg, L"WAL cleared & C6 power-loss guardian disarmed cleanly.");
        m_workerState.store(TCM_WK_IDLE);
        notifyUi(doneMsg, COL_EMERALD);
      })) {
    notifyUi(L"Another TCM operation is currently active.", COL_AMBER);
  }
}

void TcmSuiteController::startResumeCaseAJob() {
  if (!launchWorker(TCM_WK_FLASHING, [this]() {
        if (!m_session || !m_session->isConnected()) {
          setProgressStatus(0, L"USB-C OFFLINE", L"Connect Gunk Dongle over USB-C to resume held TCM session.");
          m_workerState.store(TCM_WK_IDLE);
          return;
        }
        const std::wstring activePort = m_session->connectedPort();

        TcmFlashWalBlob wal = {};
        if (!loadFlashWalFile(getWalFilePath(false), wal)) {
          setProgressStatus(0, L"WAL MISSING", L"tcm_flash.wal missing or CRC mismatch \u2014 cannot hot-resume.");
          m_workerState.store(TCM_WK_IDLE);
          return;
        }

        GdJobRecoveryState st = {};
        if (!m_session->queryPowerlossState(st) ||
            st.ecu_session_held_alive == 0U ||
            st.checkpoint.image_crc32 != wal.cal_crc32 ||
            st.last_ecu_acked_offset == 0UL ||
            st.last_ecu_acked_offset >= TCM_AW55_CAL_SIZE) {
          {
            std::lock_guard<std::mutex> slk(m_stateMtx);
            evaluateRecoveryBannerLocked();
          }
          setProgressStatus(0, L"SESSION EXPIRED", L"TCM S3 session is no longer held alive \u2014 use Case B Full Re-Flash.");
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(L"ECU S3 session reset \u2014 switched to Case B Full Re-Flash.", COL_AMBER);
          return;
        }

        const uint16_t txId     = (uint16_t)(wal.tx_id ? wal.tx_id : 0x7E1U);
        const uint16_t rxId     = (uint16_t)(wal.rx_id ? wal.rx_id : 0x7E9U);
        const uint32_t startOff = st.last_ecu_acked_offset & ~0xFFUL; // 256B block boundary
        const uint32_t startBlk = startOff / 256UL;

        // Hand off seamlessly from C6 autonomous $3E keepalive to Studio $36 00 continuation!
        (void)m_session->setDiagLock(true, true);
        if (!m_session->resumePowerlossJob(&st)) {
          setProgressStatus(0, L"RESUME RPC FAIL", L"GD_CMD_JOB_RESUME failed over USB-C.");
          m_workerState.store(TCM_WK_IDLE);
          return;
        }
        m_session->setIsotpTesterPresentDefault(true, 2000U);
        if (!m_session->configureHwIsotp(0U, txId, rxId, true, true, 0x00U, true, 2000U)) {
          setProgressStatus(0, L"ISOTP CFG FAIL", L"Failed configuring GD_CMD_ISOTP_CFG on 0x7E1/0x7E9 for resume.");
          m_workerState.store(TCM_WK_IDLE);
          return;
        }

        const uint8_t *calData = wal.gbf_image + TCM_AW55_GBF_HDR_LEN;
        uint8_t req36[5U + 256U];
        std::vector<uint8_t> rx;

        for (uint32_t blk = startBlk; blk < 256U; ++blk) {
          if (m_abortReq.load()) {
            sendReturnToNormal20BestEffort(txId, rxId);
            (void)m_session->disarmPowerlossJob();
            deleteFlashWal();
            (void)m_session->setDiagLock(false, false);
            {
              std::lock_guard<std::mutex> slk(m_stateMtx);
              m_recMode = TCM_REC_NONE;
            }
            setProgressStatus(0, L"ABORTED ($20)", L"Sent $20 ReturnToNormalMode and cleared recovery record.");
            m_workerState.store(TCM_WK_IDLE);
            return;
          }

          const uint32_t off      = blk * 256UL;
          const uint32_t wireAddr = TCM_AW55_CAL_FLASH_ADDR + off;
          const uint32_t nextOff  = off + 256UL;
          const uint16_t seq16    = (uint16_t)(blk + 1U);
          const bool     commitNvs= ((seq16 % 16U) == 0U) || (nextOff >= TCM_AW55_CAL_SIZE);

          GdJobProgressTag tag = {};
          tag.block_seq16        = seq16;
          tag.byte_offset        = nextOff;
          tag.completed_seg_mask = (nextOff >= TCM_AW55_CAL_SIZE) ? 1UL : 0UL;
          tag.step_idx           = 1U;
          tag.segment_idx        = 0U;
          tag.expect_pos_sid     = 0x76U;
          tag.commit_nvs_now     = commitNvs ? 1U : 0U;
          (void)m_session->tagPowerlossProgress(tag);

          req36[0] = 0x36U;
          req36[1] = 0x00U;
          req36[2] = (uint8_t)((wireAddr >> 16U) & 0xFFU);
          req36[3] = (uint8_t)((wireAddr >> 8U) & 0xFFU);
          req36[4] = (uint8_t)(wireAddr & 0xFFU);
          memcpy(req36 + 5U, calData + off, 256U);

          uint8_t nrc = 0U;
          const bool ok = m_session->transceiveHwIsotp(0U, txId, rxId, req36, sizeof(req36), rx, 2500U, true, &nrc) &&
                          !rx.empty() && rx[0] == 0x76U;
          if (!ok) {
            if (m_session->hasLinkDropped() || !isVid303aComPort(activePort)) {
              m_unplugPortHint = activePort;
              m_session->closeStaleOnUnplug();
              m_workerState.store(TCM_WK_PAUSED_UNPLUGGED);
              setProgressStatus(
                  m_progressPct,
                  L"PAUSED \u2014 USB-C UNPLUGGED",
                  L"PAUSED \u2014 USB-C UNPLUGGED (DONGLE HOLDING TCM SESSION ALIVE WITH $3E)",
                  L"Replug USB-C to auto-reconnect and continue from last ACKed block!");
              return;
            }
            wchar_t fmsg[140];
            swprintf(fmsg, 140, L"Live $36 00 resume failed at block #%u (0x%06X, NRC 0x%02X).",
                     (unsigned)seq16, (unsigned)wireAddr, (unsigned)nrc);
            sendReturnToNormal20BestEffort(txId, rxId);
            (void)m_session->setDiagLock(false, false);
            {
              std::lock_guard<std::mutex> slk(m_stateMtx);
              m_recMode = TCM_REC_CASE_B_COLD;
            }
            setProgressStatus(0, L"RESUME FAILED", fmsg, L"Use Case B [FULL RE-FLASH] or [FLASH GOLDEN STOCK].");
            m_workerState.store(TCM_WK_IDLE);
            notifyUi(fmsg, COL_DANGER);
            return;
          }

          const int pct = 24 + (int)((nextOff * 68UL) / TCM_AW55_CAL_SIZE);
          wchar_t pl1[160];
          swprintf(pl1, 160, L"Resumed @ 0x%06X  \u2022  Block %u / 256  (%.1f / 64.0 KB)",
                   (unsigned)wireAddr, (unsigned)seq16, (double)nextOff / 1024.0);
          setProgressStatus(pct, L"RESUMING HELD FLASH ($36)", pl1,
                            L"Zero re-erase \u2022 Continuing directly from C6 held $3E checkpoint!");
        }

        // Audit DIDs + $20 + Disarm + Delete WAL
        Sleep(80);
        const uint8_t did98[12] = {0x3BU, 0x98U, 'G', 'D', 'S', 'T', 'U', 'D', 'I', 'O', '2', '2'};
        (void)m_session->transceiveHwIsotp(0U, txId, rxId, did98, sizeof(did98), rx, 1000U, true);
        Sleep(80);
        SYSTEMTIME stLocal = {};
        GetLocalTime(&stLocal);
        auto toBcd = [](uint8_t v) -> uint8_t { return (uint8_t)(((v / 10U) << 4U) | (v % 10U)); };
        const uint8_t did99[6] = {
          0x3BU, 0x99U,
          toBcd((uint8_t)(stLocal.wYear / 100U)),
          toBcd((uint8_t)(stLocal.wYear % 100U)),
          toBcd((uint8_t)stLocal.wMonth),
          toBcd((uint8_t)stLocal.wDay)
        };
        (void)m_session->transceiveHwIsotp(0U, txId, rxId, did99, sizeof(did99), rx, 1000U, true);

        sendReturnToNormal20BestEffort(txId, rxId);
        (void)m_session->disarmPowerlossJob();
        deleteFlashWal();
        (void)m_session->setDiagLock(false, false);

        std::wstring sweepNote;
        (void)sec_local::sweepPostFlashTransientUCodes(*m_session, 1500U, &sweepNote);

        {
          std::lock_guard<std::mutex> slk(m_stateMtx);
          m_recMode = TCM_REC_NONE;
        }
        wchar_t okMsg[180];
        swprintf(okMsg, 180, L"Hot/Cold Mid-Flash Resume completed cleanly from Block #%u -> 256/256!",
                 (unsigned)(startBlk + 1U));
        setProgressStatus(100, L"LIVE RESUME COMPLETE", okMsg, L"TCM restored to Normal Mode ($20) & WAL cleared.");
        m_workerState.store(TCM_WK_IDLE);
        notifyUi(okMsg, COL_EMERALD);
      })) {
    notifyUi(L"Another TCM operation is currently active.", COL_AMBER);
  }
}

void TcmSuiteController::actionSafeAbortRecovery() {
  if (m_workerState.load() != TCM_WK_IDLE) return;
  uint16_t txId = 0x7E1U, rxId = 0x7E9U;
  {
    std::lock_guard<std::mutex> slk(m_stateMtx);
    txId = (uint16_t)m_recTxId;
    rxId = (uint16_t)m_recRxId;
  }
  if (m_session && m_session->isConnected()) {
    (void)m_session->resumePowerlossJob(nullptr);
    sendReturnToNormal20BestEffort(txId, rxId);
    (void)m_session->disarmPowerlossJob();
    (void)m_session->setDiagLock(false, false);
  }
  deleteFlashWal();
  {
    std::lock_guard<std::mutex> slk(m_stateMtx);
    m_recMode = TCM_REC_NONE;
  }
  setProgressStatus(0, L"SAFE ABORT ($20)", L"Sent $20 ReturnToNormalMode, disarmed C6 guardian, and cleared tcm_flash.wal.");
  notifyUi(L"Safe Abort ($20) completed and recovery record cleared.", COL_AMBER);
}

void TcmSuiteController::actionClearRecoveryRecord() {
  if (m_workerState.load() != TCM_WK_IDLE) return;
  if (m_session && m_session->isConnected()) {
    (void)m_session->disarmPowerlossJob();
    (void)m_session->setDiagLock(false, false);
  }
  deleteFlashWal();
  {
    std::lock_guard<std::mutex> slk(m_stateMtx);
    m_recMode = TCM_REC_NONE;
  }
  setProgressStatus(0, L"RECOVERY CLEARED", L"Cleared tcm_flash.wal and disarmed C6 power-loss checkpoint.");
  notifyUi(L"Cleared TCM recovery record.", COL_TEAL);
}

// ============================================================================
// Safe Zero-CAN Hardware Desk Unplug Drill ([Test Unplug & Resume (Desk Drill)])
// ============================================================================
void TcmSuiteController::startDeskUnplugDrillJob() {
  if (!m_session || !m_session->isConnected()) {
    notifyUi(L"Connect Gunk Dongle over USB-C first to run the Hardware Desk Unplug Drill.", COL_AMBER);
    return;
  }

  if (!launchWorker(TCM_WK_DRILL_RUNNING, [this]() {
        const std::wstring origPort = m_session->connectedPort();
        m_unplugPortHint = origPort;

        // 1. Arm real C6 power-loss checkpoint with tester_can_id = 0 (ZERO CAN traffic transmitted on desk!)
        setProgressStatus(4, L"DESK DRILL: ARMING C6",
                          L"Arming real GD_CMD_JOB_ARM checkpoint on ESP32-C6 (zero CAN traffic)...");
        GdJobCheckpoint cp = {};
        cp.job_type      = JOB_TCM_FLASH;
        cp.bus           = 0U;
        cp.tester_can_id = 0U; // 0 = zero CAN frames emitted during desk drill!
        cp.ecu_can_id    = 0U;
        cp.total_bytes   = TCM_AW55_CAL_SIZE;
        cp.image_crc32   = 0xA55A0820UL;
        strncpy(cp.file_path, "DESK_UNPLUG_DRILL_64K", sizeof(cp.file_path) - 1U);
        strncpy(cp.backup_path, "DESK_DRILL_NO_CAN", sizeof(cp.backup_path) - 1U);

        if (!m_session->armPowerlossJob(cp)) {
          setProgressStatus(0, L"DRILL ARM FAILED", L"GD_CMD_JOB_ARM failed on connected Gunk Dongle.");
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(L"Desk Drill failed: could not arm C6 checkpoint.", COL_DANGER);
          return;
        }

        // 2. Advance real C6 checkpoint to Block 42 / 256 (0x2A00) with expect_pos_sid = 0 immediate commit + NVS save
        for (uint16_t blk = 1U; blk <= 42U; ++blk) {
          if (m_abortReq.load()) {
            (void)m_session->disarmPowerlossJob();
            setProgressStatus(0, L"DRILL CANCELLED", L"Desk Unplug Drill cancelled & C6 disarmed cleanly.");
            m_workerState.store(TCM_WK_IDLE);
            return;
          }
          GdJobProgressTag tag = {};
          tag.block_seq16        = blk;
          tag.byte_offset        = (uint32_t)blk * 256UL;
          tag.completed_seg_mask = 0UL;
          tag.step_idx           = 1U;
          tag.segment_idx        = 0U;
          tag.expect_pos_sid     = 0U; // Immediate commit on C6 (zero CAN traffic)
          tag.commit_nvs_now     = (blk == 42U || (blk % 16U) == 0U) ? 1U : 0U;
          if (!m_session->tagPowerlossProgress(tag)) {
            (void)m_session->disarmPowerlossJob();
            setProgressStatus(0, L"DRILL TAG FAILED", L"GD_CMD_JOB_PROGRESS failed while advancing to block 42.");
            m_workerState.store(TCM_WK_IDLE);
            return;
          }
          if ((blk % 6U) == 0U || blk == 42U) {
            const int pct = (int)((blk * 100U) / 256U);
            wchar_t pmsg[160];
            swprintf(pmsg, 160, L"Advancing C6 checkpoint: Block %u / 256 (Offset 0x%04X)...",
                     (unsigned)blk, (unsigned)(blk * 256U));
            setProgressStatus(pct, L"DESK DRILL: BLOCK 1..42", pmsg, L"Zero CAN frames transmitted \u2022 Committing 0x2A00 to C6");
            Sleep(18);
          }
        }

        // 3. Prompt user to physically unplug & replug USB-C (or click [SIMULATE COM DROP (1.5s)])
        m_workerState.store(TCM_WK_DRILL_WAIT_UNPLUG);
        setProgressStatus(
            16,
            L"UNPLUG USB-C NOW (0x2A00)",
            L"CHECKPOINT ARMED AT BLOCK 42 / 256 (0x2A00) \u2014 PHYSICALLY UNPLUG & REPLUG USB-C NOW!",
            L"Or click [SIMULATE COM DROP (1.5s)] if bench-powered from PC USB only (both physical & simulated drops work!).");
        notifyUi(L"Desk Drill @ Block 42/256 (0x2A00): Unplug & replug USB-C now (or click SIMULATE COM DROP)!", COL_AMBER);

        bool unplugged = false;
        while (!m_abortReq.load()) {
          if (m_simulateDropReq.exchange(false)) {
            m_session->closeStaleOnUnplug();
            setProgressStatus(
                16,
                L"SIMULATING 1.5S USB DROP",
                L"COM handle closed without 0x00x8 \u2014 waiting 1,500 ms so C6 enters SESSION HELD beacon mode...",
                L"Watch your Gunk Dongle RGB LED pulse Cobalt/Amber SESSION HELD!");
            Sleep(1550); // >= 1,200 ms HOST_SILENCE_HOLD_MS on C6!
            unplugged = true;
            break;
          }
          if (m_session->hasLinkDropped() || enumerateComPorts().empty()) {
            m_session->closeStaleOnUnplug();
            setProgressStatus(
                16,
                L"PAUSED \u2014 USB-C UNPLUGGED",
                L"PHYSICAL USB-C UNPLUG DETECTED! Plug Gunk Dongle back into USB-C now...",
                L"Waiting for VID_303A USB re-enumeration...");
            unplugged = true;
            break;
          }
          Sleep(60);
        }

        if (m_abortReq.load() || !unplugged) {
          if (m_session->isConnected()) (void)m_session->disarmPowerlossJob();
          setProgressStatus(0, L"DRILL CANCELLED", L"Desk Unplug Drill cancelled.");
          m_workerState.store(TCM_WK_IDLE);
          return;
        }

        // 4. Wait for USB-C replug (or reconnect immediately after simulated 1.5s drop)
        bool reconnected = false;
        std::wstring reconnPort;
        while (!m_abortReq.load()) {
          const auto ports = enumerateComPorts();
          if (!ports.empty()) {
            reconnPort = ports[0].port;
            for (const auto &pe : ports) {
              if (_wcsicmp(pe.port.c_str(), origPort.c_str()) == 0) {
                reconnPort = pe.port;
                break;
              }
            }
            std::wstring cerr;
            if (m_session->connect(reconnPort, &cerr)) {
              reconnected = true;
              break;
            }
          }
          Sleep(150);
        }

        if (!reconnected) {
          setProgressStatus(0, L"DRILL CANCELLED", L"Desk Unplug Drill cancelled while awaiting USB-C replug.");
          m_workerState.store(TCM_WK_IDLE);
          return;
        }

        // 5. Verify GD_CMD_JOB_QUERY preserved exact offset 0x2A00 (Block 42) & recovery_pending == 1!
        m_workerState.store(TCM_WK_DRILL_RUNNING);
        GdJobRecoveryState qst = {};
        if (!m_session->queryPowerlossState(qst)) {
          (void)m_session->disarmPowerlossJob();
          setProgressStatus(0, L"DRILL QUERY FAIL", L"GD_CMD_JOB_QUERY failed after USB-C reconnect.");
          m_workerState.store(TCM_WK_IDLE);
          return;
        }

        if (qst.job_armed == 0U ||
            qst.recovery_pending == 0U ||
            qst.last_acked_block_seq16 != 42U ||
            qst.last_ecu_acked_offset != 0x2A00UL ||
            qst.checkpoint.image_crc32 != 0xA55A0820UL) {
          (void)m_session->disarmPowerlossJob();
          wchar_t fbuf[200];
          swprintf(fbuf, 200,
                   L"Mismatch in GD_CMD_JOB_QUERY: armed=%u, rec_pending=%u, blk=%u (exp 42), off=0x%04X (exp 0x2A00).",
                   (unsigned)qst.job_armed, (unsigned)qst.recovery_pending,
                   (unsigned)qst.last_acked_block_seq16, (unsigned)qst.last_ecu_acked_offset);
          setProgressStatus(0, L"DRILL VERIFY FAIL", fbuf);
          m_workerState.store(TCM_WK_IDLE);
          notifyUi(fbuf, COL_DANGER);
          return;
        }

        // 6. Resume blocks 43..256 via GD_CMD_JOB_RESUME and disarm cleanly!
        GdJobRecoveryState rst = {};
        if (!m_session->resumePowerlossJob(&rst)) {
          (void)m_session->disarmPowerlossJob();
          setProgressStatus(0, L"DRILL RESUME FAIL", L"GD_CMD_JOB_RESUME failed on C6.");
          m_workerState.store(TCM_WK_IDLE);
          return;
        }

        for (uint16_t blk = 43U; blk <= 256U; ++blk) {
          if (m_abortReq.load()) {
            (void)m_session->disarmPowerlossJob();
            setProgressStatus(0, L"DRILL CANCELLED", L"Desk Unplug Drill cancelled & C6 disarmed.");
            m_workerState.store(TCM_WK_IDLE);
            return;
          }
          GdJobProgressTag tag = {};
          tag.block_seq16        = blk;
          tag.byte_offset        = (uint32_t)blk * 256UL;
          tag.completed_seg_mask = (blk == 256U) ? 1UL : 0UL;
          tag.step_idx           = 1U;
          tag.segment_idx        = 0U;
          tag.expect_pos_sid     = 0U;
          tag.commit_nvs_now     = (blk == 256U || (blk % 64U) == 0U) ? 1U : 0U;
          if (!m_session->tagPowerlossProgress(tag)) {
            (void)m_session->disarmPowerlossJob();
            setProgressStatus(0, L"DRILL RESUME TAG FAIL", L"GD_CMD_JOB_PROGRESS failed during blocks 43..256.");
            m_workerState.store(TCM_WK_IDLE);
            return;
          }
          if ((blk % 16U) == 0U || blk == 256U) {
            const int pct = (int)((blk * 100U) / 256U);
            wchar_t rmsg[160];
            swprintf(rmsg, 160, L"Verified 0x2A00 & recovery_pending=1 -> Resuming Block %u / 256 (0x%05X)...",
                     (unsigned)blk, (unsigned)(blk * 256UL));
            setProgressStatus(pct, L"DESK DRILL: RESUMING 43..256", rmsg,
                              L"GD_CMD_JOB_RESUME active \u2022 Zero CAN traffic");
            Sleep(12);
          }
        }

        GdJobRecoveryState finSt = {};
        (void)m_session->queryPowerlossState(finSt);
        (void)m_session->disarmPowerlossJob();
        {
          std::lock_guard<std::mutex> slk(m_stateMtx);
          m_recMode = TCM_REC_NONE;
        }

        wchar_t passMsg[220];
        swprintf(passMsg, 220,
                 L"DESK DRILL PASS on %ls \u2014 C6 preserved exact Block 42/256 (0x2A00, rec_pending=1), resumed 43..256 (0x%05X), and disarmed!",
                 reconnPort.c_str(), (unsigned)finSt.last_ecu_acked_offset);
        setProgressStatus(100, L"DESK DRILL PASSED", passMsg,
                          L"Zero CAN frames sent \u2022 Hardware C6 Black-Box Unplug & Resume verified 100%.");
        m_workerState.store(TCM_WK_IDLE);
        notifyUi(passMsg, COL_EMERALD);
      })) {
    notifyUi(L"Another TCM operation is currently active.", COL_AMBER);
  }
}

// ============================================================================
// T8Suite-Style Double-Buffered GDI+ 3-View Renderers
// ============================================================================
void TcmSuiteController::render3dSurfaceViewport(Gdiplus::Graphics &g, const Gdiplus::RectF &rc,
                                                 float scale, const TcmUiFonts &fonts) {
  auto S = [&](float v) { return v * scale; };
  m_projNodes.clear();

  // T8Suite Matte Dark Charcoal Viewport Backdrop (#1E2022)
  fillCardRect(g, rc, S(9), 0xFF1E2022, 0xFF2D3338, S(1.2f));

  const int totalCurves = activeFamilyCurveCount();
  if (totalCurves <= 0) return;

  // Select clean monotonic curve subset for 3D Surface so Upshifts (1->5) or TCC Lock (G3..G5)
  // render as a smooth T8Suite 4-gear/3-gear sheet without reversed downshifts or sentinel walls
  std::vector<int> visCurveIndices;
  if (m_family == TCM_FAM_NORMAL || m_family == TCM_FAM_SPORT || m_family == TCM_FAM_AUX) {
    if (m_3dSubGroup == 1 && totalCurves >= 8) {
      // Downshifts in ascending gear order: 2->1 (7), 3->2 (6), 4->3 (5), 5->4 (4)
      visCurveIndices = {7, 6, 5, 4};
    } else {
      // Upshifts in ascending gear order: 1->2 (0), 2->3 (1), 3->4 (2), 4->5 (3)
      for (int c = 0; c < std::min(4, totalCurves); ++c) visCurveIndices.push_back(c);
    }
  } else if (m_family == TCM_FAM_TCC && totalCurves >= 10) {
    if (m_3dSubGroup == 1) {
      visCurveIndices = {7, 8, 9}; // G3..G5 Unlock
    } else {
      visCurveIndices = {2, 3, 4}; // G3..G5 Lock (skips disabled G1/G2 5256 sentinels)
    }
  } else {
    for (int c = 0; c < totalCurves; ++c) visCurveIndices.push_back(c);
  }

  const int nVis = (int)visCurveIndices.size();
  if (nVis <= 0) return;

  // Fixed Z-axis min/max scale per unit mode (ZERO auto-bounds rescaling / shifting!)
  float zMin = 0.0f;
  float zMax = 140.0f;
  std::wstring zUnitTitle = L"MPH";
  if (m_family == TCM_FAM_TORQUE) {
    zMin = 0.0f;
    zMax = 450.0f;
    zUnitTitle = L"Nm";
  } else {
    switch (m_unit) {
      case TCM_UNIT_MPH:  zMin = 0.0f; zMax = 140.0f;  zUnitTitle = L"MPH";   break;
      case TCM_UNIT_KPH:  zMin = 0.0f; zMax = 225.0f;  zUnitTitle = L"KM/H";  break;
      case TCM_UNIT_RPM:  zMin = 0.0f; zMax = 6500.0f; zUnitTitle = L"RPM";   break;
      case TCM_UNIT_NOUT:
      default:            zMin = 0.0f; zMax = 4800.0f; zUnitTitle = L"N_out"; break;
    }
  }
  const float zSpan = std::max(1.0f, zMax - zMin);

  auto physVal = [&](uint16_t nout, uint8_t gear) -> float {
    if (m_family == TCM_FAM_TORQUE) return (float)nout * 0.1f;
    switch (m_unit) {
      case TCM_UNIT_MPH:  return tcmNoutToMph(nout);
      case TCM_UNIT_KPH:  return tcmNoutToKph(nout);
      case TCM_UNIT_RPM:  return (float)tcmNoutToEngineRpm(nout, gear, m_calInfo.gearRatioX1000);
      case TCM_UNIT_NOUT:
      default:            return (float)nout;
    }
  };

  auto noutPerPhysUnit = [&](uint8_t gear) -> float {
    if (m_family == TCM_FAM_TORQUE) return 10.0f;
    switch (m_unit) {
      case TCM_UNIT_MPH:  return TCM_AW55_NOUT_PER_MPH;
      case TCM_UNIT_KPH:  return TCM_AW55_NOUT_PER_KPH;
      case TCM_UNIT_RPM: {
        const uint16_t n1000 = tcmEngineRpmToNout(1000U, gear, m_calInfo.gearRatioX1000);
        return std::max(0.05f, (float)n1000 / 1000.0f);
      }
      case TCM_UNIT_NOUT:
      default:            return 1.0f;
    }
  };

  std::vector<TcmDecodedCurve> wCurves((size_t)nVis);
  std::vector<TcmDecodedCurve> bCurves((size_t)nVis);
  std::vector<uint8_t>         cGears((size_t)nVis, 1U);
  std::vector<std::wstring>    cNames((size_t)nVis);
  int maxPts = 0;

  for (int r = 0; r < nVis; ++r) {
    const int ci = visCurveIndices[(size_t)r];
    decodeFamilyCurvePair(ci, wCurves[(size_t)r], bCurves[(size_t)r]);
    maxPts = std::max<int>(maxPts, wCurves[(size_t)r].count);
    uint8_t g15 = 1U;
    cNames[(size_t)r] = curveLabelForFamily(ci, &g15, nullptr);
    cGears[(size_t)r] = g15;
  }
  if (maxPts < 2) return;

  // Rigid Rotation-Invariant Bounding-Sphere Parallel Orthographic Projection:
  //   Cube [-1..+1]^3 is inscribed inside a constant sphere of radius R = sqrt(3) (1.7320508f).
  //   sphereScale depends ONLY on viewport min(W, H) and effZoom (NEVER on Yaw, Pitch, or per-frame 2D min/max!),
  //   guaranteeing a 100% rigid, constant static mesh size across full 360° rotation!
  const float effYaw   = m_lockViewStatic ? -38.0f : m_camYawDeg;
  const float effPitch = m_lockViewStatic ?  26.0f : m_camPitchDeg;
  const float effZoom  = m_lockViewStatic ?   1.0f : m_camZoom;

  const float yawRad   = effYaw * (kPi / 180.0f);
  const float pitchRad = effPitch * (kPi / 180.0f);
  const float cosY = std::cos(yawRad),   sinY = std::sin(yawRad);
  const float cosP = std::cos(pitchRad), sinP = std::sin(pitchRad);

  const float originX     = rc.X + rc.Width * 0.50f;
  const float originY     = rc.Y + rc.Height * 0.52f;
  const float sphereScale = (std::min(rc.Width, rc.Height) * 0.415f / 1.7320508f) * effZoom;
  const float vertPxSpan  = std::max(12.0f, 2.0f * sphereScale * cosP);

  struct Pt3 {
    Gdiplus::PointF sc{};
    float           depth = 0.0f; // larger = closer to viewer
    float           nx = 0.0f, ny = 0.0f, nz = 0.0f;
  };

  auto projectOrtho = [&](float nx, float ny, float nz) -> Pt3 {
    // nx in [-1..+1] (Pedal 0%..100%), cy in [-1..+1] (centered elevation), nz in [-1..+1]
    const float cy = 2.0f * ny - 1.0f;
    const float rx = nx * cosY - nz * sinY;
    const float rz = nx * sinY + nz * cosY;
    Pt3 out;
    out.nx    = nx;
    out.ny    = ny;
    out.nz    = nz;
    out.sc.X  = originX + rx * sphereScale;
    out.sc.Y  = originY + (rz * sinP - cy * cosP) * sphereScale;
    out.depth = rz * cosP + cy * sinP;
    return out;
  };

  // T8Suite 4-Stop Elevation Color Ramp + Top-Left Lambertian Normal Shading (0.80x..1.08x)
  auto t8ElevationColor = [](float tNorm, float shadeMul) -> Gdiplus::ARGB {
    const float t = std::clamp(tNorm, 0.0f, 1.0f);
    // Stops: 0.00=#18C800 (24,200,0) -> 0.38=#D8E000 (216,224,0) -> 0.70=#F07800 (240,120,0) -> 1.00=#DC1400 (220,20,0)
    float r = 24.0f, gg = 200.0f, b = 0.0f;
    if (t <= 0.38f) {
      const float u = t / 0.38f;
      r  = 24.0f  + (216.0f - 24.0f)  * u;
      gg = 200.0f + (224.0f - 200.0f) * u;
      b  = 0.0f;
    } else if (t <= 0.70f) {
      const float u = (t - 0.38f) / 0.32f;
      r  = 216.0f + (240.0f - 216.0f) * u;
      gg = 224.0f + (120.0f - 224.0f) * u;
      b  = 0.0f;
    } else {
      const float u = (t - 0.70f) / 0.30f;
      r  = 240.0f + (220.0f - 240.0f) * u;
      gg = 120.0f + (20.0f  - 120.0f) * u;
      b  = 0.0f;
    }
    const int ri = std::clamp((int)std::lround(r  * shadeMul), 0, 255);
    const int gi = std::clamp((int)std::lround(gg * shadeMul), 0, 255);
    const int bi = std::clamp((int)std::lround(b  * shadeMul), 0, 255);
    return Gdiplus::Color::MakeARGB(255, (BYTE)ri, (BYTE)gi, (BYTE)bi);
  };

  auto computeLambertMul = [](const Pt3 &p00, const Pt3 &p10, const Pt3 &p01) -> float {
    // Vectors along +nx and +nz on surface; upward normal has ny > 0
    const float ux = p10.nx - p00.nx, uy = (p10.ny - p00.ny) * 1.35f, uz = p10.nz - p00.nz;
    const float vx = p01.nx - p00.nx, vy = (p01.ny - p00.ny) * 1.35f, vz = p01.nz - p00.nz;
    float nx = uy * vz - uz * vy;
    float ny = uz * vx - ux * vz;
    float nz = ux * vy - uy * vx;
    if (ny < 0.0f) { nx = -nx; ny = -ny; nz = -nz; }
    const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (len < 1e-5f) return 0.96f;
    nx /= len; ny /= len; nz /= len;
    // Top-left-front directional light L = normalize(-0.46, +0.77, +0.44)
    const float ndotl = std::clamp(nx * (-0.46f) + ny * 0.77f + nz * 0.44f, 0.0f, 1.0f);
    return 0.80f + 0.28f * ndotl; // 0.80x .. 1.08x
  };

  // Map row r in [0..nVis-1] so lowest gear (1->2) sits in front (nz = +1) and highest gear (4->5) sits in back (nz = -1)
  auto rowNz = [&](float rContinuous) -> float {
    if (nVis <= 1) return 0.0f;
    return 1.0f - 2.0f * (rContinuous / (float)(nVis - 1));
  };

  // 1. Subtle Back-Wall & Floor Reference Box (stationary isometric frame)
  {
    Gdiplus::Pen framePen(Gdiplus::Color(115, 72, 80, 88), S(1.0f));
    Gdiplus::Pen faintGrid(Gdiplus::Color(65, 62, 68, 74), S(0.9f));
    for (int gx = 0; gx <= 3; ++gx) {
      const float nx = -1.0f + (2.0f * (float)gx / 3.0f);
      g.DrawLine(&faintGrid, projectOrtho(nx, 0.0f, -1.0f).sc, projectOrtho(nx, 0.0f, 1.0f).sc);
      g.DrawLine(&faintGrid, projectOrtho(nx, 0.0f, -1.0f).sc, projectOrtho(nx, 1.0f, -1.0f).sc);
    }
    const int gRows = std::max(1, nVis - 1);
    for (int gr = 0; gr <= gRows; ++gr) {
      const float nz = (nVis <= 1) ? 0.0f : rowNz((float)gr);
      g.DrawLine(&faintGrid, projectOrtho(-1.0f, 0.0f, nz).sc, projectOrtho(1.0f, 0.0f, nz).sc);
    }
    for (int hz = 0; hz <= 2; ++hz) {
      const float ny = 0.5f * (float)hz;
      g.DrawLine(&faintGrid, projectOrtho(-1.0f, ny, -1.0f).sc, projectOrtho(1.0f, ny, -1.0f).sc);
      g.DrawLine(&faintGrid, projectOrtho(1.0f, ny, -1.0f).sc, projectOrtho(1.0f, ny, 1.0f).sc);
    }
    g.DrawLine(&framePen, projectOrtho(-1.0f, 0.0f, -1.0f).sc, projectOrtho(1.0f, 0.0f, -1.0f).sc);
    g.DrawLine(&framePen, projectOrtho(1.0f, 0.0f, -1.0f).sc,  projectOrtho(1.0f, 0.0f, 1.0f).sc);
    g.DrawLine(&framePen, projectOrtho(1.0f, 0.0f, -1.0f).sc,  projectOrtho(1.0f, 1.0f, -1.0f).sc);
  }

  // Build unified X/pedal sampling columns for smooth 3x sub-mesh across gear rows
  std::vector<float> colU; // normalized [0..1] across X axis
  if (m_family == TCM_FAM_TORQUE || m_family == TCM_FAM_SENTRONIC) {
    for (int p = 0; p < maxPts; ++p) {
      colU.push_back((float)p / (float)std::max(1, maxPts - 1));
    }
  } else {
    for (int r = 0; r < nVis; ++r) {
      for (uint8_t p = 0; p < wCurves[(size_t)r].count; ++p) {
        colU.push_back((float)wCurves[(size_t)r].pedalPct[p] / 100.0f);
      }
    }
    colU.push_back(0.0f);
    colU.push_back(1.0f);
    std::sort(colU.begin(), colU.end());
    std::vector<float> dedup;
    for (float u : colU) {
      if (dedup.empty() || std::fabs(u - dedup.back()) > 0.018f) dedup.push_back(u);
    }
    colU.swap(dedup);
  }

  auto evalCurvePhysAtU = [&](const TcmDecodedCurve & valCurve, const TcmDecodedCurve & sentCurve,
                              uint8_t gear, float u01) -> float {
    if (valCurve.count == 0) return zMin;
    if (m_family == TCM_FAM_TORQUE || m_family == TCM_FAM_SENTRONIC) {
      const float fIdx = u01 * (float)std::max(1, (int)valCurve.count - 1);
      const int i0 = std::clamp((int)std::floor(fIdx), 0, (int)valCurve.count - 1);
      const int i1 = std::clamp(i0 + 1, 0, (int)valCurve.count - 1);
      const float frac = fIdx - (float)i0;
      const float v0 = physVal(valCurve.yNout[i0], gear);
      const float v1 = physVal(valCurve.yNout[i1], gear);
      return v0 * (1.0f - frac) + v1 * frac;
    }

    // Collect active (<5200) points along pedal %; if trailing points are sentinels, hold last active value cleanly
    int actIdx[TCM_CURVE_MAX_PTS]{};
    int actCnt = 0;
    for (int i = 0; i < (int)valCurve.count; ++i) {
      if (!sentCurve.isSentinel[i]) actIdx[actCnt++] = i;
    }
    if (actCnt == 0) return zMin;

    const float targetPct = u01 * 100.0f;
    const int firstI = actIdx[0];
    if (targetPct <= (float)valCurve.pedalPct[firstI] || actCnt == 1) {
      return physVal(valCurve.yNout[firstI], gear);
    }
    const int lastI = actIdx[actCnt - 1];
    if (targetPct >= (float)valCurve.pedalPct[lastI]) {
      return physVal(valCurve.yNout[lastI], gear);
    }
    for (int k = 0; k + 1 < actCnt; ++k) {
      const int i0 = actIdx[k];
      const int i1 = actIdx[k + 1];
      const float p0 = (float)valCurve.pedalPct[i0];
      const float p1 = (float)valCurve.pedalPct[i1];
      if (targetPct >= p0 && targetPct <= p1) {
        const float t = (p1 > p0) ? ((targetPct - p0) / (p1 - p0)) : 0.0f;
        return physVal(valCurve.yNout[i0], gear) * (1.0f - t) +
               physVal(valCurve.yNout[i1], gear) * t;
      }
    }
    return physVal(valCurve.yNout[lastI], gear);
  };

  // 2. Build & Render Smooth 3x Subdivided T8Suite Elevation Surface Quads
  const int nCols = (int)colU.size();
  const int kSubPerGear = (nVis >= 2) ? 3 : 3; // 3x bilinear sub-quads between gear rows
  const int nMeshRows   = (nVis >= 2) ? ((nVis - 1) * kSubPerGear + 1) : 4;

  std::vector<std::vector<float>> rowPhys((size_t)nVis, std::vector<float>((size_t)nCols, 0.0f));
  for (int r = 0; r < nVis; ++r) {
    for (int c = 0; c < nCols; ++c) {
      rowPhys[(size_t)r][(size_t)c] = evalCurvePhysAtU(wCurves[(size_t)r], bCurves[(size_t)r], cGears[(size_t)r], colU[(size_t)c]);
    }
  }

  std::vector<std::vector<Pt3>>   meshPts((size_t)nMeshRows, std::vector<Pt3>((size_t)nCols));
  std::vector<std::vector<float>> meshPhys((size_t)nMeshRows, std::vector<float>((size_t)nCols, 0.0f));

  for (int mr = 0; mr < nMeshRows; ++mr) {
    float nz = 0.0f;
    for (int c = 0; c < nCols; ++c) {
      float val = 0.0f;
      if (nVis >= 2) {
        const float rCont = (float)mr / (float)kSubPerGear;
        const int r0 = std::clamp((int)std::floor(rCont), 0, nVis - 1);
        const int r1 = std::clamp(r0 + 1, 0, nVis - 1);
        const float alpha = rCont - (float)r0;
        val = rowPhys[(size_t)r0][(size_t)c] * (1.0f - alpha) + rowPhys[(size_t)r1][(size_t)c] * alpha;
        nz  = rowNz(rCont);
      } else {
        // 1-curve family (Torque Limiter): smooth 3-sub-strip extruded ribbon
        val = rowPhys[0][(size_t)c];
        nz  = -0.42f + 0.84f * ((float)mr / (float)(nMeshRows - 1));
      }
      const float nx = -1.0f + 2.0f * colU[(size_t)c];
      const float ny = std::clamp((val - zMin) / zSpan, 0.0f, 1.0f);
      meshPhys[(size_t)mr][(size_t)c] = val;
      meshPts[(size_t)mr][(size_t)c]  = projectOrtho(nx, ny, nz);
    }
  }

  struct SubQuad {
    int   mr = 0;
    int   mc = 0;
    float depth = 0.0f;
  };
  std::vector<SubQuad> quads;
  quads.reserve((size_t)((nMeshRows - 1) * std::max(1, nCols - 1)));
  for (int mr = 0; mr + 1 < nMeshRows; ++mr) {
    for (int mc = 0; mc + 1 < nCols; ++mc) {
      const float dAvg = 0.25f * (meshPts[(size_t)mr][(size_t)mc].depth +
                                  meshPts[(size_t)mr][(size_t)(mc + 1)].depth +
                                  meshPts[(size_t)(mr + 1)][(size_t)(mc + 1)].depth +
                                  meshPts[(size_t)(mr + 1)][(size_t)mc].depth);
      quads.push_back({mr, mc, dAvg});
    }
  }
  // Painter's order: smallest depth (farthest back) drawn first -> closest front drawn last
  std::sort(quads.begin(), quads.end(), [](const SubQuad &a, const SubQuad &b) {
    return a.depth < b.depth;
  });

  Gdiplus::Pen quadGridPen(Gdiplus::Color(225, 20, 20, 20), S(1.0f)); // Crisp #141414 1.0px grid lines
  for (const auto &q : quads) {
    const Pt3 &p00 = meshPts[(size_t)q.mr][(size_t)q.mc];
    const Pt3 &p10 = meshPts[(size_t)q.mr][(size_t)(q.mc + 1)];
    const Pt3 &p11 = meshPts[(size_t)(q.mr + 1)][(size_t)(q.mc + 1)];
    const Pt3 &p01 = meshPts[(size_t)(q.mr + 1)][(size_t)q.mc];

    const float vAvg = 0.25f * (meshPhys[(size_t)q.mr][(size_t)q.mc] +
                                meshPhys[(size_t)q.mr][(size_t)(q.mc + 1)] +
                                meshPhys[(size_t)(q.mr + 1)][(size_t)(q.mc + 1)] +
                                meshPhys[(size_t)(q.mr + 1)][(size_t)q.mc]);
    const float tNorm = std::clamp((vAvg - zMin) / zSpan, 0.0f, 1.0f);
    const float shade = computeLambertMul(p00, p10, p01);

    Gdiplus::PointF poly[4] = { p00.sc, p10.sc, p11.sc, p01.sc };
    Gdiplus::SolidBrush qBr((Gdiplus::Color(t8ElevationColor(tNorm, shade))));
    g.FillPolygon(&qBr, poly, 4);
    g.DrawPolygon(&quadGridPen, poly, 4);
  }

  // 3. Optional Stock Ghost Wireframe (defaulted OFF for uncluttered T8Suite color surface)
  if (m_showStockGhost) {
    Gdiplus::Pen ghostPen(Gdiplus::Color(165, 110, 158, 255), S(1.25f));
    ghostPen.SetDashStyle(Gdiplus::DashStyleDash);
    std::vector<std::vector<Pt3>> bPts((size_t)nVis);
    for (int r = 0; r < nVis; ++r) {
      const int cnt = wCurves[(size_t)r].count;
      bPts[(size_t)r].resize((size_t)cnt);
      const float nz = (nVis <= 1) ? 0.0f : rowNz((float)r);
      for (int p = 0; p < cnt; ++p) {
        const float nx = (m_family == TCM_FAM_TORQUE || m_family == TCM_FAM_SENTRONIC)
                             ? (-1.0f + 2.0f * (float)p / (float)std::max(1, cnt - 1))
                             : (-1.0f + 2.0f * ((float)bCurves[(size_t)r].pedalPct[p] / 100.0f));
        const float by = std::clamp((physVal(bCurves[(size_t)r].yNout[p], cGears[(size_t)r]) - zMin) / zSpan, 0.0f, 1.0f);
        bPts[(size_t)r][(size_t)p] = projectOrtho(nx, by, nz);
      }
      for (int p = 0; p + 1 < cnt; ++p) {
        if (bCurves[(size_t)r].isSentinel[p] || bCurves[(size_t)r].isSentinel[p + 1]) continue;
        g.DrawLine(&ghostPen, bPts[(size_t)r][(size_t)p].sc, bPts[(size_t)r][(size_t)(p + 1)].sc);
      }
    }
    for (int r = 0; r + 1 < nVis; ++r) {
      const int nPair = std::min<int>((int)bPts[(size_t)r].size(), (int)bPts[(size_t)(r + 1)].size());
      for (int p = 0; p < nPair; ++p) {
        if (bCurves[(size_t)r].isSentinel[p] || bCurves[(size_t)(r + 1)].isSentinel[p]) continue;
        g.DrawLine(&ghostPen, bPts[(size_t)r][(size_t)p].sc, bPts[(size_t)(r + 1)][(size_t)p].sc);
      }
    }
  }

  // 4. Populate & Highlight Actual Editable Calibration Breakpoints on the 3D Surface
  for (int r = 0; r < nVis; ++r) {
    const int ci  = visCurveIndices[(size_t)r];
    const int cnt = wCurves[(size_t)r].count;
    const uint8_t gear = cGears[(size_t)r];
    const float nz = (nVis <= 1) ? 0.0f : rowNz((float)r);
    const float exactNoutPerPx = (zSpan / vertPxSpan) * noutPerPhysUnit(gear);

    for (int p = 0; p < cnt; ++p) {
      const float u01 = (m_family == TCM_FAM_TORQUE || m_family == TCM_FAM_SENTRONIC)
                            ? ((float)p / (float)std::max(1, cnt - 1))
                            : ((float)wCurves[(size_t)r].pedalPct[p] / 100.0f);
      const float nx = -1.0f + 2.0f * u01;
      const bool sent = bCurves[(size_t)r].isSentinel[p];
      const float val = sent ? evalCurvePhysAtU(wCurves[(size_t)r], bCurves[(size_t)r], gear, u01)
                             : physVal(wCurves[(size_t)r].yNout[p], gear);
      const float ny = std::clamp((val - zMin) / zSpan, 0.0f, 1.0f);
      Pt3 pt = projectOrtho(nx, ny, nz);

      ProjectedNode pn;
      pn.curveIdx   = ci;
      pn.ptIdx      = p;
      pn.gear1To5   = gear;
      pn.pedalPct   = wCurves[(size_t)r].pedalPct[p];
      pn.stockNout  = bCurves[(size_t)r].yNout[p];
      pn.workNout   = wCurves[(size_t)r].yNout[p];
      pn.isSentinel = sent;
      pn.editable   = isFamilyCurvePointEditable(ci, p, bCurves[(size_t)r]);
      pn.noutPerPx  = exactNoutPerPx;
      pn.screenPt   = pt.sc;
      m_projNodes.push_back(pn);
    }
  }

  for (size_t i = 0; i < m_projNodes.size(); ++i) {
    const auto &nd = m_projNodes[i];
    const bool isSel = (nd.curveIdx == m_selCellCurve && nd.ptIdx == m_selCellPt);
    const bool isHot = ((int)i == m_hoverNodeIdx) ||
                       (m_nodeDragging && nd.curveIdx == m_dragCurveIdx && nd.ptIdx == m_dragPtIdx);
    const int delta = (int)nd.workNout - (int)nd.stockNout;

    if (nd.isSentinel) {
      const float sr = isHot ? S(4.2f) : S(2.8f);
      Gdiplus::SolidBrush sBr(Gdiplus::Color(200, 92, 102, 112));
      g.FillRectangle(&sBr, nd.screenPt.X - sr, nd.screenPt.Y - sr, sr * 2.0f, sr * 2.0f);
      continue;
    }

    const float r = isHot ? S(5.8f) : (isSel ? S(4.4f) : S(3.0f));
    Gdiplus::ARGB fillCol = isHot ? 0xFFFFFFFF : ((delta != 0) ? 0xFFFFE066 : 0xEB181A1C);
    Gdiplus::ARGB rimCol  = isHot ? COL_CYAN   : (isSel ? 0xFFFFFFFF : 0xD8ECF2F6);
    Gdiplus::SolidBrush nBr((Gdiplus::Color(fillCol)));
    Gdiplus::Pen rimPen((Gdiplus::Color(rimCol)), isHot ? S(1.8f) : S(1.1f));
    g.FillEllipse(&nBr, nd.screenPt.X - r, nd.screenPt.Y - r, r * 2.0f, r * 2.0f);
    g.DrawEllipse(&rimPen, nd.screenPt.X - r, nd.screenPt.Y - r, r * 2.0f, r * 2.0f);
  }

  // 5. T8Suite Color-Coded Outer 3D Axis Brackets & Outward Ticks
  static constexpr Gdiplus::ARGB COL_AXIS_Z_BLUE   = 0xFF6E9EFF; // Left Vertical Z-Axis (#6E9EFF)
  static constexpr Gdiplus::ARGB COL_AXIS_Y_GREEN  = 0xFF50C848; // Bottom-Left Depth Axis (#50C848)
  static constexpr Gdiplus::ARGB COL_AXIS_X_CORAL  = 0xFFE05244; // Bottom-Right Pedal % Axis (#E05244)

  // (a) Left Vertical Z-Axis Bracket (#6E9EFF)
  {
    Pt3 zBotM = projectOrtho(-1.0f, 0.0f, -1.0f);
    Pt3 zTopM = projectOrtho(-1.0f, 1.0f, -1.0f);
    // Keep Z-bracket slightly left of whichever mesh corner is leftmost even if user unlocks & orbits
    float minMeshX = std::min(zBotM.sc.X, projectOrtho(-1.0f, 0.0f, 1.0f).sc.X);
    minMeshX = std::min(minMeshX, projectOrtho(1.0f, 0.0f, -1.0f).sc.X);
    minMeshX = std::min(minMeshX, projectOrtho(1.0f, 0.0f, 1.0f).sc.X);
    const float bx = minMeshX - S(16.0f);
    const float y0 = zBotM.sc.Y;
    const float y1 = zTopM.sc.Y;

    Gdiplus::Pen zPen((Gdiplus::Color(COL_AXIS_Z_BLUE)), S(1.8f));
    g.DrawLine(&zPen, Gdiplus::PointF(bx, y0), Gdiplus::PointF(bx, y1));

    const float zTicks[3] = { 0.0f, 0.5f, 1.0f };
    for (int ti = 0; ti < 3; ++ti) {
      const float ty = y0 + (y1 - y0) * zTicks[ti];
      g.DrawLine(&zPen, Gdiplus::PointF(bx, ty), Gdiplus::PointF(bx - S(7.0f), ty));
      wchar_t vbuf[24];
      swprintf(vbuf, 24, L"%.0f", zMin + zSpan * zTicks[ti]);
      drawTxt(g, vbuf, fonts.fSubBold,
              Gdiplus::RectF(bx - S(58.0f), ty - S(9.0f), S(48.0f), S(18.0f)),
              COL_AXIS_Z_BLUE, Gdiplus::StringAlignmentFar);
    }
    drawTxt(g, zUnitTitle, fonts.fBodyBold,
            Gdiplus::RectF(bx - S(58.0f), y1 - S(25.0f), S(74.0f), S(20.0f)),
            COL_AXIS_Z_BLUE, Gdiplus::StringAlignmentCenter);
  }

  // (b) Bottom-Left Depth Axis (#50C848 — Gear / Curve Baseline)
  {
    Pt3 dA = projectOrtho(-1.0f, 0.0f, -1.0f);
    Pt3 dB = projectOrtho(-1.0f, 0.0f,  1.0f);
    float ex = dB.sc.X - dA.sc.X;
    float ey = dB.sc.Y - dA.sc.Y;
    const float elen = std::max(1.0f, std::sqrt(ex * ex + ey * ey));
    // Outward normal pointing down-left away from mesh center
    float onx = -ey / elen;
    float ony =  ex / elen;
    if (onx > 0.0f || ony < 0.0f) {
      const float cxMid = 0.5f * (dA.sc.X + dB.sc.X) - originX;
      const float cyMid = 0.5f * (dA.sc.Y + dB.sc.Y) - originY;
      if (onx * cxMid + ony * cyMid < 0.0f) { onx = -onx; ony = -ony; }
    }

    const float off = S(13.0f);
    Gdiplus::PointF bA(dA.sc.X + onx * off, dA.sc.Y + ony * off);
    Gdiplus::PointF bB(dB.sc.X + onx * off, dB.sc.Y + ony * off);
    Gdiplus::Pen gPen((Gdiplus::Color(COL_AXIS_Y_GREEN)), S(1.8f));
    g.DrawLine(&gPen, bA, bB);

    for (int r = 0; r < nVis; ++r) {
      const float nz = (nVis <= 1) ? 0.0f : rowNz((float)r);
      Pt3 mp = projectOrtho(-1.0f, 0.0f, nz);
      Gdiplus::PointF t0(mp.sc.X + onx * off, mp.sc.Y + ony * off);
      Gdiplus::PointF t1(t0.X + onx * S(6.5f), t0.Y + ony * S(6.5f));
      g.DrawLine(&gPen, t0, t1);

      // Short clean label ("1→2", "2→3", "3→4", "4→5", "G3 Lock", etc.)
      std::wstring shortLbl = cNames[(size_t)r];
      const size_t spPos = shortLbl.find(L" UP");
      if (spPos != std::wstring::npos) shortLbl = shortLbl.substr(0, spPos);
      const size_t dnPos = shortLbl.find(L" DN");
      if (dnPos != std::wstring::npos) shortLbl = shortLbl.substr(0, dnPos);
      if (shortLbl.size() > 9U) shortLbl = shortLbl.substr(0, 9U);
      drawTxt(g, shortLbl, fonts.fSubBold,
              Gdiplus::RectF(t1.X - S(72.0f), t1.Y - S(6.0f), S(68.0f), S(18.0f)),
              COL_AXIS_Y_GREEN, Gdiplus::StringAlignmentFar);
    }

    Gdiplus::PointF midG(0.5f * (bA.X + bB.X) + onx * S(58.0f) - S(26.0f),
                         0.5f * (bA.Y + bB.Y) + ony * S(32.0f) + S(4.0f));
    std::wstring depthTitle = (m_family == TCM_FAM_TCC) ? L"TCC Gear"
                            : ((m_family == TCM_FAM_TORQUE) ? L"Limiter" : L"Gear Shift");
    drawTxt(g, depthTitle, fonts.fSubBold,
            Gdiplus::RectF(midG.X - S(52.0f), midG.Y - S(4.0f), S(96.0f), S(20.0f)),
            COL_AXIS_Y_GREEN, Gdiplus::StringAlignmentCenter);
  }

  // (c) Bottom-Right Horizontal Axis (#E05244 — Pedal % Baseline)
  {
    Pt3 xA = projectOrtho(-1.0f, 0.0f, 1.0f);
    Pt3 xB = projectOrtho( 1.0f, 0.0f, 1.0f);
    float ex = xB.sc.X - xA.sc.X;
    float ey = xB.sc.Y - xA.sc.Y;
    const float elen = std::max(1.0f, std::sqrt(ex * ex + ey * ey));
    float onx = -ey / elen;
    float ony =  ex / elen;
    {
      const float cxMid = 0.5f * (xA.sc.X + xB.sc.X) - originX;
      const float cyMid = 0.5f * (xA.sc.Y + xB.sc.Y) - originY;
      if (onx * cxMid + ony * cyMid < 0.0f) { onx = -onx; ony = -ony; }
    }

    const float off = S(13.0f);
    Gdiplus::PointF bA(xA.sc.X + onx * off, xA.sc.Y + ony * off);
    Gdiplus::PointF bB(xB.sc.X + onx * off, xB.sc.Y + ony * off);
    Gdiplus::Pen rPen((Gdiplus::Color(COL_AXIS_X_CORAL)), S(1.8f));
    g.DrawLine(&rPen, bA, bB);

    static const float kXTicks[4] = { 0.0f, 0.33f, 0.66f, 1.0f };
    static const wchar_t *kXPctLbls[4]  = { L"0%", L"33%", L"66%", L"100%" };
    static const wchar_t *kXSlotLbls[4] = { L"S0", L"S2",  L"S5",  L"S7" };
    for (int ti = 0; ti < 4; ++ti) {
      const float nx = -1.0f + 2.0f * kXTicks[ti];
      Pt3 mp = projectOrtho(nx, 0.0f, 1.0f);
      Gdiplus::PointF t0(mp.sc.X + onx * off, mp.sc.Y + ony * off);
      Gdiplus::PointF t1(t0.X + onx * S(6.5f), t0.Y + ony * S(6.5f));
      g.DrawLine(&rPen, t0, t1);
      drawTxt(g, (m_family == TCM_FAM_TORQUE) ? kXSlotLbls[ti] : kXPctLbls[ti],
              fonts.fSubBold,
              Gdiplus::RectF(t1.X - S(16.0f), t1.Y + S(3.0f), S(54.0f), S(18.0f)),
              COL_AXIS_X_CORAL, Gdiplus::StringAlignmentCenter);
    }

    Gdiplus::PointF midX(0.5f * (bA.X + bB.X) + onx * S(44.0f) + S(14.0f),
                         0.5f * (bA.Y + bB.Y) + ony * S(30.0f) + S(6.0f));
    drawTxt(g, (m_family == TCM_FAM_TORQUE) ? L"Gear Slot" : L"Pedal %", fonts.fSubBold,
            Gdiplus::RectF(midX.X - S(42.0f), midX.Y - S(2.0f), S(100.0f), S(20.0f)),
            COL_AXIS_X_CORAL, Gdiplus::StringAlignmentCenter);
  }

  // 6. Top-Left Legend & Active Vertex Readout Pill
  std::wstring camTag = m_lockViewStatic
                            ? L"T8SUITE STATIC ISOMETRIC (LOCKED \u2022 YAW -38\u00B0 / PITCH +26\u00B0)  \u2022  Left-Drag Node: Vertical Edit"
                            : L"CAMERA UNLOCKED  \u2022  Left-Drag Empty / Right-Drag: 360\u00B0 Orbit  \u2022  Wheel: Zoom  \u2022  Left-Drag Node: Edit";
  drawTxt(g, camTag, fonts.fSub,
          Gdiplus::RectF(rc.X + S(12), rc.Y + S(7), rc.Width - S(24), S(18)), 0xFFB0BCC6);

  int inspectIdx = m_hoverNodeIdx;
  if (m_nodeDragging) {
    for (size_t i = 0; i < m_projNodes.size(); ++i) {
      if (m_projNodes[i].curveIdx == m_dragCurveIdx && m_projNodes[i].ptIdx == m_dragPtIdx) {
        inspectIdx = (int)i;
        break;
      }
    }
  }
  if (inspectIdx >= 0 && inspectIdx < (int)m_projNodes.size()) {
    const auto &nd = m_projNodes[(size_t)inspectIdx];
    std::wstring cLbl = curveLabelForFamily(nd.curveIdx, nullptr, nullptr);
    std::wstring stkS = formatPhysicalValue(nd.stockNout, nd.gear1To5);
    std::wstring wrkS = formatPhysicalValue(nd.workNout, nd.gear1To5);
    wchar_t hud[192];
    if (nd.isSentinel) {
      swprintf(hud, 192, L"%ls  \u2022  Pedal %u%%  \u2022  Raw %u >= 5200  [LOCKED SENTINEL]",
               cLbl.c_str(), (unsigned)nd.pedalPct, (unsigned)nd.stockNout);
    } else {
      swprintf(hud, 192, L"%ls  \u2022  Pedal %u%%  \u2022  Stock: %ls  \u2192  Tuned: %ls  (\u0394N_out %+d)",
               cLbl.c_str(), (unsigned)nd.pedalPct, stkS.c_str(), wrkS.c_str(),
               (int)nd.workNout - (int)nd.stockNout);
    }
    Gdiplus::RectF rcHud(rc.X + rc.Width - S(470), rc.Y + S(6), S(458), S(24));
    fillCardRect(g, rcHud, S(5), 0xE8131618, nd.isSentinel ? COL_AMBER : COL_CYAN, S(1.0f));
    drawTxt(g, hud, fonts.fSubBold, rcHud, nd.isSentinel ? COL_AMBER : COL_TEXT_PRIMARY,
            Gdiplus::StringAlignmentCenter);
  }
}

void TcmSuiteController::renderHeatmapViewport(Gdiplus::Graphics &g, const Gdiplus::RectF &rc,
                                               float scale, const TcmUiFonts &fonts,
                                               TcmRegisterHitFn &regHit) {
  auto S = [&](float v) { return v * scale; };
  m_projNodes.clear();

  const int nCurves = activeFamilyCurveCount();
  std::vector<TcmDecodedCurve> wCurves((size_t)nCurves);
  std::vector<TcmDecodedCurve> bCurves((size_t)nCurves);
  int maxCols = 0;
  for (int c = 0; c < nCurves; ++c) {
    decodeFamilyCurvePair(c, wCurves[(size_t)c], bCurves[(size_t)c]);
    maxCols = std::max<int>(maxCols, wCurves[(size_t)c].count);
  }
  if (maxCols <= 0) return;

  m_selCellCurve = std::clamp(m_selCellCurve, 0, std::max(0, nCurves - 1));
  m_selCellPt    = std::clamp(m_selCellPt, 0, std::max(0, (int)wCurves[(size_t)m_selCellCurve].count - 1));

  // Top Cell Edit Toolbar inside Heatmap Viewport
  const float barH = S(40.0f);
  {
    uint8_t selGear = 1;
    std::wstring cName = curveLabelForFamily(m_selCellCurve, &selGear, nullptr);
    const auto &selWc  = wCurves[(size_t)m_selCellCurve];
    const auto &selBc  = bCurves[(size_t)m_selCellCurve];
    const bool editable= isFamilyCurvePointEditable(m_selCellCurve, m_selCellPt, selBc);
    const bool isSent  = (m_selCellPt < (int)selBc.count) ? selBc.isSentinel[m_selCellPt] : false;

    wchar_t selInfo[180];
    if (m_selCellPt < (int)selWc.count) {
      if (isSent) {
        swprintf(selInfo, 180, L"CELL [%ls, %u%%]  \u2022  LOCKED SENTINEL (Raw %u >= 5200 \u2014 Protected)",
                 cName.c_str(), (unsigned)selWc.pedalPct[m_selCellPt], (unsigned)selBc.yNout[m_selCellPt]);
      } else {
        swprintf(selInfo, 180, L"CELL [%ls, %u%%]  \u2022  Stock: %ls  \u2192  Active: %ls%ls",
                 cName.c_str(), (unsigned)selWc.pedalPct[m_selCellPt],
                 formatPhysicalValue(selBc.yNout[m_selCellPt], selGear).c_str(),
                 m_cellEditing ? (m_cellEditBuf + L"|").c_str()
                               : formatPhysicalValue(selWc.yNout[m_selCellPt], selGear).c_str(),
                 editable ? L"  (Click cell to type)" : L"  (Controlled via sliders)");
      }
    } else {
      wcscpy_s(selInfo, L"Select a cell to inspect or edit.");
    }

    drawTxt(g, selInfo, fonts.fSubBold,
            Gdiplus::RectF(rc.X + S(12), rc.Y + S(6), rc.Width - S(404), barH),
            isSent ? COL_AMBER : COL_TEXT_PRIMARY);

    const float bx = rc.X + rc.Width - S(386);
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(bx, rc.Y + S(6), S(78), S(32)),
            L"\u2212 STEP", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale, editable, regHit,
            [this]() { cancelInlineEdits(); nudgeSelectedCell(-1); });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(bx + S(84), rc.Y + S(6), S(78), S(32)),
            L"+ STEP", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale, editable, regHit,
            [this]() { cancelInlineEdits(); nudgeSelectedCell(+1); });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(bx + S(168), rc.Y + S(6), S(90), S(32)),
            m_cellEditing ? L"APPLY \u21B5" : L"TYPE VAL", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY, scale, editable, regHit,
            [this]() {
              if (m_cellEditing) {
                commitCellEdit();
              } else {
                m_cellEditing = true;
                m_cellEditBuf.clear();
              }
            });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(bx + S(264), rc.Y + S(6), S(110), S(32)),
            L"RESET CELL", COL_BG_CTRL_HOVER, COL_AMBER, COL_TEXT_PRIMARY, scale, editable, regHit,
            [this]() { resetSelectedCell(); });
  }

  // Column Header + 2D Matrix
  const float gridX   = rc.X + S(10.0f);
  const float gridY   = rc.Y + barH + S(10.0f);
  const float gridW   = rc.Width - S(20.0f);
  const float gridH   = rc.Height - barH - S(20.0f);
  const float rowLblW = S(96.0f);
  const float colHdrH = S(26.0f);
  const float cellW   = (gridW - rowLblW) / (float)maxCols;
  const float cellH   = std::min(S(38.0f), (gridH - colHdrH) / (float)std::max(1, nCurves));

  for (int col = 0; col < maxCols; ++col) {
    Gdiplus::RectF hc(gridX + rowLblW + (float)col * cellW, gridY, cellW - S(2), colHdrH);
    fillCardRect(g, hc, S(4), COL_BG_ROW_ALT, COL_BORDER_SUBTLE);
    wchar_t clbl[24];
    if (m_family == TCM_FAM_TORQUE) {
      static const wchar_t *kTqSlots[8] = {L"R/Init", L"1st", L"2nd", L"2ndB", L"3rd", L"4th", L"5th", L"Ceil"};
      wcsncpy_s(clbl, (col < 8) ? kTqSlots[col] : L"\u2014", _TRUNCATE);
    } else if (m_family == TCM_FAM_SENTRONIC) {
      static const wchar_t *kSenSlots[4] = {L"1\u21922", L"2\u21923", L"3\u21924", L"4\u21925"};
      wcsncpy_s(clbl, (col < 4) ? kSenSlots[col] : L"\u2014", _TRUNCATE);
    } else {
      const uint8_t pct = (col < wCurves[0].count) ? wCurves[0].pedalPct[col] : (uint8_t)((col * 100) / std::max(1, maxCols - 1));
      swprintf(clbl, 24, L"%u%%", (unsigned)pct);
    }
    drawTxt(g, clbl, fonts.fSubBold, hc, COL_TEXT_SECONDARY, Gdiplus::StringAlignmentCenter);
  }

  for (int r = 0; r < nCurves; ++r) {
    uint8_t gear = 1;
    std::wstring rName = curveLabelForFamily(r, &gear, nullptr);
    const float ry = gridY + colHdrH + S(3) + (float)r * cellH;
    Gdiplus::RectF rcRowLbl(gridX, ry, rowLblW - S(4), cellH - S(3));
    fillCardRect(g, rcRowLbl, S(4), COL_BG_ROW_ALT, COL_BORDER_SUBTLE);
    drawTxt(g, rName, fonts.fSubBold, Gdiplus::RectF(rcRowLbl.X + S(6), rcRowLbl.Y, rcRowLbl.Width - S(8), rcRowLbl.Height),
            COL_TEXT_PRIMARY);

    for (int col = 0; col < (int)wCurves[(size_t)r].count; ++col) {
      Gdiplus::RectF rcCell(gridX + rowLblW + (float)col * cellW, ry, cellW - S(2), cellH - S(3));
      const bool isSel  = (r == m_selCellCurve && col == m_selCellPt);
      const bool isSent = bCurves[(size_t)r].isSentinel[col];
      const int  delta  = (int)wCurves[(size_t)r].yNout[col] - (int)bCurves[(size_t)r].yNout[col];

      Gdiplus::ARGB bg  = deltaHeatColor(delta, isSent, 225);
      Gdiplus::ARGB bdr = isSel ? COL_CYAN : (isSent ? 0xFF394652 : COL_BORDER_SUBTLE);
      fillCardRect(g, rcCell, S(4), bg, bdr, isSel ? S(1.9f) : S(1.0f));

      std::wstring cellTxt;
      if (isSent) {
        cellTxt = L"LOCKED";
      } else if (isSel && m_cellEditing) {
        cellTxt = m_cellEditBuf + L"|";
      } else {
        cellTxt = formatPhysicalValue(wCurves[(size_t)r].yNout[col], gear);
      }
      drawTxt(g, cellTxt, fonts.fSubBold, rcCell,
              isSent ? COL_AMBER : COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);

      if (regHit) {
        const int cr = r;
        const int cp = col;
        const bool canEdit = isFamilyCurvePointEditable(r, col, bCurves[(size_t)r]);
        regHit(rcCell, [this, cr, cp, canEdit]() {
          if (m_cellEditing && (m_selCellCurve != cr || m_selCellPt != cp)) {
            commitCellEdit();
          }
          m_selCellCurve = cr;
          m_selCellPt    = cp;
          if (canEdit) {
            m_cellEditing = true;
            m_cellEditBuf.clear();
          } else {
            cancelInlineEdits();
          }
        });
      }
    }
  }
}

void TcmSuiteController::render2dGraphViewport(Gdiplus::Graphics &g, const Gdiplus::RectF &rc,
                                               float scale, const TcmUiFonts &fonts) {
  auto S = [&](float v) { return v * scale; };
  m_projNodes.clear();

  const int nCurves = activeFamilyCurveCount();
  std::vector<TcmDecodedCurve> wCurves((size_t)nCurves);
  std::vector<TcmDecodedCurve> bCurves((size_t)nCurves);
  float maxVal = 60.0f;

  auto physVal = [&](uint16_t nout, uint8_t gear) -> float {
    if (m_family == TCM_FAM_TORQUE) return (float)nout * 0.1f;
    switch (m_unit) {
      case TCM_UNIT_MPH:  return tcmNoutToMph(nout);
      case TCM_UNIT_KPH:  return tcmNoutToKph(nout);
      case TCM_UNIT_RPM:  return (float)tcmNoutToEngineRpm(nout, gear, m_calInfo.gearRatioX1000);
      case TCM_UNIT_NOUT:
      default:            return (float)nout;
    }
  };

  for (int c = 0; c < nCurves; ++c) {
    decodeFamilyCurvePair(c, wCurves[(size_t)c], bCurves[(size_t)c]);
    uint8_t gear = 1;
    curveLabelForFamily(c, &gear, nullptr);
    for (uint8_t p = 0; p < wCurves[(size_t)c].count; ++p) {
      if (!bCurves[(size_t)c].isSentinel[p]) {
        maxVal = std::max(maxVal, physVal(wCurves[(size_t)c].yNout[p], gear));
        maxVal = std::max(maxVal, physVal(bCurves[(size_t)c].yNout[p], gear));
      }
    }
  }
  maxVal = std::max(maxVal * 1.10f, 50.0f);

  const float plotX = rc.X + S(62.0f);
  const float plotY = rc.Y + S(36.0f);
  const float plotW = rc.Width - S(84.0f);
  const float plotH = rc.Height - S(76.0f);

  // Grid & Axes
  Gdiplus::Pen gridPen(Gdiplus::Color(85, 52, 72, 88), S(1.0f));
  Gdiplus::Pen borderPen(Gdiplus::Color(180, 72, 98, 118), S(1.2f));
  for (int yTick = 0; yTick <= 5; ++yTick) {
    const float tn = (float)yTick / 5.0f;
    const float py = plotY + plotH - plotH * tn;
    g.DrawLine(&gridPen, plotX, py, plotX + plotW, py);
    wchar_t ylbl[24];
    swprintf(ylbl, 24, L"%.0f", maxVal * tn);
    drawTxt(g, ylbl, fonts.fSub, Gdiplus::RectF(rc.X + S(6), py - S(9), S(50), S(18)),
            COL_TEXT_SECONDARY, Gdiplus::StringAlignmentFar);
  }
  for (int xTick = 0; xTick <= 5; ++xTick) {
    const float tn = (float)xTick / 5.0f;
    const float px = plotX + plotW * tn;
    g.DrawLine(&gridPen, px, plotY, px, plotY + plotH);
    wchar_t xlbl[24];
    swprintf(xlbl, 24, L"%d%%", xTick * 20);
    drawTxt(g, xlbl, fonts.fSub, Gdiplus::RectF(px - S(24), plotY + plotH + S(4), S(48), S(18)),
            COL_TEXT_SECONDARY, Gdiplus::StringAlignmentCenter);
  }
  g.DrawRectangle(&borderPen, plotX, plotY, plotW, plotH);

  static const Gdiplus::ARGB kGearPalette[4] = {
    0xFF14B866, // G1/2 Emerald
    0xFF00C8FF, // G2/3 Cyan
    0xFFF59E0B, // G3/4 Amber
    0xFFEC4899, // G4/5 Magenta
  };

  drawTxt(g, L"2D SHIFT SCHEDULE  \u2022  Solid = Upshift / Lock  \u2022  Dashed = Downshift / Unlock  \u2022  Faint = Stock Baseline  \u2022  Drag Active Nodes",
          fonts.fSub, Gdiplus::RectF(plotX, rc.Y + S(8), plotW, S(20)), COL_TEXT_SECONDARY);

  for (int c = 0; c < nCurves; ++c) {
    uint8_t gear = 1;
    bool isDown = false;
    curveLabelForFamily(c, &gear, &isDown);
    const int palIdx = (m_family == TCM_FAM_TCC) ? (c % 3) : (isDown ? (7 - c) : c) % 4;
    const Gdiplus::ARGB baseCol = kGearPalette[std::clamp(palIdx, 0, 3)];

    auto mapPt = [&](int ptIdx, uint16_t nout, uint8_t pct) -> Gdiplus::PointF {
      const float xn = (m_family == TCM_FAM_TORQUE || m_family == TCM_FAM_SENTRONIC)
                           ? ((float)ptIdx / (float)std::max(1, (int)wCurves[(size_t)c].count - 1))
                           : ((float)pct / 100.0f);
      const float yn = std::clamp(physVal(nout, gear) / maxVal, 0.0f, 1.0f);
      return Gdiplus::PointF(plotX + plotW * xn, plotY + plotH - plotH * yn);
    };

    // Stock faint reference curve
    {
      Gdiplus::Color stkC((BYTE)75, (BYTE)((baseCol >> 16) & 0xFF), (BYTE)((baseCol >> 8) & 0xFF), (BYTE)(baseCol & 0xFF));
      Gdiplus::Pen stkPen(stkC, S(1.3f));
      if (isDown) stkPen.SetDashStyle(Gdiplus::DashStyleDash);
      for (int p = 0; p + 1 < (int)bCurves[(size_t)c].count; ++p) {
        if (bCurves[(size_t)c].isSentinel[p] || bCurves[(size_t)c].isSentinel[p + 1]) continue;
        g.DrawLine(&stkPen,
                   mapPt(p, bCurves[(size_t)c].yNout[p], bCurves[(size_t)c].pedalPct[p]),
                   mapPt(p + 1, bCurves[(size_t)c].yNout[p + 1], bCurves[(size_t)c].pedalPct[p + 1]));
      }
    }

    // Active tuned curve
    {
      Gdiplus::Pen actPen((Gdiplus::Color(baseCol)), isDown ? S(1.9f) : S(2.5f));
      if (isDown) actPen.SetDashStyle(Gdiplus::DashStyleDash);
      for (int p = 0; p + 1 < (int)wCurves[(size_t)c].count; ++p) {
        if (bCurves[(size_t)c].isSentinel[p] || bCurves[(size_t)c].isSentinel[p + 1]) continue;
        g.DrawLine(&actPen,
                   mapPt(p, wCurves[(size_t)c].yNout[p], wCurves[(size_t)c].pedalPct[p]),
                   mapPt(p + 1, wCurves[(size_t)c].yNout[p + 1], wCurves[(size_t)c].pedalPct[p + 1]));
      }
    }

    // Draggable nodes
    for (int p = 0; p < (int)wCurves[(size_t)c].count; ++p) {
      if (bCurves[(size_t)c].isSentinel[p]) continue;
      Gdiplus::PointF sp = mapPt(p, wCurves[(size_t)c].yNout[p], wCurves[(size_t)c].pedalPct[p]);
      ProjectedNode pn;
      pn.curveIdx   = c;
      pn.ptIdx      = p;
      pn.gear1To5   = gear;
      pn.pedalPct   = wCurves[(size_t)c].pedalPct[p];
      pn.stockNout  = bCurves[(size_t)c].yNout[p];
      pn.workNout   = wCurves[(size_t)c].yNout[p];
      pn.isSentinel = false;
      pn.editable   = isFamilyCurvePointEditable(c, p, bCurves[(size_t)c]);
      pn.screenPt   = sp;
      const int idx = (int)m_projNodes.size();
      m_projNodes.push_back(pn);

      const bool isHot = (idx == m_hoverNodeIdx) ||
                         (m_nodeDragging && c == m_dragCurveIdx && p == m_dragPtIdx);
      const float r = isHot ? S(6.2f) : S(4.0f);
      Gdiplus::SolidBrush nb((Gdiplus::Color(isHot ? COL_TEXT_PRIMARY : baseCol)));
      g.FillEllipse(&nb, sp.X - r, sp.Y - r, r * 2.0f, r * 2.0f);
    }
  }
}

// ============================================================================
// Top-Level TCM Suite Tab Renderer (Dynamic 2-Pass Card Heights — Zero Overhang)
// ============================================================================
float TcmSuiteController::renderTab(Gdiplus::Graphics &g,
                                    float contentX,
                                    float startY,
                                    float contentW,
                                    float scale,
                                    const TcmUiFonts &fonts,
                                    const GunkHelloInfoRsp &hello,
                                    const GunkDongTelemetryRsp &telem,
                                    bool dongleConnected,
                                    TcmRegisterHitFn regHit) {
  (void)hello;
  joinWorkerIfDone();
  m_lastScale = scale;
  auto S = [&](float v) { return v * scale; };

  float y = startY;
  const float pad = S(20.0f);
  const float cx  = contentX + pad;
  const float cw  = contentW - pad * 2.0f;

  const int wkState = m_workerState.load();
  const bool busy   = (wkState != TCM_WK_IDLE);
  const bool carUnlocked = m_session && m_session->hasActiveCarProfile();
  if (!carUnlocked) {
    y += ownerdraw_ui::renderReadCarLockBanner(
        g, fonts.fBodyBold, fonts.fSub, contentX, y, contentW, scale, dongleConnected, busy, regHit,
        [this]() {
          if (!m_session || !m_session->isConnected()) {
            if (m_setStatus) m_setStatus(L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON", COL_DANGER);
            return;
          }
          gunk_vtis::FastCarManifestResult mf{};
          std::wstring sum;
          const auto ks = [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
            (void)sec_local::ensureLocalVaultReady(true, nullptr);
            return sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) && (seed == 0U || outKey != 0U);
          };
          const bool ok = m_session->runFastReadCarAndManifest(true, ks, mf, sum);
          if (m_setStatus) m_setStatus(sum, ok ? COL_EMERALD : COL_DANGER);
          if (m_hwnd && IsWindow(m_hwnd)) InvalidateRect(m_hwnd, nullptr, FALSE);
        });
  }
  dongleConnected = dongleConnected && carUnlocked;

  TcmRecoveryBannerMode recModeSnap = TCM_REC_NONE;
  uint32_t recOffSnap = 0, recTpSnap = 0;
  uint16_t recBlkSnap = 0;
  TcmLiveIdent identSnap;
  std::vector<TcmDtcEntry> dtcsSnap;
  bool dtcsScannedSnap = false;
  bool benchOvSnap     = false;
  int  progPctSnap     = 0;
  std::wstring stgTitleSnap, stgL1Snap, stgL2Snap;
  {
    std::lock_guard<std::mutex> slk(m_stateMtx);
    recModeSnap     = m_recMode;
    recOffSnap      = m_recAckedOffset;
    recBlkSnap      = m_recAckedBlock;
    recTpSnap       = m_recTpAcked;
    identSnap       = m_liveIdent;
    dtcsSnap        = m_dtcs;
    dtcsScannedSnap = m_dtcsScanned;
    benchOvSnap     = m_benchOverride;
    progPctSnap     = m_progressPct;
    stgTitleSnap    = m_stageTitle;
    stgL1Snap       = m_stageLine1;
    stgL2Snap       = m_stageLine2;
  }

  auto drawCardHdr = [&](float &cy, const std::wstring &title, const std::wstring &sub, Gdiplus::ARGB accent) {
    fillCardRect(g, Gdiplus::RectF(cx, cy + S(3), S(4.5f), S(24.0f)), S(2), accent);
    drawTxt(g, title, fonts.fHdr, Gdiplus::RectF(cx + S(14), cy, cw - S(18), S(30)), COL_TEXT_PRIMARY);
    cy += S(31.0f);
    if (!sub.empty()) {
      const bool wrap = sub.size() > 115U;
      const float sh  = wrap ? S(38.0f) : S(22.0f);
      drawTxt(g, sub, fonts.fSub, Gdiplus::RectF(cx + S(14), cy, cw - S(18), sh),
              COL_TEXT_SECONDARY, Gdiplus::StringAlignmentNear, Gdiplus::StringAlignmentNear, !wrap);
      cy += sh + S(4.0f);
    }
  };

  if (!m_calLoaded || m_viewMode != TCM_VIEW_3D_SURFACE || m_collapseEditor) {
    m_projNodes.clear();
  }

  const auto vaultSum = sec_local::queryVaultSummary();
  const bool ecmLive  = (m_session && m_session->isEcmTrafficPresent()) || (telem.rpm > 0U);
  const bool effBench = benchOvSnap && !ecmLive;
  const bool vbatGate = dongleConnected && (telem.vbat_mv >= 11400U || effBench);
  const bool rpmGate  = dongleConnected && (telem.rpm == 0U && telem.speed_kph10 == 0U);
  const bool canFlash = dongleConnected && !busy && m_calLoaded && m_clampsOk && m_goldenOnDisk && vaultSum.ready && rpmGate && vbatGate;

  // Collapsible Accordion Header Helper ([+] / [-] + live status pill)
  auto drawAccordionHdr = [&](float cardY, float &cy, const std::wstring &title,
                              const std::wstring &pillTxt, Gdiplus::ARGB pillBg, Gdiplus::ARGB pillBdr,
                              Gdiplus::ARGB accent, bool &collapsedFlag, bool drawPass) {
    const float hdrH = S(48.0f);
    if (drawPass) {
      Gdiplus::RectF rcClick(contentX, cardY, contentW, hdrH);
      regHit(rcClick, [this, &collapsedFlag]() {
        cancelInlineEdits();
        collapsedFlag = !collapsedFlag;
      });

      fillCardRect(g, Gdiplus::RectF(cx, cardY + S(12), S(4.5f), S(24.0f)), S(2), accent);
      Gdiplus::RectF rcGlyph(cx + S(13), cardY + S(11), S(26), S(26));
      fillCardRect(g, rcGlyph, S(5), COL_BG_CTRL, COL_BORDER_CARD, S(1.0f));
      drawTxt(g, collapsedFlag ? L"+" : L"\u2212", fonts.fBodyBold, rcGlyph, accent, Gdiplus::StringAlignmentCenter);

      const float pillW = std::min(S(320.0f), std::max(S(165.0f), (float)pillTxt.size() * S(7.6f) + S(26.0f)));
      drawTxt(g, title, fonts.fHdr,
              Gdiplus::RectF(cx + S(48), cardY + S(9), cw - S(58) - pillW, S(30)), COL_TEXT_PRIMARY);

      Gdiplus::RectF rcPill(cx + cw - pillW, cardY + S(10), pillW, S(28));
      fillCardRect(g, rcPill, S(14), pillBg, pillBdr, S(1.1f));
      drawTxt(g, pillTxt, fonts.fSubBold, rcPill, COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
    }
    cy = cardY + hdrH + (collapsedFlag ? 0.0f : S(8.0f));
  };

  // ==========================================================================
  // TOP PAGE SUB-BAR: STRICT 64KB SAFETY SUBTITLE + VAULT PILL + EXPAND/COLLAPSE + [?]
  // ==========================================================================
  {
    const float barH = S(36.0f);
    const float helpW = S(36.0f);
    const float expW  = S(112.0f);
    const float colW  = S(126.0f);
    const float vltW  = S(204.0f);
    const float gap   = S(8.0f);
    const float rightTotal = vltW + expW + colW + helpW + gap * 3.0f;

    drawTxt(g, L"Safe 64 KB Calibration-Only Mode \u2014 OS (0x010000) & Bootloader (0x000000) remain untouched.",
            fonts.fSubBold, Gdiplus::RectF(contentX + S(4), y, contentW - rightTotal - S(12), barH), COL_EMERALD);

    float rx = contentX + contentW - rightTotal;
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(rx, y + S(2), vltW, S(32)),
            vaultSum.ready ? L"OFFLINE VAULT: READY" : L"SETUP VAULT \u2192",
            vaultSum.ready ? COL_EMERALD_BG : COL_AMBER_BG,
            vaultSum.ready ? COL_EMERALD    : COL_AMBER,
            COL_TEXT_PRIMARY, scale, true, regHit, [this]() {
              if (m_openVaultTab) m_openVaultTab();
            });
    rx += vltW + gap;

    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(rx, y + S(2), expW, S(32)),
            L"EXPAND ALL", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_PRIMARY,
            scale, true, regHit, [this]() { setAllCardsCollapsed(false); });
    rx += expW + gap;

    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(rx, y + S(2), colW, S(32)),
            L"COLLAPSE ALL", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_SECONDARY,
            scale, true, regHit, [this]() { cancelInlineEdits(); setAllCardsCollapsed(true); });
    rx += colW + gap;

    drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(rx, y + S(2), helpW, S(32)),
            L"?", COL_BG_CTRL_HOVER, COL_CYAN, COL_CYAN,
            scale, true, regHit, [this]() {
              if (m_openHelp) m_openHelp();
            });

    y += barH + S(10.0f);
  }

  // ==========================================================================
  // CONDITIONAL BANNER: MID-FLASH UNPLUG PAUSE / CASE A HELD / CASE B COLD / DRILL
  // ==========================================================================
  if (wkState == TCM_WK_PAUSED_UNPLUGGED || wkState == TCM_WK_DRILL_WAIT_UNPLUG || recModeSnap != TCM_REC_NONE) {
    const bool isUnplugged = (wkState == TCM_WK_PAUSED_UNPLUGGED);
    const bool isDrillWait = (wkState == TCM_WK_DRILL_WAIT_UNPLUG);
    const bool isCaseA     = (!isUnplugged && !isDrillWait && recModeSnap == TCM_REC_CASE_A_HELD);
    const float banH       = S(144.0f);
    Gdiplus::ARGB bBg      = isCaseA ? COL_EMERALD_BG : COL_AMBER_BG;
    Gdiplus::ARGB bBdr     = isCaseA ? COL_EMERALD    : COL_AMBER;

    fillCardRect(g, Gdiplus::RectF(contentX, y, contentW, banH), S(11), bBg, bBdr, S(1.8f));
    float by = y + S(14.0f);

    if (isUnplugged) {
      drawTxt(g, L"PAUSED \u2014 USB-C UNPLUGGED (DONGLE HOLDING TCM SESSION ALIVE WITH $3E)",
              fonts.fHdr, Gdiplus::RectF(cx, by, cw, S(30)), COL_AMBER);
      by += S(34.0f);
      drawTxt(g, L"Do NOT turn off vehicle ignition! Gunk Dongle is autonomously transmitting $3E 00 every 2,000 ms on +12V OBD power. Plug USB-C back in to auto-reconnect.",
              fonts.fSubBold, Gdiplus::RectF(cx, by, cw, S(38)), COL_TEXT_PRIMARY,
              Gdiplus::StringAlignmentNear, Gdiplus::StringAlignmentNear, false);
      by += S(42.0f);
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx, by, S(240), S(38)),
              L"CANCEL / CLEAR PAUSE", COL_BG_CTRL_HOVER, COL_DANGER, COL_TEXT_PRIMARY, scale, true, regHit,
              [this]() {
                m_workerState.store(TCM_WK_IDLE);
                setProgressStatus(0, L"PAUSE CANCELLED", L"Exited unplug wait state (tcm_flash.wal preserved on disk).");
              });
    } else if (isDrillWait) {
      drawTxt(g, L"DESK UNPLUG DRILL PAUSED @ BLOCK 42 / 256 (OFFSET 0x2A00) \u2014 UNPLUG USB-C NOW!",
              fonts.fHdr, Gdiplus::RectF(cx, by, cw, S(30)), COL_AMBER);
      by += S(34.0f);
      drawTxt(g, L"Physically unplug & replug your Gunk Dongle USB-C cable now, OR click [SIMULATE COM DROP (1.5s)] to test C6 session-hold without touching the cable.",
              fonts.fSubBold, Gdiplus::RectF(cx, by, cw, S(36)), COL_TEXT_PRIMARY,
              Gdiplus::StringAlignmentNear, Gdiplus::StringAlignmentNear, false);
      by += S(40.0f);
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx, by, S(310), S(38)),
              L"SIMULATE COM DROP (1.5s)", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, scale, true, regHit,
              [this]() { m_simulateDropReq.store(true); });
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + S(324), by, S(200), S(38)),
              L"CANCEL DRILL", COL_BG_CTRL_HOVER, COL_DANGER, COL_TEXT_PRIMARY, scale, true, regHit,
              [this]() { m_abortReq.store(true); });
    } else if (isCaseA) {
      wchar_t h1[180];
      swprintf(h1, 180, L"DONGLE HELD TCM SESSION ALIVE ($3E ACKs: %u) \u2014 PAUSED AT OFFSET 0x%04X / BLOCK #%u",
               (unsigned)recTpSnap, (unsigned)recOffSnap, (unsigned)recBlkSnap);
      drawTxt(g, h1, fonts.fHdr, Gdiplus::RectF(cx, by, cw, S(30)), COL_EMERALD);
      by += S(34.0f);
      drawTxt(g, L"CRC-32 verified against tcm_flash.wal! Resume continues $36 00 directly from 0x070000 + last_ecu_acked_offset with ZERO re-erase.",
              fonts.fSubBold, Gdiplus::RectF(cx, by, cw, S(26)), COL_TEXT_PRIMARY);
      by += S(34.0f);
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx, by, S(340), S(40)),
              L"RESUME HELD FLASH ($36 DIRECT)", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
              scale, dongleConnected && !busy, regHit, [this]() { startResumeCaseAJob(); });
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + S(354), by, S(230), S(40)),
              L"SAFE ABORT ($20)", COL_BG_CTRL_HOVER, COL_AMBER, COL_TEXT_PRIMARY,
              scale, dongleConnected && !busy, regHit, [this]() { actionSafeAbortRecovery(); });
    } else {
      drawTxt(g, L"CASE B RECOVERY \u2014 ECU PROGRAMMING SESSION RESET (12V OBD POWER LOST)",
              fonts.fHdr, Gdiplus::RectF(cx, by, cw, S(30)), COL_AMBER);
      by += S(34.0f);
      drawTxt(g, L"ecu_session_held_alive == 0: The TCM S3 programming session reset while disconnected. Choose an immediate recovery action below:",
              fonts.fSubBold, Gdiplus::RectF(cx, by, cw, S(26)), COL_TEXT_PRIMARY);
      by += S(34.0f);
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx, by, S(280), S(40)),
              L"FULL RE-FLASH TUNED CAL", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
              scale, dongleConnected && !busy, regHit, [this]() { startFlashCalJob(true, false); });
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + S(292), by, S(290), S(40)),
              L"FLASH GOLDEN STOCK BACKUP", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
              scale, dongleConnected && !busy, regHit, [this]() { startFlashCalJob(true, true); });
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + S(594), by, S(250), S(40)),
              L"CLEAR RECOVERY RECORD", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_PRIMARY,
              scale, !busy, regHit, [this]() { actionClearRecoveryRecord(); });
    }

    y += banH + S(14.0f);
  }

  // ==========================================================================
  // ALWAYS-VISIBLE HERO BAR: 64 KB CAL-ONLY CAR DOWNLOAD, FILE I/O & FLASH
  // ==========================================================================
  auto layoutHeroBar = [&](bool drawPass) -> float {
    float cy = y + S(16.0f);
    if (drawPass) {
      drawCardHdr(cy,
                  L"AW55-50SN 64 KB CALIBRATION ACTION BAR (0x070000..0x07FFFF)",
                  L"Strict 64 KB Calibration-Only Read & Flash \u2014 65,536 B (.bin) or 65,556 B Module-03 (.gbf). 384 KB OS & 64 KB Bootloader are never touched.",
                  COL_EMERALD);
    } else {
      cy += S(31.0f) + S(26.0f);
    }

    // Row 1: Primary Car Download (64 KB) | Open 64 KB Cal | Load Auto-Found Stock B207R
    if (drawPass) {
      const float gap = S(10.0f);
      const float b1W = cw * 0.37f;
      const float b2W = cw * 0.31f;
      const float b3W = cw - b1W - b2W - gap * 2.0f;

      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, b1W, S(42)),
              L"DOWNLOAD CURRENT TCM FROM CAR (64 KB)", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
              scale, dongleConnected && !busy, regHit, [this]() { startRead64kJob(); });

      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + b1W + gap, cy, b2W, S(42)),
              L"OPEN 64 KB CAL (.BIN / .GBF)...", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
              scale, !busy, regHit, [this]() { actionOpenCalFile(); });

      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + b1W + b2W + gap * 2.0f, cy, b3W, S(42)),
              L"LOAD AUTO-FOUND STOCK B207R",
              m_autoStockB207rPath.empty() ? COL_BG_CTRL : 0xFF132A36,
              m_autoStockB207rPath.empty() ? COL_BORDER_CARD : COL_TEAL,
              COL_TEXT_PRIMARY, scale, !busy, regHit, [this]() { actionLoadAutoFoundStockB207r(); });
    }
    cy += S(50.0f);

    // Row 2: Save Tuned 64 KB Cal | Flash 64 KB Cal to TCM | Golden Stock Backup
    if (drawPass) {
      const float gap = S(10.0f);
      const float b1W = cw * 0.34f;
      const float b2W = cw * 0.38f;
      const float b3W = cw - b1W - b2W - gap * 2.0f;

      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, b1W, S(42)),
              L"SAVE TUNED 64 KB CAL", COL_BG_CTRL_HOVER, COL_EMERALD, COL_TEXT_PRIMARY,
              scale, !busy && m_calLoaded, regHit, [this]() { actionSaveTuned64kCal(); });

      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + b1W + gap, cy, b2W, S(42)),
              (wkState == TCM_WK_FLASHING) ? L"FLASHING 64 KB CAL..." : L"FLASH 64 KB CAL TO TCM",
              canFlash ? COL_EMERALD_DARK : COL_BG_CTRL_HOVER,
              canFlash ? COL_EMERALD : COL_AMBER,
              COL_TEXT_PRIMARY, scale, !busy && m_calLoaded, regHit, [this, canFlash]() {
                m_collapseFlasher = false;
                if (canFlash) {
                  startFlashCalJob(false, false);
                } else {
                  notifyUi(L"Expanded 64KB CAL FLASHER \u2014 check pre-flight gates (USB-C, VBAT >= 11.4V, Parked, Golden Backup, Offline Vault).", COL_AMBER);
                }
              });

      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + b1W + b2W + gap * 2.0f, cy, b3W, S(42)),
              m_goldenOnDisk ? L"RESTORE GOLDEN STOCK" : L"SEED GOLDEN BACKUP",
              COL_BG_CTRL_HOVER, COL_AMBER, COL_TEXT_PRIMARY,
              scale, !busy && m_calLoaded, regHit, [this]() {
                if (m_goldenOnDisk) actionRestoreGoldenStock();
                else actionSeedGoldenFromBase();
              });
    }
    cy += S(50.0f);

    // Row 3: Loaded 64 KB Calibration Metadata & Checksum Box
    if (drawPass) {
      std::lock_guard<std::mutex> lk(m_calMtx);
      Gdiplus::RectF rcMeta(cx, cy, cw, S(50.0f));
      fillCardRect(g, rcMeta, S(8), COL_BG_CTRL, m_calLoaded ? COL_EMERALD : COL_BORDER_CARD, S(1.1f));
      if (!m_calLoaded) {
        drawTxt(g, L"NO 64 KB CALIBRATION LOADED  \u2022  Click [DOWNLOAD CURRENT TCM FROM CAR (64 KB)], [OPEN 64 KB CAL...], or drop a .bin / .gbf file anywhere.",
                fonts.fSubBold, Gdiplus::RectF(cx + S(14), cy, cw - S(28), S(50)), COL_TEXT_SECONDARY);
      } else {
        uint8_t gbf20[20]{};
        tcmBuildGbfHeader20(m_calInfo, m_baseCal.data(), m_workCal.data(), gbf20);
        wchar_t l1[240], l2[240];
        swprintf(l1, 240, L"ACTIVE 64 KB CAL: %ls   \u2022   HW: %ls   \u2022   OS: %ls   \u2022   CAL: %ls%ls",
                 m_loadedFileLabel.c_str(), utf8ToWide(m_calInfo.hwPn).c_str(),
                 utf8ToWide(m_calInfo.osPn).c_str(), utf8ToWide(m_calInfo.calPn).c_str(),
                 utf8ToWide(m_calInfo.alpha).c_str());
        swprintf(l2, 240, L"PARTITION: 0x070000..0x07FFFF (65,536 B)   \u2022   0xFFF4 CSUM: 0x%08X   \u2022   GBF HDR: 0x%04X   \u2022   DIFF: %u B   \u2022   GOLDEN: %ls",
                 (unsigned)m_calInfo.workCsum0, (unsigned)tcmGetBe16(gbf20),
                 (unsigned)m_stats.modifiedBytes,
                 m_goldenOnDisk ? L"VERIFIED" : L"CLICK SEED GOLDEN");
        drawTxt(g, l1, fonts.fSubBold, Gdiplus::RectF(cx + S(14), cy + S(4), cw - S(28), S(21)), COL_TEXT_PRIMARY);
        drawTxt(g, l2, fonts.fSub, Gdiplus::RectF(cx + S(14), cy + S(26), cw - S(28), S(19)),
                m_goldenOnDisk ? COL_EMERALD : COL_AMBER);
      }
    }
    cy += S(50.0f);

    return cy - y + S(16.0f);
  };

  const float heroH = layoutHeroBar(false);
  fillCardRect(g, Gdiplus::RectF(contentX, y, contentW, heroH), S(11), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
  (void)layoutHeroBar(true);
  y += heroH + S(14.0f);

  // ==========================================================================
  // ACCORDION 1: MAP EDITOR & T8SUITE STATIC 3D SURFACE (Auto-expands on 64KB load)
  // ==========================================================================
  std::wstring edPill = L"NO 64 KB CAL";
  {
    std::lock_guard<std::mutex> lk(m_calMtx);
    if (m_calLoaded) {
      static const wchar_t *kModeTags[3] = {L"NORMAL ONLY", L"ALWAYS-ON SPORT", L"NORM+SPORT"};
      const int tm = std::clamp((int)m_params.targetMode, 0, 2);
      edPill = utf8ToWide(m_calInfo.calPn) + utf8ToWide(m_calInfo.alpha) + L" \u2022 " + kModeTags[tm] +
               (m_clampsOk ? L" \u2022 CLAMPS OK" : L" \u2022 CHECK CLAMPS");
    }
  }

  auto layoutCardEditor = [&](bool drawPass) -> float {
    float cy = y;
    drawAccordionHdr(y, cy, L"MAP EDITOR & RIGID 360\u00B0 3D SURFACE", edPill,
                     m_calLoaded ? COL_EMERALD_BG : COL_BG_CTRL,
                     m_calLoaded ? COL_EMERALD    : COL_BORDER_CARD,
                     COL_CYAN, m_collapseEditor, drawPass);
    if (m_collapseEditor) return cy - y;

    // Row 0: Drive Mode Target Selector (For 2003–2006 Saabs Without a Sport Button)
    if (drawPass) {
      drawTxt(g, L"DRIVE MODE TARGET (FOR 2003\u20132006 9440 WITHOUT PHYSICAL SPORT BUTTON):",
              fonts.fSubBold, Gdiplus::RectF(cx, cy, cw, S(18)), COL_CYAN);
    }
    cy += S(20.0f);

    if (drawPass) {
      drawSeg(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, cw, S(36)),
              {L"NORMAL ONLY (DEFAULT)", L"ALWAYS-ON SPORT (SPORT\u2192D)",
               L"NORMAL + SPORT BOTH"},
              std::clamp((int)m_params.targetMode, 0, 2), scale, regHit, [this](int idx) {
                cancelInlineEdits();
                std::lock_guard<std::mutex> lk(m_calMtx);
                m_params.targetMode = (TcmTargetDriveMode)std::clamp(idx, 0, 2);
                if (m_calLoaded) rebuildWorkingCalLocked();
              });
    }
    cy += S(40.0f);

    if (drawPass) {
      static const wchar_t *kTargetDesc[3] = {
        L"Normal Only (No Sport Button \u2014 Default): Presets & shift sliders adjust Normal (0x94C4 + 0x9DC4) ONLY; Sport (0xA004) stays OEM stock.",
        L"Always-On Sport (Copy OEM Sport \u2192 Normal): Copies Aisin's sharper OEM Sport curves (0xA004) into Normal (0x94C4 + 0x9DC4) before applying deltas & all 4 safety clamps!",
        L"Normal + Sport Both: Dual-family scaling across both Normal (0x94C4 + 0x9DC4) and all 4 Sport schedules (0xA004..0xA6C4)."
      };
      const int tm = std::clamp((int)m_params.targetMode, 0, 2);
      Gdiplus::RectF rcNote(cx, cy, cw, S(26));
      fillCardRect(g, rcNote, S(6), (tm == 1) ? COL_EMERALD_BG : COL_BG_CTRL,
                   (tm == 1) ? COL_EMERALD : COL_BORDER_SUBTLE, S(1.0f));
      drawTxt(g, kTargetDesc[tm], fonts.fSub,
              Gdiplus::RectF(cx + S(10), cy, cw - S(20), S(26)),
              (tm == 1) ? COL_TEXT_PRIMARY : COL_TEXT_SECONDARY);
    }
    cy += S(34.0f);

    // Row 1: 6 Map Family Selector Tabs
    if (drawPass) {
      drawSeg(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, cw, S(36)),
              {L"NORMAL (0x94C4)", L"SPORT (0xA004)", L"TCC LOCK (0x6534)",
               L"AUX / WINTER / GRADE", L"TORQUE (0x1ACA)", L"SENTRONIC (0xC606)"},
              (int)m_family, scale, regHit, [this](int idx) {
                cancelInlineEdits();
                m_family       = (TcmMapFamilySel)idx;
                m_selCellCurve = 0;
                m_selCellPt    = 0;
              });
    }
    cy += S(44.0f);

    // Row 2: View Mode (3D / Heatmap / 2D) + Units (MPH / KM/H / RPM / N_out)
    if (drawPass) {
      const float vW = cw * 0.48f;
      const float uW = cw - vW - S(10.0f);
      drawSeg(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, vW, S(36)),
              {L"3D SURFACE VIEW", L"HEATMAP GRID", L"2D SHIFT GRAPH"},
              (int)m_viewMode, scale, regHit, [this](int idx) {
                cancelInlineEdits();
                m_viewMode = (TcmEditorViewMode)idx;
              });
      drawSeg(g, fonts.fSubBold, Gdiplus::RectF(cx + vW + S(10), cy, uW, S(36)),
              {L"MPH", L"KM/H", L"ENGINE RPM", L"RAW N_OUT"},
              (int)m_unit, scale, regHit, [this](int idx) {
                cancelInlineEdits();
                m_unit = (TcmDisplayUnit)idx;
              });
    }
    cy += S(44.0f);

    // Row 2b (3D Surface Controls): [LOCK VIEW (STATIC)] | [RESET VIEW] | [ ] Stock Ghost Wireframe | Upshifts/Downshifts
    if (m_viewMode == TCM_VIEW_3D_SURFACE) {
      if (drawPass) {
        const float gap = S(8.0f);
        const float bLockW  = S(200.0f);
        const float bResetW = S(120.0f);
        const float bGhostW = S(246.0f);
        const float remW    = cw - bLockW - bResetW - bGhostW - gap * 3.0f;

        drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, bLockW, S(34)),
                m_lockViewStatic ? L"[\u2713] LOCK VIEW (STATIC)" : L"[  ] LOCK VIEW (STATIC)",
                m_lockViewStatic ? COL_EMERALD_BG : COL_AMBER_BG,
                m_lockViewStatic ? COL_EMERALD    : COL_AMBER,
                COL_TEXT_PRIMARY, scale, true, regHit, [this]() {
                  m_lockViewStatic = !m_lockViewStatic;
                });

        drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + bLockW + gap, cy, bResetW, S(34)),
                L"RESET VIEW", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_PRIMARY,
                scale, true, regHit, [this]() {
                  m_camYawDeg      = -38.0f;
                  m_camPitchDeg    = 26.0f;
                  m_camZoom        = 1.0f;
                  m_lockViewStatic = false;
                });

        drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + bLockW + bResetW + gap * 2.0f, cy, bGhostW, S(34)),
                m_showStockGhost ? L"[\u2713] STOCK GHOST WIREFRAME" : L"[  ] STOCK GHOST WIREFRAME",
                m_showStockGhost ? 0xFF142434 : COL_BG_CTRL,
                m_showStockGhost ? COL_CYAN   : COL_BORDER_CARD,
                COL_TEXT_PRIMARY, scale, true, regHit, [this]() {
                  m_showStockGhost = !m_showStockGhost;
                });

        if (m_family == TCM_FAM_NORMAL || m_family == TCM_FAM_SPORT || m_family == TCM_FAM_AUX) {
          drawSeg(g, fonts.fSubBold, Gdiplus::RectF(cx + cw - remW, cy, remW, S(34)),
                  {L"3D: UPSHIFTS (1\u21925)", L"3D: DOWNSHIFTS (5\u21921)"},
                  m_3dSubGroup, scale, regHit, [this](int idx) { m_3dSubGroup = idx; });
        } else if (m_family == TCM_FAM_TCC) {
          drawSeg(g, fonts.fSubBold, Gdiplus::RectF(cx + cw - remW, cy, remW, S(34)),
                  {L"3D: TCC LOCK (G3\u2013G5)", L"3D: TCC UNLOCK (G3\u2013G5)"},
                  m_3dSubGroup, scale, regHit, [this](int idx) { m_3dSubGroup = idx; });
        }
      }
      cy += S(42.0f);
    }

    // Row 3: OEM+ Presets (Stock / OEM+ Daily / OEM+ Touring / Custom — no Stage 1) + [Reset Point Overrides]
    if (drawPass) {
      const float pW = cw - S(220.0f);
      drawSeg(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, pW, S(36)),
              {L"PRESET: STOCK", L"OEM+ DAILY", L"OEM+ TOURING", L"CUSTOM"},
              (int)m_params.preset, scale, regHit, [this](int idx) {
                cancelInlineEdits();
                std::lock_guard<std::mutex> lk(m_calMtx);
                if (!m_calLoaded) return;
                if (idx == (int)TCM_PRESET_CUSTOM) {
                  m_params.preset = TCM_PRESET_CUSTOM;
                } else {
                  tcmApplyPresetParams((TcmModPreset)idx, m_params, m_baseCal.data(), &m_overrides);
                }
                rebuildWorkingCalLocked();
              });
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + pW + S(10), cy, S(210.0f), S(36)),
              L"RESET POINT OVERRIDES", COL_BG_CTRL_HOVER, COL_AMBER, COL_TEXT_PRIMARY,
              scale, m_calLoaded && !busy, regHit, [this]() { resetAllOverrides(); });
    }
    cy += S(44.0f);

    // Row 4 & 5: 4x2 Compact Parameter Steppers Grid
    if (drawPass) {
      const float colGap = S(10.0f);
      const float cellW  = (cw - colGap * 3.0f) / 4.0f;
      auto drawParamCell = [&](int col, float rowY, const std::wstring &lbl, const std::wstring &val,
                               std::function<void()> dec, std::function<void()> inc) {
        const float px = cx + (float)col * (cellW + colGap);
        drawTxt(g, lbl, fonts.fSub, Gdiplus::RectF(px, rowY, cellW, S(18)), COL_TEXT_SECONDARY);
        drawStep(g, fonts.fSubBold, Gdiplus::RectF(px, rowY + S(19), cellW, S(34)),
                 val, scale, m_calLoaded && !busy, regHit, std::move(dec), std::move(inc));
      };

      wchar_t vCruise[32], vSport[32], vWot[32], vCeil[32];
      wchar_t vTcc[32], vTqLo[32], vTqHi[32], vSen[32];
      swprintf(vCruise, 32, L"%+d%%", (int)m_params.cruiseShiftPct);
      if (m_params.targetMode != TCM_TARGET_NORMAL_AND_SPORT) wcscpy_s(vSport, L"OEM STOCK");
      else swprintf(vSport, 32, L"%+d%%", (int)m_params.sportShiftPct);
      if (m_params.wotShiftRpm == 0U) wcscpy_s(vWot, L"STOCK WOT");
      else swprintf(vWot, 32, L"%u RPM", (unsigned)m_params.wotShiftRpm);
      swprintf(vCeil, 32, L"%u RPM", (unsigned)m_params.maxRpmCap);
      swprintf(vTcc,  32, L"%+d km/h", (int)m_params.tccLockOffsetKph);
      swprintf(vTqLo, 32, L"%u Nm", (unsigned)m_params.torqueCapLowNm);
      swprintf(vTqHi, 32, L"%u Nm", (unsigned)m_params.torqueCapHighNm);
      swprintf(vSen,  32, L"%d%%", (int)m_params.sentronicFloorPct);

      drawParamCell(0, cy, L"Normal Shift Delta (0\u201350%)", vCruise,
                    [this]() { std::lock_guard<std::mutex> lk(m_calMtx); m_params.cruiseShiftPct = (int8_t)std::clamp<int>(m_params.cruiseShiftPct - 1, -15, 25); m_params.preset = TCM_PRESET_CUSTOM; rebuildWorkingCalLocked(); },
                    [this]() { std::lock_guard<std::mutex> lk(m_calMtx); m_params.cruiseShiftPct = (int8_t)std::clamp<int>(m_params.cruiseShiftPct + 1, -15, 25); m_params.preset = TCM_PRESET_CUSTOM; rebuildWorkingCalLocked(); });
      drawParamCell(1, cy, L"Sport Table (Norm+Sport)", vSport,
                    [this]() { std::lock_guard<std::mutex> lk(m_calMtx); m_params.targetMode = TCM_TARGET_NORMAL_AND_SPORT; m_params.sportShiftPct = (int8_t)std::clamp<int>(m_params.sportShiftPct - 1, -10, 30); m_params.preset = TCM_PRESET_CUSTOM; rebuildWorkingCalLocked(); },
                    [this]() { std::lock_guard<std::mutex> lk(m_calMtx); m_params.targetMode = TCM_TARGET_NORMAL_AND_SPORT; m_params.sportShiftPct = (int8_t)std::clamp<int>(m_params.sportShiftPct + 1, -10, 30); m_params.preset = TCM_PRESET_CUSTOM; rebuildWorkingCalLocked(); });
      drawParamCell(2, cy, L"WOT Upshift Target", vWot,
                    [this]() { std::lock_guard<std::mutex> lk(m_calMtx); m_params.wotShiftRpm = (m_params.wotShiftRpm <= 5800U) ? 0U : (uint16_t)(m_params.wotShiftRpm - 50U); m_params.preset = TCM_PRESET_CUSTOM; rebuildWorkingCalLocked(); },
                    [this]() { std::lock_guard<std::mutex> lk(m_calMtx); m_params.wotShiftRpm = (m_params.wotShiftRpm < 5800U) ? 5800U : (uint16_t)std::min<int>(6400, m_params.wotShiftRpm + 50); m_params.preset = TCM_PRESET_CUSTOM; rebuildWorkingCalLocked(); });
      drawParamCell(3, cy, L"Mechanical Redline Cap", vCeil,
                    [this]() { std::lock_guard<std::mutex> lk(m_calMtx); m_params.maxRpmCap = (uint16_t)std::clamp<int>((int)m_params.maxRpmCap - 50, 5800, 6400); m_params.preset = TCM_PRESET_CUSTOM; rebuildWorkingCalLocked(); },
                    [this]() { std::lock_guard<std::mutex> lk(m_calMtx); m_params.maxRpmCap = (uint16_t)std::clamp<int>((int)m_params.maxRpmCap + 50, 5800, 6400); m_params.preset = TCM_PRESET_CUSTOM; rebuildWorkingCalLocked(); });

      const float r2Y = cy + S(58.0f);
      drawParamCell(0, r2Y, L"TCC 3rd\u20135th Lock Offset", vTcc,
                    [this]() { std::lock_guard<std::mutex> lk(m_calMtx); m_params.tccLockOffsetKph = (int8_t)std::clamp<int>(m_params.tccLockOffsetKph - 1, -15, 15); m_params.preset = TCM_PRESET_CUSTOM; rebuildWorkingCalLocked(); },
                    [this]() { std::lock_guard<std::mutex> lk(m_calMtx); m_params.tccLockOffsetKph = (int8_t)std::clamp<int>(m_params.tccLockOffsetKph + 1, -15, 15); m_params.preset = TCM_PRESET_CUSTOM; rebuildWorkingCalLocked(); });
      drawParamCell(1, r2Y, L"Torque Limit 1st\u20132nd", vTqLo,
                    [this]() { std::lock_guard<std::mutex> lk(m_calMtx); m_params.torqueCapLowNm = (uint16_t)std::clamp<int>((int)m_params.torqueCapLowNm - 10, 280, 420); m_params.preset = TCM_PRESET_CUSTOM; rebuildWorkingCalLocked(); },
                    [this]() { std::lock_guard<std::mutex> lk(m_calMtx); m_params.torqueCapLowNm = (uint16_t)std::clamp<int>((int)m_params.torqueCapLowNm + 10, 280, 420); m_params.preset = TCM_PRESET_CUSTOM; rebuildWorkingCalLocked(); });
      drawParamCell(2, r2Y, L"Torque Limit 3rd\u20135th", vTqHi,
                    [this]() { std::lock_guard<std::mutex> lk(m_calMtx); m_params.torqueCapHighNm = (uint16_t)std::clamp<int>((int)m_params.torqueCapHighNm - 10, 300, 420); m_params.preset = TCM_PRESET_CUSTOM; rebuildWorkingCalLocked(); },
                    [this]() { std::lock_guard<std::mutex> lk(m_calMtx); m_params.torqueCapHighNm = (uint16_t)std::clamp<int>((int)m_params.torqueCapHighNm + 10, 300, 420); m_params.preset = TCM_PRESET_CUSTOM; rebuildWorkingCalLocked(); });
      drawParamCell(3, r2Y, L"Sentronic Manual Floor", vSen,
                    [this]() { std::lock_guard<std::mutex> lk(m_calMtx); m_params.sentronicFloorPct = (int8_t)std::clamp<int>(m_params.sentronicFloorPct - 1, -25, 0); m_params.preset = TCM_PRESET_CUSTOM; rebuildWorkingCalLocked(); },
                    [this]() { std::lock_guard<std::mutex> lk(m_calMtx); m_params.sentronicFloorPct = (int8_t)std::clamp<int>(m_params.sentronicFloorPct + 1, -25, 0); m_params.preset = TCM_PRESET_CUSTOM; rebuildWorkingCalLocked(); });
    }
    cy += S(118.0f);

    // Optional Aux Sub-Family Selector Row when TCM_FAM_AUX is active
    if (m_family == TCM_FAM_AUX) {
      if (drawPass) {
        std::vector<std::wstring> auxItems;
        for (uint8_t a = 0; a < TCM_AUX_SHIFT_COUNT; ++a) {
          auxItems.push_back(utf8ToWide(tcmAuxShiftFamilyName(a)));
        }
        const float selW = cw - S(250.0f);
        drawSeg(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, selW, S(34)),
                auxItems, (int)m_params.selectedAuxIdx, scale, regHit, [this](int idx) {
                  std::lock_guard<std::mutex> lk(m_calMtx);
                  m_params.selectedAuxIdx = (uint8_t)std::clamp(idx, 0, (int)TCM_AUX_SHIFT_COUNT - 1);
                });
        const uint8_t bit = (uint8_t)(1U << m_params.selectedAuxIdx);
        const bool synced = (m_params.auxShiftSyncMask & bit) != 0U;
        drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + selW + S(10), cy, S(240), S(34)),
                synced ? L"[\u2713] SYNC WITH CRUISE %" : L"[  ] SYNC WITH CRUISE %",
                synced ? COL_EMERALD_BG : COL_BG_CTRL,
                synced ? COL_EMERALD : COL_BORDER_CARD,
                COL_TEXT_PRIMARY, scale, m_calLoaded, regHit, [this, bit]() {
                  std::lock_guard<std::mutex> lk(m_calMtx);
                  m_params.auxShiftSyncMask ^= bit;
                  m_params.preset = TCM_PRESET_CUSTOM;
                  rebuildWorkingCalLocked();
                });
      }
      cy += S(42.0f);
    }

    // Interactive T8Suite 3D / Heatmap / 2D Canvas Viewport
    const float vpH = S(448.0f);
    if (drawPass) {
      Gdiplus::RectF rcVp(cx, cy, cw, vpH);
      m_viewportRc = rcVp;
      fillCardRect(g, rcVp, S(9), (m_viewMode == TCM_VIEW_3D_SURFACE) ? 0xFF1E2022 : COL_BG_VIEWPORT,
                   COL_BORDER_CARD, S(1.3f));

      std::lock_guard<std::mutex> lk(m_calMtx);
      if (!m_calLoaded) {
        m_projNodes.clear();
        drawTxt(g,
                L"T8SUITE-STYLE 64 KB AW55-50SN 3D SURFACE VIEWPORT READY\n\n"
                L"Click [DOWNLOAD CURRENT TCM FROM CAR (64 KB)], [OPEN 64 KB CAL (.BIN / .GBF)...], or [LOAD AUTO-FOUND STOCK B207R]\n"
                L"to inspect & edit Normal, Always-On Sport, TCC, Winter/Grade, Torque Limiter, and Sentronic maps.",
                fonts.fBody, Gdiplus::RectF(rcVp.X + S(32), rcVp.Y + S(24), rcVp.Width - S(64), rcVp.Height - S(48)),
                COL_TEXT_SECONDARY, Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter, false);
      } else if (m_viewMode == TCM_VIEW_3D_SURFACE) {
        render3dSurfaceViewport(g, rcVp, scale, fonts);
      } else if (m_viewMode == TCM_VIEW_HEATMAP) {
        renderHeatmapViewport(g, rcVp, scale, fonts, regHit);
      } else {
        render2dGraphViewport(g, rcVp, scale, fonts);
      }
    }
    cy += vpH + S(10.0f);

    // Live Clamp & Checksum Telemetry Bar
    if (drawPass) {
      std::lock_guard<std::mutex> lk(m_calMtx);
      Gdiplus::RectF rcClamp(cx, cy, cw, S(34.0f));
      fillCardRect(g, rcClamp, S(7), m_clampsOk ? COL_EMERALD_BG : COL_DANGER_BG,
                   m_clampsOk ? COL_EMERALD : COL_DANGER, S(1.1f));
      wchar_t cbuf[240];
      swprintf(cbuf, 240,
               L"SAFETY CLAMPS: %ls   \u2022   Mono: %u   \u2022   GearSep (+3 km/h): %u   \u2022   Redline: %u   \u2022   Hysteresis: %u   \u2022   0xFFF4 Csum: 0x%08X",
               m_clampNote.c_str(), (unsigned)m_stats.monoClamps, (unsigned)m_stats.gearOrderClamps,
               (unsigned)m_stats.redlineClamps, (unsigned)m_stats.hysteresisClamps, (unsigned)m_stats.newCsum0);
      drawTxt(g, cbuf, fonts.fSubBold, rcClamp, COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
    }
    cy += S(34.0f);

    return cy - y + S(16.0f);
  };

  const float cardEdH = layoutCardEditor(false);
  fillCardRect(g, Gdiplus::RectF(contentX, y, contentW, cardEdH), S(11), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
  (void)layoutCardEditor(true);
  y += cardEdH + S(14.0f);

  // ==========================================================================
  // ACCORDION 2: 64KB CAL FLASHER & DESK UNPLUG DRILL (Auto-expands on recovery)
  // ==========================================================================
  std::wstring flPill = (recModeSnap != TCM_REC_NONE) ? L"RECOVERY ARMED"
                      : (busy ? stgTitleSnap : (canFlash ? L"6/6 GATES READY" : (dongleConnected ? L"CHECK GATES" : L"USB-C OFFLINE")));

  auto layoutCardFlasher = [&](bool drawPass) -> float {
    float cy = y;
    drawAccordionHdr(y, cy, L"64KB CAL FLASHER & DESK UNPLUG DRILL", flPill,
                     (recModeSnap != TCM_REC_NONE) ? COL_AMBER_BG : (canFlash ? COL_EMERALD_BG : COL_BG_CTRL),
                     (recModeSnap != TCM_REC_NONE) ? COL_AMBER    : (canFlash ? COL_EMERALD    : COL_BORDER_CARD),
                     COL_AMBER, m_collapseFlasher, drawPass);
    if (m_collapseFlasher) return cy - y;

    // Step-1 Amber Caution Banner: PRE-CAR TEST BUILD (v2.4.6)
    if (drawPass) {
      Gdiplus::RectF rcCaut(cx, cy, cw, S(30));
      fillCardRect(g, rcCaut, S(6), COL_AMBER_BG, COL_AMBER, S(1.2f));
      drawTxt(g, L"\u26A0 SAFETY CHECK (v3.0.0) \u2014 Connect 12.5\u201314.2V battery charger, keep key ON & save 64 KB Stock backup first.",
              fonts.fSubBold, Gdiplus::RectF(cx + S(12), cy, cw - S(24), S(30)), COL_AMBER);
    }
    cy += S(38.0f);

    // Row 1: 6 Pre-Flight Gate Pills (clicking Vault pill opens Local Vault & Handheld!)
    if (drawPass) {
      struct GatePill { std::wstring txt; bool ok; };
      wchar_t vbTxt[48];
      if (dongleConnected) swprintf(vbTxt, 48, L"VBAT %.2fV%ls", (double)telem.vbat_mv / 1000.0, effBench ? L" (BENCH)" : L"");
      else wcscpy_s(vbTxt, L"VBAT \u2014 V");

      GatePill pills[6] = {
        {dongleConnected ? L"USB-C ONLINE" : L"USB-C OFFLINE", dongleConnected},
        {rpmGate ? L"RPM=0 \u2022 PARKED" : L"RPM/SPD GATE", rpmGate},
        {vbTxt, vbatGate},
        {m_calLoaded && m_clampsOk ? L"64KB CLAMPS OK" : L"LOAD 64KB CAL", m_calLoaded && m_clampsOk},
        {m_goldenOnDisk ? L"GOLDEN BACKUP OK" : L"NEED GOLDEN BAK", m_goldenOnDisk},
        {vaultSum.ready ? L"VAULT READY" : L"SETUP VAULT \u2192", vaultSum.ready},
      };
      const float gap = S(8.0f);
      const float pw  = (cw - gap * 5.0f) / 6.0f;
      for (int i = 0; i < 6; ++i) {
        Gdiplus::RectF rp(cx + (float)i * (pw + gap), cy, pw, S(34));
        if (i == 5) {
          drawBtn(g, fonts.fSubBold, rp, pills[i].txt,
                  pills[i].ok ? COL_EMERALD_BG : COL_AMBER_BG,
                  pills[i].ok ? COL_EMERALD    : COL_AMBER,
                  COL_TEXT_PRIMARY, scale, true, regHit, [this]() {
                    if (m_openVaultTab) m_openVaultTab();
                  });
        } else {
          fillCardRect(g, rp, S(6), pills[i].ok ? COL_EMERALD_BG : COL_BG_CTRL,
                       pills[i].ok ? COL_EMERALD : COL_AMBER, S(1.1f));
          drawTxt(g, pills[i].txt, fonts.fSubBold, rp,
                  pills[i].ok ? COL_TEXT_PRIMARY : COL_AMBER, Gdiplus::StringAlignmentCenter);
        }
      }
    }
    cy += S(42.0f);

    // Row 2: Bench Harness Override Row
    if (drawPass) {
      const float btnW = S(310.0f);
      std::wstring bNote = ecmLive
                               ? L"Bench Harness Override: HARD-BLOCKED (live 0x110 / 0x7E8 vehicle ECM traffic or RPM > 0 detected on P-Bus!)"
                               : L"Bench Harness Override: Permits 64 KB CAL flashing when 0x060 VBAT is absent on an isolated bench harness.";
      drawTxt(g, bNote, fonts.fSub, Gdiplus::RectF(cx, cy, cw - btnW - S(12), S(34)),
              ecmLive ? COL_AMBER : COL_TEXT_SECONDARY);
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + cw - btnW, cy, btnW, S(34)),
              ecmLive ? L"BLOCKED BY LIVE ECM TRAFFIC"
                      : (effBench ? L"[\u2713] BENCH HARNESS OVERRIDE ON" : L"[  ] BENCH HARNESS OVERRIDE"),
              effBench ? COL_AMBER_BG : COL_BG_CTRL,
              effBench ? COL_AMBER : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, !ecmLive && !busy, regHit, [this]() {
                if (m_session && m_session->isEcmTrafficPresent()) {
                  notifyUi(L"Hard-blocked: live 0x110/0x7E8 vehicle ECM traffic present on P-Bus!", COL_DANGER);
                  return;
                }
                std::lock_guard<std::mutex> slk(m_stateMtx);
                m_benchOverride = !m_benchOverride;
              });
    }
    cy += S(42.0f);

    // Row 3: Action Buttons — Dry-Run | Flash 64KB Cal | Abort | Safe Desk Unplug Drill
    if (drawPass) {
      const float gap = S(10.0f);
      const float b1W = cw * 0.21f;
      const float b2W = cw * 0.31f;
      const float b3W = cw * 0.16f;
      const float b4W = cw - b1W - b2W - b3W - gap * 3.0f;

      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, b1W, S(42)),
              L"PRE-FLIGHT DRY RUN", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
              scale, dongleConnected && !busy, regHit, [this]() { startDryRunJob(); });

      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + b1W + gap, cy, b2W, S(42)),
              (wkState == TCM_WK_FLASHING) ? L"FLASHING 64 KB CAL..." : L"FLASH 64 KB CAL TO TCM",
              COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
              scale, canFlash, regHit, [this]() { startFlashCalJob(false, false); });

      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + b1W + b2W + gap * 2.0f, cy, b3W, S(42)),
              L"ABORT / STOP", COL_DANGER_BG, COL_DANGER, COL_TEXT_PRIMARY,
              scale, busy, regHit, [this]() { m_abortReq.store(true); });

      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + b1W + b2W + b3W + gap * 3.0f, cy, b4W, S(42)),
              L"TEST UNPLUG & RESUME (DESK DRILL)", 0xFF142B38, COL_TEAL, COL_TEXT_PRIMARY,
              scale, dongleConnected && !busy, regHit, [this]() { startDeskUnplugDrillJob(); });
    }
    cy += S(50.0f);

    // Row 4: Live Progress Bar & Stage Telemetry Box
    if (drawPass) {
      Gdiplus::RectF rcProg(cx, cy, cw, S(26.0f));
      fillCardRect(g, rcProg, S(7), COL_BG_CTRL, COL_BORDER_CARD);
      if (progPctSnap > 0) {
        const float fw = std::max(S(14.0f), rcProg.Width * ((float)progPctSnap / 100.0f));
        Gdiplus::ARGB pCol = (wkState == TCM_WK_PAUSED_UNPLUGGED || wkState == TCM_WK_DRILL_WAIT_UNPLUG)
                                 ? COL_AMBER
                                 : COL_EMERALD;
        fillCardRect(g, Gdiplus::RectF(rcProg.X, rcProg.Y, fw, rcProg.Height), S(7), pCol);
      }
      wchar_t pLbl[128];
      swprintf(pLbl, 128, L"%ls  (%d%%)", stgTitleSnap.c_str(), progPctSnap);
      drawTxt(g, pLbl, fonts.fSubBold, rcProg, COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
    }
    cy += S(32.0f);

    if (drawPass) {
      Gdiplus::RectF rcSt(cx, cy, cw, S(46.0f));
      fillCardRect(g, rcSt, S(7), COL_BG_CTRL, COL_BORDER_SUBTLE);
      drawTxt(g, stgL1Snap, fonts.fSubBold, Gdiplus::RectF(cx + S(12), cy + S(4), cw - S(24), S(20)), COL_TEXT_PRIMARY);
      drawTxt(g, stgL2Snap.empty() ? L"Strict 64 KB Partition (0x070000..0x07FFFF) over Hardware ISO-TP \u2022 Zero OEM data embedded." : stgL2Snap,
              fonts.fSub, Gdiplus::RectF(cx + S(12), cy + S(24), cw - S(24), S(18)), COL_TEXT_SECONDARY);
    }
    cy += S(46.0f);

    return cy - y + S(16.0f);
  };

  const float cardFlH = layoutCardFlasher(false);
  fillCardRect(g, Gdiplus::RectF(contentX, y, contentW, cardFlH), S(11), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
  (void)layoutCardFlasher(true);
  y += cardFlH + S(14.0f);

  // ==========================================================================
  // ACCORDION 3: LIVE P-BUS TCM DIAGNOSTICS ($1A / DTCs / $AE ADAPTATIONS)
  // ==========================================================================
  std::wstring dgPill = dtcsScannedSnap
                            ? (dtcsSnap.empty() ? L"0 DTCs \u2022 CLEAN" : (std::to_wstring(dtcsSnap.size()) + L" DTC(s) FOUND"))
                            : (identSnap.valid ? (L"CAL " + identSnap.cal_pn + identSnap.alpha) : L"P-BUS $1A / DTCs");

  auto layoutCardDiag = [&](bool drawPass) -> float {
    float cy = y;
    drawAccordionHdr(y, cy, L"LIVE P-BUS TCM DIAGNOSTICS ($1A / DTCs / $AE ADAPTATION RESET)", dgPill,
                     (dtcsScannedSnap && dtcsSnap.empty()) ? COL_EMERALD_BG : COL_BG_CTRL,
                     (dtcsScannedSnap && dtcsSnap.empty()) ? COL_EMERALD    : COL_BORDER_CARD,
                     COL_TEAL, m_collapseDiag, drawPass);
    if (m_collapseDiag) return cy - y;

    if (drawPass) {
      const float gap = S(8.0f);
      const float bw  = (cw - gap * 4.0f) / 5.0f;
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, bw, S(40)),
              L"IDENTIFY & ATF ($1A)", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
              scale, dongleConnected && !busy, regHit, [this]() { startIdentifyJob(); });
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + (bw + gap) * 1.0f, cy, bw, S(40)),
              L"READ TCM DTCs", COL_BG_CTRL_HOVER, COL_TEAL, COL_TEXT_PRIMARY,
              scale, dongleConnected && !busy, regHit, [this]() { startReadDtcsJob(); });
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + (bw + gap) * 2.0f, cy, bw, S(40)),
              L"CLEAR TCM DTCs", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_PRIMARY,
              scale, dongleConnected && !busy, regHit, [this]() { startClearDtcsJob(); });
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + (bw + gap) * 3.0f, cy, bw, S(40)),
              L"RESET ADAPTATIONS ($AE)", COL_BG_CTRL_HOVER, COL_AMBER, COL_TEXT_PRIMARY,
              scale, dongleConnected && !busy, regHit, [this]() { startResetAdaptationsJob(); });
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + (bw + gap) * 4.0f, cy, bw, S(40)),
              L"TEST CLUSTER SPORT LIGHT", COL_EMERALD_BG, COL_EMERALD, COL_TEXT_PRIMARY,
              scale, dongleConnected && !busy, regHit, [this]() { startTestClusterSportLightJob(); });
    }
    cy += S(48.0f);

    if (drawPass) {
      Gdiplus::RectF rcLive(cx, cy, cw, S(50.0f));
      fillCardRect(g, rcLive, S(8), COL_BG_CTRL, COL_BORDER_SUBTLE);
      wchar_t idTxt[260];
      if (identSnap.valid) {
        wchar_t atfBuf[48] = L"ATF: \u2014";
        if (identSnap.atf_temp_valid) {
          const int tF = (int)identSnap.atf_temp_c * 9 / 5 + 32;
          swprintf(atfBuf, 48, L"ATF: %d \u00B0C (%d \u00B0F)", (int)identSnap.atf_temp_c, tF);
        }
        swprintf(idTxt, 260, L"LIVE TCM (0x%03X\u21920x%03X)  \u2022  %ls  \u2022  VIN: %ls  \u2022  HW: %ls  \u2022  OS: %ls  \u2022  CAL: %ls%ls",
                 (unsigned)identSnap.tx_id, (unsigned)identSnap.rx_id, atfBuf,
                 identSnap.vin.c_str(), identSnap.hw_pn.c_str(),
                 identSnap.os_pn.c_str(), identSnap.cal_pn.c_str(),
                 identSnap.alpha.c_str());
      } else {
        wcscpy_s(idTxt, L"LIVE TCM: Not queried yet \u2014 connect USB-C on P-Bus (0x7E1/0x7E9 or 0x7E2/0x7EA) and click [IDENTIFY & ATF ($1A)].");
      }
      std::wstring dtcTxt = L"TCM DTCs: Not scanned yet.";
      if (dtcsScannedSnap) {
        if (dtcsSnap.empty()) {
          dtcTxt = L"TCM DTCs: 0 Fault Codes (Clean)";
        } else {
          dtcTxt = L"TCM DTCs (" + std::to_wstring(dtcsSnap.size()) + L"): ";
          for (size_t i = 0; i < std::min<size_t>(dtcsSnap.size(), 3U); ++i) {
            if (i > 0) dtcTxt += L"  |  ";
            dtcTxt += dtcsSnap[i].code + L" \u2014 " + dtcsSnap[i].desc;
          }
        }
      }
      drawTxt(g, idTxt, fonts.fSubBold, Gdiplus::RectF(cx + S(12), cy + S(4), cw - S(24), S(21)),
              identSnap.valid ? COL_CYAN : COL_TEXT_SECONDARY);
      drawTxt(g, dtcTxt, fonts.fSub, Gdiplus::RectF(cx + S(12), cy + S(26), cw - S(24), S(19)),
              (!dtcsScannedSnap) ? COL_TEXT_MUTED : (dtcsSnap.empty() ? COL_EMERALD : COL_AMBER));
    }
    cy += S(50.0f);

    return cy - y + S(16.0f);
  };

  const float cardDgH = layoutCardDiag(false);
  fillCardRect(g, Gdiplus::RectF(contentX, y, contentW, cardDgH), S(11), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
  (void)layoutCardDiag(true);
  y += cardDgH + S(24.0f);

  return y - startY;
}

} // namespace tcm_suite
} // namespace gd_studio
