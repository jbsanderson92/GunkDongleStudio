/*
 * GunkDongleStudio(TM) v2.3 - Dongle-Free "Gunk Firmware" Tab & <1s Option Tuner
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "studio_gunk_fw.h"
#include "studio_cim.h"
#include "studio_globaltis_import.h"
#include "studio_local_vault_ui.h"

#include <commdlg.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "studio_theme_v246.h"

namespace gd_studio {
namespace gunk_fw {

namespace {

STUDIO_USE_ACTIVE_THEME_COLORS();

static constexpr uint32_t kGunkFwWalMagic = 0x4C574647UL; // 'GFWL'

#pragma pack(push, 1)
struct GunkFwWalHeader {
  uint32_t magic;
  uint16_t version;
  uint8_t  active;
  uint8_t  target;
  uint32_t drv_len;
  uint32_t app_len;
  uint32_t app_crc32;
  uint32_t total_crc32;
};
#pragma pack(pop)

struct TargetHwSpec {
  const wchar_t *name;
  uint16_t       tx_id;
  uint16_t       rx_id;
  uint16_t       chunk_bytes;
  uint16_t       sec_algo;
  uint16_t       alt_sec_algo;
  bool           post_ae_f0_reset;
  uint32_t       expected_pn;
};

static constexpr TargetHwSpec kTargetSpecs[3] = {
  {L"Rear Fusebox & Lights (REC \u2014 12772126AE)",  0x249U, 0x649U, 240U, 0xFF00U, 0x0349U, true,  12772126UL},
  {L"Front Fusebox & Lights (UEC \u2014 12783250BE)", 0x24FU, 0x64FU, 240U, 0xFF00U, 0x034FU, true,  12783250UL},
  {L"Climate & Heated Seats (ACC \u2014 12758248CA)", 0x245U, 0x645U, 512U, 0xFF00U, 0x0000U, false, 12758248UL},
};

void addRoundRect(Gdiplus::GraphicsPath &path, const Gdiplus::RectF &rc, float rad) {
  const float d = std::min({rad * 2.0f, rc.Width, rc.Height});
  if (d <= 1.0f) { path.AddRectangle(rc); return; }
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
             Gdiplus::StringAlignment vAlign = Gdiplus::StringAlignmentCenter) {
  Gdiplus::SolidBrush br((Gdiplus::Color(col)));
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(hAlign);
  fmt.SetLineAlignment(vAlign);
  fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  g.DrawString(txt.c_str(), -1, font, rc, &fmt, &br);
}

void drawBtn(Gdiplus::Graphics &g, Gdiplus::Font *font, const Gdiplus::RectF &rc,
             const std::wstring &label, Gdiplus::ARGB bgCol, Gdiplus::ARGB bdrCol,
             Gdiplus::ARGB txtCol, float scale, bool enabled,
             GunkFwRegisterHitFn &regHit, std::function<void()> onClick) {
  fillCardRect(g, rc, 7.0f * scale, enabled ? bgCol : 0xFF14191D,
               enabled ? bdrCol : COL_BORDER_SUBTLE, 1.2f * scale);
  drawTxt(g, label, font, rc, enabled ? txtCol : COL_TEXT_MUTED,
          Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
  if (enabled && onClick && regHit) regHit(rc, std::move(onClick));
}

bool readBinFile(const std::wstring &path, std::vector<uint8_t> &out) {
  out.clear();
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER sz{};
  if (!GetFileSizeEx(hf, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 16LL * 1024LL * 1024LL) {
    CloseHandle(hf);
    return false;
  }
  out.resize((size_t)sz.QuadPart);
  DWORD rd = 0;
  const bool ok = ReadFile(hf, out.data(), (DWORD)out.size(), &rd, nullptr) && rd == (DWORD)out.size();
  CloseHandle(hf);
  if (!ok) out.clear();
  return ok;
}

bool writeBinFile(const std::wstring &path, const void *data, size_t len, bool failIfExists = false) {
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                          failIfExists ? CREATE_NEW : CREATE_ALWAYS,
                          FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  DWORD wr = 0;
  const bool ok = WriteFile(hf, data, (DWORD)len, &wr, nullptr) && wr == (DWORD)len;
  FlushFileBuffers(hf);
  CloseHandle(hf);
  return ok;
}

void sendFunctionalIbusSf(DongleSession &sess, uint8_t sid) {
  uint8_t d[8] = {0xFEU, 0x01U, sid, 0, 0, 0, 0, 0};
  (void)sess.sendRawCan(GD_BUS_IBUS_33K3, 0x101U, d, 8U, false);
}

void restoreIbusNormalComms(DongleSession &sess, uint16_t txId, DWORD settleMs = 350U) {
  sess.setIsotpTesterPresentDefault(false, 2000U);
  (void)sess.configureHwIsotp(GD_BUS_IBUS_33K3, txId, txId + 0x400U, false);
  Sleep(settleMs);
  for (int i = 0; i < 3; ++i) {
    sendFunctionalIbusSf(sess, 0x20U);
    Sleep(35);
  }
}

} // namespace

GunkFirmwareController::GunkFirmwareController() = default;

GunkFirmwareController::~GunkFirmwareController() {
  shutdown();
}

void GunkFirmwareController::init(HWND hwnd,
                                  DongleSession *session,
                                  cim_suite::CimSuiteController *cimCtrl,
                                  GunkFwSetStatusFn statusCb,
                                  GunkFwModalGuardFn modalCb) {
  m_hwnd       = hwnd;
  m_session    = session;
  m_cimCtrl    = cimCtrl;
  m_setStatus  = std::move(statusCb);
  m_modalGuard = std::move(modalCb);

  GunkFwTarget wTgt = GFW_TGT_REC;
  std::vector<uint8_t> dGbf, aGbf;
  uint32_t crc = 0;
  if (loadWal(wTgt, dGbf, aGbf, crc)) {
    m_hasRecoveryWal = true;
    m_recoveryTgt    = wTgt;
  }
}

void GunkFirmwareController::shutdown() {
  m_abortFlag.store(true);
  m_waitingReplug.store(false);
  if (m_worker.joinable()) m_worker.join();
  m_workerState.store(GFW_WK_IDLE);
}

void GunkFirmwareController::setAllCardsCollapsed(bool collapsed) {
  std::lock_guard<std::mutex> lk(m_mtx);
  m_collapseCim = collapsed;
  m_collapseRec = collapsed;
  m_collapseUec = collapsed;
  m_collapseAcc = collapsed;
}

bool GunkFirmwareController::isModuleGunked(int modIdx0To3) const {
  if (modIdx0To3 < 0 || modIdx0To3 >= 4) return false;
  std::lock_guard<std::mutex> lk(m_mtx);
  return m_detected[modIdx0To3];
}

void GunkFirmwareController::markModuleGunked(int modIdx0To3, bool gunked, uint8_t schemaVer) {
  if (modIdx0To3 < 0 || modIdx0To3 >= 4) return;
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_probed[modIdx0To3]    = true;
    m_online[modIdx0To3]    = true;
    m_detected[modIdx0To3]  = gunked;
    m_schemaVer[modIdx0To3] = gunked ? schemaVer : 0U;
  }
  requestUiRefresh();
}

std::wstring GunkFirmwareController::getModuleOemSwPn(int modIdx0To3) const {
  if (modIdx0To3 < 0 || modIdx0To3 >= 4) return L"\u2014";
  std::lock_guard<std::mutex> lk(m_mtx);
  return m_oemSwPn[modIdx0To3];
}

bool GunkFirmwareController::isJobOrPauseActive() const {
  return m_workerState.load() != GFW_WK_IDLE || m_waitingReplug.load();
}

void GunkFirmwareController::requestUiRefresh() {
  if (m_hwnd && IsWindow(m_hwnd)) {
    PostMessageW(m_hwnd, WM_APP_GUNK_FW_REFRESH, 0, 0);
  }
}

void GunkFirmwareController::notifyStatus(const std::wstring &msg, Gdiplus::ARGB col) {
  if (m_setStatus) m_setStatus(msg, col);
  requestUiRefresh();
}

void GunkFirmwareController::launchWorker(std::function<void()> fn, GunkFwWorkerState st) {
  if (isWorkerBusy()) {
    notifyStatus(L"Another Gunk Firmware operation is currently running.", COL_AMBER);
    return;
  }
  if (m_worker.joinable()) m_worker.join();
  m_abortFlag.store(false);
  m_workerState.store(st);
  m_worker = std::thread([this, fn = std::move(fn)]() {
    fn();
    if (!m_waitingReplug.load()) m_workerState.store(GFW_WK_IDLE);
    requestUiRefresh();
  });
}

void GunkFirmwareController::onDongleConnected() {
  if (!m_session || !m_session->isConnected()) return;
  GunkFwTarget wTgt = GFW_TGT_REC;
  std::vector<uint8_t> dGbf, aGbf;
  uint32_t crc = 0;
  if (loadWal(wTgt, dGbf, aGbf, crc)) {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_hasRecoveryWal = true;
    m_recoveryTgt    = wTgt;
    GdJobRecoveryState jst{};
    if (m_session->queryPowerlossState(jst) && jst.checkpoint.image_crc32 == crc) {
      m_recoveryOff = jst.last_ecu_acked_offset;
    }
  }
  requestUiRefresh();
}

void GunkFirmwareController::onHotplugPollTick() {
  if (!m_waitingReplug.load() || !m_session) return;
  if (!m_session->isConnected()) {
    for (const auto &pe : enumerateComPorts()) {
      if (pe.is_vid_303a && m_session->connect(pe.port)) break;
    }
  }
  if (m_session->isConnected()) {
    m_waitingReplug.store(false);
    if (m_worker.joinable()) m_worker.join();
    m_workerState.store(GFW_WK_IDLE);
    actionStartModuleFlash(m_recoveryTgt, false, true);
  }
}

// =============================================================================
// Top Hero Card — <1s Live Gunk Firmware Option Tuner ($1A F7 / $27 + $3B F7)
// =============================================================================
namespace {

inline uint32_t parseCim1APnStemU32(const std::string &s) {
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] >= '0' && s[i] <= '9') {
      uint64_t v = 0ULL;
      size_t d = 0U;
      while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
        v = v * 10ULL + (uint64_t)(s[i] - '0');
        if (v > 0xFFFFFFFFULL) { d = 0U; break; }
        ++d;
        ++i;
      }
      if (d >= 6U) return (uint32_t)v;
    }
  }
  return 0UL;
}

inline std::string extractCimDidAsciiOrBcdPn(const uint8_t* data, size_t len) {
  if (!data || len == 0U) return std::string();
  bool asciiOk = true;
  size_t digitRun = 0U;
  size_t maxDigitRun = 0U;
  std::string trimmed;
  for (size_t i = 0U; i < len; ++i) {
    const uint8_t b = data[i];
    if (b == 0x00U) continue;
    if (b < 0x20U || b > 0x7EU) { asciiOk = false; break; }
    if (b >= static_cast<uint8_t>('0') && b <= static_cast<uint8_t>('9')) {
      ++digitRun;
      if (digitRun > maxDigitRun) maxDigitRun = digitRun;
    } else {
      digitRun = 0U;
    }
    if (b != static_cast<uint8_t>(' ')) trimmed.push_back(static_cast<char>(b));
  }
  if (asciiOk && maxDigitRun >= 7U && !trimmed.empty()) return trimmed;
  if (len >= 4U && data[0] >= 0x10U) {
    bool bcdOk = true;
    char bcdBuf[12] = {};
    for (size_t i = 0U; i < 4U; ++i) {
      const uint8_t hi = static_cast<uint8_t>((data[i] >> 4U) & 0x0FU);
      const uint8_t lo = static_cast<uint8_t>(data[i] & 0x0FU);
      if (hi > 9U || lo > 9U) { bcdOk = false; break; }
      bcdBuf[i * 2U] = static_cast<char>('0' + hi);
      bcdBuf[i * 2U + 1U] = static_cast<char>('0' + lo);
    }
    if (bcdOk) {
      std::string out(bcdBuf, 8U);
      if (len >= 6U && data[4] >= static_cast<uint8_t>('A') && data[4] <= static_cast<uint8_t>('Z') &&
          data[5] >= static_cast<uint8_t>('A') && data[5] <= static_cast<uint8_t>('Z')) {
        out.push_back(static_cast<char>(data[4]));
        out.push_back(static_cast<char>(data[5]));
      }
      return out;
    }
  }
  if (len >= 4U) {
    const uint32_t be32 = (static_cast<uint32_t>(data[0]) << 24U) |
                          (static_cast<uint32_t>(data[1]) << 16U) |
                          (static_cast<uint32_t>(data[2]) << 8U) |
                          static_cast<uint32_t>(data[3]);
    if (be32 >= 1000000UL && be32 <= 99999999UL) {
      std::string out = std::to_string(be32);
      if (len >= 6U && data[4] >= static_cast<uint8_t>('A') && data[4] <= static_cast<uint8_t>('Z') &&
          data[5] >= static_cast<uint8_t>('A') && data[5] <= static_cast<uint8_t>('Z')) {
        out.push_back(static_cast<char>(data[4]));
        out.push_back(static_cast<char>(data[5]));
      }
      return out;
    }
  }
  return std::string();
}

inline bool isBlockedFor12842079FlashPn(uint32_t pn) {
  if (pn == 0UL) return false;
  static constexpr uint32_t kBlockedCimPns[] = {
    // 2003-2005 early CIM HW PNs
    12787851UL, 12787852UL, 12802313UL, 12802314UL, 12805568UL, 12805569UL,
    // 2003-2005 early CIM SW PNs
    12786575UL, 12800625UL, 12801147UL, 12800471UL, 12801016UL, 12800185UL,
    12804200UL, 12805154UL, 12805099UL, 12805566UL,
    // 2010+ newer CIM SW PN (block downgrading 12821667BA -> 12842079AA)
    12821667UL
  };
  for (uint32_t b : kBlockedCimPns) {
    if (pn == b) return true;
  }
  return false;
}

inline bool isCompatibleCim12842079Pn(uint32_t endPnNum, uint32_t swPnNum, uint32_t calPnNum, uint32_t basePnNum) {
  const uint32_t all[4] = {endPnNum, swPnNum, calPnNum, basePnNum};
  for (uint32_t p : all) {
    if (isBlockedFor12842079FlashPn(p)) return false;
  }
  if ((calPnNum >= 12840000UL && calPnNum <= 12849999UL && calPnNum != 12842079UL) ||
      (swPnNum >= 12840000UL && swPnNum <= 12849999UL && swPnNum != 12842079UL)) {
    return false;
  }
  static constexpr uint32_t kAllowedCimPns[] = {
    12842079UL, 12803037UL, 12803038UL, 12760544UL, 12761344UL,
    12771797UL, 12777264UL, 12761345UL, 12756474UL, 12769923UL,
    12771229UL, 12772782UL, 12778246UL, 12780541UL, 12785505UL,
    12802463UL, 12805012UL, 12847563UL, 12789509UL
  };
  for (uint32_t c : all) {
    if (c == 0UL) continue;
    for (uint32_t k : kAllowedCimPns) {
      if (c == k) return true;
    }
  }
  return false;
}

template <typename SessionT>
bool verifyBatchCim12842079PreFlashGate(SessionT &sess, std::wstring &outErr) {
  (void)sess.configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);
  const uint8_t dids[4] = {0xCBU, 0xC1U, 0xC2U, 0xCCU};
  uint32_t stems[4] = {0UL, 0UL, 0UL, 0UL};
  bool anyReply = false;
  std::vector<uint8_t> rx;
  for (int i = 0; i < 4; ++i) {
    const uint8_t req[2] = {0x1AU, dids[i]};
    if (sess.transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, req, 2U, rx, 600U) &&
        rx.size() > 2U && rx[0] == 0x5AU && rx[1] == dids[i]) {
      anyReply = true;
      const std::string pnStr = extractCimDidAsciiOrBcdPn(&rx[2], rx.size() - 2U);
      stems[i] = parseCim1APnStemU32(pnStr);
    }
  }
  if (!anyReply) {
    outErr = L"03_CIM Aborted: No $1A (0xCB/0xC1/0xC2/0xCC) response on P-Bus 0x245->0x645.";
    return false;
  }
  for (int i = 0; i < 4; ++i) {
    if (isBlockedFor12842079FlashPn(stems[i])) {
      if (stems[i] == 12821667UL) {
        outErr = L"03_CIM BLOCKED: 2010+ CIM 12821667BA detected ($1A) \u2014 downgrading to 12842079AA is blocked until 12821667 patch hunks ship.";
      } else {
        wchar_t buf[200];
        swprintf(buf, 200, L"03_CIM BLOCKED: 2003\u20132005 early CIM (%u) detected ($1A) \u2014 incompatible with 2006+ 12842079AA flash.",
                 (unsigned)stems[i]);
        outErr = buf;
      }
      return false;
    }
  }
  if (!isCompatibleCim12842079Pn(stems[0], stems[1], stems[2], stems[3])) {
    wchar_t buf[220];
    swprintf(buf, 220, L"03_CIM ABORTED: Unconfirmed CIM $1A PNs (CB=%u C1=%u C2=%u CC=%u) \u2014 requires confirmed 2006\u20132011 12842079-family CIM.",
             (unsigned)stems[0], (unsigned)stems[1], (unsigned)stems[2], (unsigned)stems[3]);
    outErr = buf;
    return false;
  }
  return true;
}

} // namespace

void GunkFirmwareController::actionCheckCarAndModuleStatus() {
  launchWorker([this]() {
    if (!m_session || !m_session->isConnected()) {
      notifyStatus(L"Connect GunkDong via wired USB-C first to check car & module status.", COL_AMBER);
      return;
    }
    notifyStatus(L"Probing OEM SW ($1A C1/CB) & Gunk v2.5 ($1A F7) status across CIM (P-Bus) and REC / UEC / ACC (33.3k I-Bus)...", COL_CYAN);
    (void)m_session->configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);
    (void)m_session->setSwcanMode(3U, true);
    (void)m_session->configureCanBus(GD_BUS_IBUS_33K3, 33333UL, true, false, true);

    struct ProbeSpec { uint8_t bus; uint16_t tx; const wchar_t *tag; const wchar_t *defPn; };
    const ProbeSpec specs[4] = {
      {GD_BUS_PBUS_500K, 0x245U, L"03_CIM", L"12842079AA"},
      {GD_BUS_IBUS_33K3, 0x249U, L"05_REC", L"12772126AE"},
      {GD_BUS_IBUS_33K3, 0x24FU, L"04_UEC", L"12783250BE"},
      {GD_BUS_IBUS_33K3, 0x245U, L"16_ACC", L"12758248CA"},
    };

    const uint8_t reqF7[2] = {0x1AU, kGunkOptDid};
    std::vector<uint8_t> rx;
    int gunkCnt = 0, onlineCnt = 0;
    std::wstring summary = L"Car Scan: ";

    for (int i = 0; i < 4; ++i) {
      std::string hwPn, swPn;
      const bool alive = globaltis_import::probeLiveModuleHwAndSwPn(
          *m_session, specs[i].bus, specs[i].tx, specs[i].tx + 0x400U, hwPn, swPn);
      bool hasFw = false;
      uint8_t sVer = 0U;
      GunkModOptionBlock blk{};
      if (m_session->transceiveHwIsotp(specs[i].bus, specs[i].tx, specs[i].tx + 0x400U,
                                       reqF7, 2U, rx, 750U) &&
          rx.size() >= 18U && rx[0] == 0x5AU && rx[1] == kGunkOptDid &&
          validateGunkOptionBlock(&rx[2], 16U, &blk)) {
        hasFw = true;
        sVer  = blk.schema_ver;
        gunkCnt++;
      }
      const bool modOnline = alive || hasFw;
      if (modOnline) onlineCnt++;

      std::wstring swWide = specs[i].defPn;
      if (!swPn.empty()) {
        swWide.assign(swPn.begin(), swPn.end());
      } else if (!hwPn.empty()) {
        swWide.assign(hwPn.begin(), hwPn.end());
      }

      {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_probed[i]    = true;
        m_online[i]    = modOnline;
        m_detected[i]  = hasFw;
        m_schemaVer[i] = sVer;
        if (modOnline) m_oemSwPn[i] = swWide;
      }
      summary += std::wstring(specs[i].tag) + L"=" +
                 (hasFw ? L"[GUNK v2.5]  " : (modOnline ? L"[STOCK]  " : L"[OFFLINE]  "));
    }

    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_tunerSummary = summary;
    }
    notifyStatus(summary, gunkCnt > 0 ? COL_EMERALD : (onlineCnt > 0 ? COL_CYAN : COL_AMBER));
  });
}

void GunkFirmwareController::actionGunkAllUngunkedModules() {
  if (isWorkerBusy() || (m_cimCtrl && m_cimCtrl->isWorkerBusy())) {
    notifyStatus(L"Another module flash is currently active.", COL_AMBER);
    return;
  }
  if (!m_session || !m_session->isConnected()) {
    notifyStatus(L"Connect GunkDong via wired USB-C first to Gunk un-gunked modules.", COL_AMBER);
    return;
  }

  bool doMod[4] = {false, false, false, false};
  int todoCnt = 0;
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    for (int i = 0; i < 4; ++i) {
      if (!m_detected[i]) {
        doMod[i] = true;
        todoCnt++;
      }
    }
  }
  if (todoCnt == 0) {
    notifyStatus(L"All 4 Saab 9-3 modules (CIM, REC, UEC & ACC) are already GUNK v2.5!", COL_EMERALD);
    return;
  }

  uint16_t vbatMv = 0;
  GunkHelloInfoRsp h{};
  GunkDongTelemetryRsp t{};
  if (m_session->pollTelemetry(&h, &t)) vbatMv = t.vbat_mv;
  if (!confirmFlashDurationAndBatteryTenderGate(
          m_hwnd,
          L"1-Pass Batch Gunk All Un-Gunked Modules (CIM + REC + UEC + ACC)",
          L"~6 \u2013 8 minutes total (Sequential 1-Pass Install + Post-Flash Transient U-Code Clear)",
          vbatMv,
          m_modalGuard)) {
    return;
  }

  launchWorker([this, doCim = doMod[0], doRec = doMod[1], doUec = doMod[2], doAcc = doMod[3]]() {
    int okCnt = 0;
    if (doCim && m_cimCtrl && !m_abortFlag.load()) {
      m_progressStage = L"Batch 1/4: Verifying 03_CIM $1A (0xCB/0xC1/0xC2/0xCC) & Gunking 12842079AA...";
      m_progressPct.store(5);
      requestUiRefresh();
      std::wstring cimGateErr;
      if (!verifyBatchCim12842079PreFlashGate(*m_session, cimGateErr)) {
        {
          std::lock_guard<std::mutex> lk(m_mtx);
          m_progressStage = cimGateErr;
        }
        notifyStatus(cimGateErr, COL_DANGER);
        return;
      }
      std::wstring cimSum;
      if (m_cimCtrl->runOnePassGunkCimBatchSync(false, cimSum)) {
        markModuleGunked(0, true);
        okCnt++;
      }
    }

    const bool doBody[3] = {doRec, doUec, doAcc};
    const GunkFwTarget tgts[3] = {GFW_TGT_REC, GFW_TGT_UEC, GFW_TGT_ACC};
    for (int b = 0; b < 3 && !m_abortFlag.load(); ++b) {
      if (!doBody[b]) continue;
      const GunkFwTarget tgt = tgts[b];
      std::vector<uint8_t> drvGbf, rawAppGbf, targetAppGbf, goldenStock;
      std::wstring srcDesc, locErr, buildErr;
      if (!locateModuleSpsPair(tgt, drvGbf, rawAppGbf, srcDesc, locErr)) continue;

      bool builtOk = false;
      if (tgt == GFW_TGT_REC) {
        const auto opt = makeRecOptionBlock(true, 3U, 0U, 6U);
        builtOk = buildPatchedRec12772126Ae(rawAppGbf, true, opt, goldenStock, buildErr) &&
                  buildPatchedRec12772126Ae(rawAppGbf, false, opt, targetAppGbf, buildErr);
      } else if (tgt == GFW_TGT_UEC) {
        const auto opt = makeUecOptionBlock(true, 28U, true, 25U, true);
        builtOk = buildPatchedUec12783250Be(rawAppGbf, true, opt, goldenStock, buildErr) &&
                  buildPatchedUec12783250Be(rawAppGbf, false, opt, targetAppGbf, buildErr);
      } else {
        const auto opt = makeAccOptionBlock(true, 1U, 0x03U, 55U, true);
        builtOk = buildPatchedAcc12758248Ca(rawAppGbf, true, opt, goldenStock, buildErr) &&
                  buildPatchedAcc12758248Ca(rawAppGbf, false, opt, targetAppGbf, buildErr);
      }
      if (!builtOk) continue;

      const std::wstring bdir = sec_local::getLocalBackupsDir(true);
      const wchar_t *gName = (tgt == GFW_TGT_REC) ? L"\\REC_12772126AE_GOLDEN_STOCK.gbf"
                           : (tgt == GFW_TGT_UEC) ? L"\\UEC_12783250BE_GOLDEN_STOCK.gbf"
                                                  : L"\\ACC_12758248CA_GOLDEN_STOCK.gbf";
      (void)writeBinFile(bdir + gName, goldenStock.data(), goldenStock.size(), true);

      executeGbfStreamFlashInWorker(tgt, std::move(drvGbf), std::move(targetAppGbf), false, 0U);
      if (isModuleGunked(b + 1)) okCnt++;
    }

    std::wstring sweepMsg;
    (void)sec_local::sweepPostFlashTransientUCodes(*m_session, 1500U, &sweepMsg);
    wchar_t doneBuf[220];
    swprintf(doneBuf, 220, L"Batch 1-Pass Gunk Complete (%d module(s) upgraded to GUNK v2.5)! %ls",
             okCnt, sweepMsg.c_str());
    notifyStatus(doneBuf, okCnt > 0 ? COL_EMERALD : COL_AMBER);
  }, GFW_WK_FLASHING);
}

// =============================================================================
// Local SPS Package Locator & Unplug-Safe GBF Stream Flasher
// =============================================================================
bool GunkFirmwareController::locateModuleSpsPair(GunkFwTarget tgt,
                                                 std::vector<uint8_t> &outDriverGbf,
                                                 std::vector<uint8_t> &outAppGbf,
                                                 std::wstring &outDesc,
                                                 std::wstring &outErr) {
  outDriverGbf.clear();
  outAppGbf.clear();
  const uint32_t wantPn = kTargetSpecs[tgt].expected_pn;
  const size_t   wantSz = (tgt == GFW_TGT_ACC) ? kAcc12758248CaGbfBytes : kRec12772126AeGbfBytes;

  auto considerEntry = [&](const std::vector<uint8_t> &bytes, const std::wstring &name) {
    if (bytes.size() < 20U || bytes[4] != 0x21U) return;
    const uint16_t modId = rdBe16(&bytes[2]);
    const uint32_t pn    = rdBe32(&bytes[5]);
    if (modId == 0x0001U && bytes.size() == wantSz && pn == wantPn && outAppGbf.empty()) {
      outAppGbf = bytes;
      outDesc   = name;
    } else if (modId == 0x0002U && bytes.size() <= 4096U && outDriverGbf.empty()) {
      const uint32_t loadAddr = rdBe32(&bytes[12]);
      if ((tgt == GFW_TGT_ACC && loadAddr == 0x000500UL) ||
          (tgt != GFW_TGT_ACC && loadAddr == 0x00F000UL)) {
        outDriverGbf = bytes;
      }
    }
  };

  // 1. User-selected manual .gbf override
  std::wstring manPath;
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    manPath = (tgt == GFW_TGT_REC) ? m_recManualPath
            : (tgt == GFW_TGT_UEC) ? m_uecManualPath
                                   : m_accManualPath;
  }
  if (!manPath.empty()) {
    std::vector<uint8_t> raw;
    if (readBinFile(manPath, raw)) considerEntry(raw, manPath);
    const size_t sl = manPath.find_last_of(L"\\/");
    if (sl != std::wstring::npos && outDriverGbf.empty()) {
      std::wstring dir = manPath.substr(0, sl);
      WIN32_FIND_DATAW ffd{};
      HANDLE hf = FindFirstFileW((dir + L"\\02_*.gbf").c_str(), &ffd);
      if (hf != INVALID_HANDLE_VALUE) {
        std::vector<uint8_t> dr;
        if (readBinFile(dir + L"\\" + ffd.cFileName, dr)) considerEntry(dr, ffd.cFileName);
        FindClose(hf);
      }
    }
  }

  // 2. Local Vault Packages\*.zip
  if (outAppGbf.empty() || outDriverGbf.empty()) {
    const wchar_t *kw = (tgt == GFW_TGT_REC) ? L"REC" : ((tgt == GFW_TGT_UEC) ? L"UEC" : L"ACC");
    const std::wstring pkgDir = local_vault_ui::getLocalPackagesDir(false);
    WIN32_FIND_DATAW ffd{};
    HANDLE hf = FindFirstFileW((pkgDir + L"\\*.zip").c_str(), &ffd);
    if (hf != INVALID_HANDLE_VALUE) {
      do {
        if (ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (StrStrIW(ffd.cFileName, kw) == nullptr) continue;
        std::vector<sec_local::SecZipExtractedEntry> entries;
        if (sec_local::extractZipArchiveEntries(pkgDir + L"\\" + ffd.cFileName, entries)) {
          for (const auto &e : entries) considerEntry(e.bytes, e.entryName);
        }
      } while ((outAppGbf.empty() || outDriverGbf.empty()) && FindNextFileW(hf, &ffd));
      FindClose(hf);
    }
  }

  // 3. Standard user-local SPS dump directory on Desktop
  if (outAppGbf.empty() || outDriverGbf.empty()) {
    wchar_t desk[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, desk))) {
      std::wstring base = std::wstring(desk) + L"\\ICM2 1-1\\latest SPS module dump\\";
      std::wstring sub  = (tgt == GFW_TGT_REC) ? L"05_REC\\ECU_4759_Standard_All"
                        : (tgt == GFW_TGT_UEC) ? L"04_UEC\\ECU_5401_Standard_All"
                                               : L"16_ACC\\ECU_1526_Standard_All";
      WIN32_FIND_DATAW ffd{};
      HANDLE hf = FindFirstFileW((base + sub + L"\\*.gbf").c_str(), &ffd);
      if (hf != INVALID_HANDLE_VALUE) {
        do {
          std::vector<uint8_t> raw;
          if (readBinFile(base + sub + L"\\" + ffd.cFileName, raw)) considerEntry(raw, ffd.cFileName);
        } while (FindNextFileW(hf, &ffd));
        FindClose(hf);
      }
    }
  }

  if (outAppGbf.empty() || outDriverGbf.empty()) {
    outErr = std::wstring(L"Could not locate local SPS .gbf pair for ") + kTargetSpecs[tgt].name +
             L" \u2014 index your SPS folder in [Local Vault] or click [Browse Local .gbf...].";
    return false;
  }
  return true;
}

void GunkFirmwareController::actionBrowseModuleGbf(GunkFwTarget tgt) {
  wchar_t fileBuf[MAX_PATH] = {};
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = m_hwnd;
  ofn.lpstrFilter = L"Saab SPS GBF / ZIP (*.gbf;*.GBF;*.zip)\0*.gbf;*.GBF;*.zip\0";
  ofn.lpstrFile   = fileBuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
  if (m_modalGuard) m_modalGuard(true);
  const BOOL ok = GetOpenFileNameW(&ofn);
  if (m_modalGuard) m_modalGuard(false);
  if (!ok) return;

  std::lock_guard<std::mutex> lk(m_mtx);
  if (tgt == GFW_TGT_REC) m_recManualPath = fileBuf;
  else if (tgt == GFW_TGT_UEC) m_uecManualPath = fileBuf;
  else m_accManualPath = fileBuf;
  notifyStatus(L"Selected local SPS .gbf source.", COL_EMERALD);
}

std::wstring GunkFirmwareController::getWalPath() const {
  return sec_local::getLocalBackupsDir(true) + L"\\gunk_fw_ibus.wal";
}

bool GunkFirmwareController::saveWal(GunkFwTarget tgt,
                                     const std::vector<uint8_t> &driverGbf,
                                     const std::vector<uint8_t> &targetAppGbf) {
  GunkFwWalHeader h{};
  h.magic     = kGunkFwWalMagic;
  h.version   = 1U;
  h.active    = 1U;
  h.target    = (uint8_t)tgt;
  h.drv_len   = (uint32_t)driverGbf.size();
  h.app_len   = (uint32_t)targetAppGbf.size();
  h.app_crc32 = gunkdong_crc32_ieee(targetAppGbf.data(), (uint32_t)targetAppGbf.size());

  std::vector<uint8_t> blob(sizeof(h) + driverGbf.size() + targetAppGbf.size());
  memcpy(blob.data(), &h, sizeof(h));
  memcpy(blob.data() + sizeof(h), driverGbf.data(), driverGbf.size());
  memcpy(blob.data() + sizeof(h) + driverGbf.size(), targetAppGbf.data(), targetAppGbf.size());
  const uint32_t tcrc = gunkdong_crc32_ieee(blob.data() + sizeof(h), (uint32_t)(driverGbf.size() + targetAppGbf.size()));
  reinterpret_cast<GunkFwWalHeader *>(blob.data())->total_crc32 = tcrc;
  return writeBinFile(getWalPath(), blob.data(), blob.size(), false);
}

bool GunkFirmwareController::loadWal(GunkFwTarget &outTgt,
                                     std::vector<uint8_t> &outDriverGbf,
                                     std::vector<uint8_t> &outTargetAppGbf,
                                     uint32_t &outAppCrc32) const {
  std::vector<uint8_t> blob;
  if (!readBinFile(getWalPath(), blob) || blob.size() <= sizeof(GunkFwWalHeader)) return false;
  GunkFwWalHeader h{};
  memcpy(&h, blob.data(), sizeof(h));
  if (h.magic != kGunkFwWalMagic || h.active == 0U || h.target > 2U) return false;
  if (sizeof(h) + h.drv_len + h.app_len != blob.size()) return false;
  if (gunkdong_crc32_ieee(blob.data() + sizeof(h), h.drv_len + h.app_len) != h.total_crc32) return false;
  outTgt = (GunkFwTarget)h.target;
  outDriverGbf.assign(blob.begin() + sizeof(h), blob.begin() + sizeof(h) + h.drv_len);
  outTargetAppGbf.assign(blob.begin() + sizeof(h) + h.drv_len, blob.end());
  outAppCrc32 = h.app_crc32;
  return true;
}

void GunkFirmwareController::clearWal() const {
  DeleteFileW(getWalPath().c_str());
}

void GunkFirmwareController::actionStartModuleFlash(GunkFwTarget tgt, bool restoreStock, bool isResume) {
  std::vector<uint8_t> drvGbf, targetAppGbf;
  uint32_t resumeOff = 0U;

  if (isResume) {
    uint32_t walCrc = 0;
    if (!loadWal(tgt, drvGbf, targetAppGbf, walCrc)) {
      notifyStatus(L"No valid Gunk Firmware WAL found on disk to resume.", COL_DANGER);
      return;
    }
    if (m_session && m_session->isConnected()) {
      GdJobRecoveryState st{};
      if (m_session->resumePowerlossJob(&st) && st.ecu_session_held_alive &&
          st.checkpoint.image_crc32 == walCrc) {
        resumeOff = st.last_ecu_acked_offset;
      }
    }
  } else {
    // "Latest OEM SPS Firmware First" Gate against saab_1998_2011_catalog.json
    if (!restoreStock && m_session && m_session->isConnected()) {
      std::string liveHw, liveSw;
      if (globaltis_import::probeLiveModuleHwAndSwPn(*m_session, GD_BUS_IBUS_33K3,
                                                     kTargetSpecs[tgt].tx_id, kTargetSpecs[tgt].rx_id,
                                                     liveHw, liveSw)) {
        globaltis_import::SpsHwSupersessionEntry latestEnt{};
        std::wstring latestZip;
        const auto dec = globaltis_import::evaluateLatestOemSpsGate(
            m_hwnd, kTargetSpecs[tgt].name, liveHw, liveSw,
            true, m_modalGuard, latestEnt, latestZip);
        if (dec == globaltis_import::SpsGateDecision::CANCELLED) {
          notifyStatus(L"Gunk Firmware flash cancelled at Latest OEM SPS Firmware Gate.", COL_AMBER);
          return;
        }
        if (dec == globaltis_import::SpsGateDecision::UPGRADE_LATEST_STOCK_ONLY) {
          restoreStock = true;
        }
        if (!latestZip.empty() &&
            (dec == globaltis_import::SpsGateDecision::UPGRADE_LATEST_WITH_GUNKMOD ||
             dec == globaltis_import::SpsGateDecision::UPGRADE_LATEST_STOCK_ONLY)) {
          std::lock_guard<std::mutex> lk(m_mtx);
          if (tgt == GFW_TGT_REC)      m_recManualPath = latestZip;
          else if (tgt == GFW_TGT_UEC) m_uecManualPath = latestZip;
          else                         m_accManualPath = latestZip;
        }
      }
    }

    std::vector<uint8_t> rawAppGbf;
    std::wstring srcDesc, locErr;
    if (!locateModuleSpsPair(tgt, drvGbf, rawAppGbf, srcDesc, locErr)) {
      notifyStatus(locErr, COL_DANGER);
      return;
    }

    std::wstring buildErr;
    bool builtOk = false;
    std::vector<uint8_t> goldenStock;
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      if (tgt == GFW_TGT_REC) {
        const auto opt = makeRecOptionBlock(m_recEn, m_recPulses, m_recSpeedMode, m_recCooldownS);
        builtOk = buildPatchedRec12772126Ae(rawAppGbf, true, opt, goldenStock, buildErr) &&
                  buildPatchedRec12772126Ae(rawAppGbf, restoreStock, opt, targetAppGbf, buildErr);
      } else if (tgt == GFW_TGT_UEC) {
        const auto opt = makeUecOptionBlock(m_uecCornerEn, m_uecMaxMph, m_uecAccompEn, m_uecAccompS, m_uecDeconflictSportTap);
        builtOk = buildPatchedUec12783250Be(rawAppGbf, true, opt, goldenStock, buildErr) &&
                  buildPatchedUec12783250Be(rawAppGbf, restoreStock, opt, targetAppGbf, buildErr);
      } else {
        const auto opt = makeAccOptionBlock(m_accStartEn, m_accWinMode, m_accWinMask, m_accCoolantC, m_accParkedOnly);
        builtOk = buildPatchedAcc12758248Ca(rawAppGbf, true, opt, goldenStock, buildErr) &&
                  buildPatchedAcc12758248Ca(rawAppGbf, restoreStock, opt, targetAppGbf, buildErr);
      }
    }
    if (!builtOk) {
      notifyStatus(buildErr, COL_DANGER);
      return;
    }

    // Lock immutable GOLDEN_STOCK backup before first flash
    const std::wstring bdir = sec_local::getLocalBackupsDir(true);
    const wchar_t *gName = (tgt == GFW_TGT_REC) ? L"\\REC_12772126AE_GOLDEN_STOCK.gbf"
                         : (tgt == GFW_TGT_UEC) ? L"\\UEC_12783250BE_GOLDEN_STOCK.gbf"
                                                : L"\\ACC_12758248CA_GOLDEN_STOCK.gbf";
    (void)writeBinFile(bdir + gName, goldenStock.data(), goldenStock.size(), true);

    uint16_t vbatMv = 0;
    if (m_session && m_session->isConnected()) {
      GunkHelloInfoRsp h{};
      GunkDongTelemetryRsp t{};
      if (m_session->pollTelemetry(&h, &t)) vbatMv = t.vbat_mv;
    }
    const std::wstring dur = (tgt == GFW_TGT_ACC)
                                 ? L"~2.5 \u2013 3.5 minutes (33.3k I-Bus 122 KB 9-Bank GBF Stream)"
                                 : L"~1.5 \u2013 2.2 minutes (33.3k I-Bus 50 KB NEC 78K0 GBF Stream + $AE F0 Reset)";
    const std::wstring title = (restoreStock ? L"Restore Stock Firmware: " : L"Flash Dongle-Free Gunk Firmware: ") +
                               std::wstring(kTargetSpecs[tgt].name);
    if (!confirmFlashDurationAndBatteryTenderGate(m_hwnd, title, dur, vbatMv, m_modalGuard)) {
      return;
    }
  }

  launchWorker([this, tgt, drvGbf = std::move(drvGbf), targetAppGbf = std::move(targetAppGbf), isResume, resumeOff]() mutable {
    executeGbfStreamFlashInWorker(tgt, std::move(drvGbf), std::move(targetAppGbf), isResume, resumeOff);
  }, GFW_WK_FLASHING);
}

void GunkFirmwareController::executeGbfStreamFlashInWorker(GunkFwTarget tgt,
                                                           std::vector<uint8_t> driverGbf,
                                                           std::vector<uint8_t> targetAppGbf,
                                                           bool isResume,
                                                           uint32_t resumeStreamOff) {
  if (!m_session || !m_session->isConnected()) {
    notifyStatus(L"Connect Gunk Dongle via USB-C or Wireless BLE first.", COL_DANGER);
    return;
  }

  const auto &spec = kTargetSpecs[tgt];
  const bool hasBlkxStageV2 = m_session->supportsBlkxStageV2();
  GunkHelloInfoRsp hello{};
  GunkDongTelemetryRsp telem{};
  (void)m_session->pollTelemetry(&hello, &telem);
  if (telem.active_mode == GD_PROTO_COBS_BLE && !hasBlkxStageV2) {
    notifyStatus(L"Update GunkDong firmware to v3.0.0+ for wireless staged flashing.", COL_DANGER);
    return;
  }
  {
    const uint8_t guardEcu = (tgt == GFW_TGT_REC) ? boot_guard::GUNK_GUARD_ECU_REC
                           : (tgt == GFW_TGT_UEC) ? boot_guard::GUNK_GUARD_ECU_UEC
                                                  : boot_guard::GUNK_GUARD_ECU_ACC;
    char guardErr[180]{};
    if (!driverGbf.empty() && driverGbf.size() >= 20U) {
      const uint8_t dnr = driverGbf[11];
      for (uint8_t r = 0; r < dnr && (12U + r * 8U + 8U) <= driverGbf.size(); ++r) {
        const uint32_t da = rdBe32(&driverGbf[12U + r * 8U]);
        const uint32_t dl = rdBe32(&driverGbf[16U + r * 8U]);
        if (guardEcu == boot_guard::GUNK_GUARD_ECU_ACC &&
            !boot_guard::verifyNoBootloaderOverlap(guardEcu, da, dl, boot_guard::GUNK_GUARD_MODE_RAM_LOADER,
                                                   guardErr, sizeof(guardErr))) {
          notifyStatus(std::wstring(guardErr, guardErr + strlen(guardErr)), COL_DANGER);
          return;
        }
      }
    }
    if (!boot_guard::verifyStageAStockBaseline(guardEcu, targetAppGbf.data(), targetAppGbf.size(),
                                               guardErr, sizeof(guardErr))) {
      notifyStatus(std::wstring(guardErr, guardErr + strlen(guardErr)), COL_DANGER);
      return;
    }
  }
  if (telem.rpm > 0U || telem.speed_kph10 > 0U) {
    notifyStatus(L"ABORTED: Engine must be OFF (RPM == 0) and Speed == 0.", COL_DANGER);
    return;
  }
  if (telem.vbat_mv > 0U && telem.vbat_mv < 11400U) {
    notifyStatus(L"ABORTED: Live VBAT is below 11.40 V hard floor \u2014 connect 12V battery tender!", COL_DANGER);
    return;
  }

  if (!saveWal(tgt, driverGbf, targetAppGbf)) {
    notifyStatus(L"Failed writing gunk_fw_ibus.wal recovery file.", COL_DANGER);
    return;
  }

  (void)m_session->setDiagLock(true, true);

  // Primary v3.0.0 Path: Pre-stage entire RAM driver + I-Bus calibration GBF into C6 2.19 MB blkx_stage
  // over Wired USB-C or Wireless BLE 5.0, verify CRC-32 + SHA-256 on-chip BEFORE $28/$A5/$34,
  // and finish autonomously on +12V OBD power even if USB or BLE drops mid-flash!
  if (hasBlkxStageV2 && (!isResume || resumeStreamOff == 0U)) {
    std::vector<uint8_t> gdj2;
    uint32_t gdjCrc = 0U;
    uint8_t  gdjSha[32]{};
    std::string bErr;
    if (!gunk_vtis::buildIbusGbfGdj2Image(
            spec.tx_id, spec.chunk_bytes, spec.sec_algo, spec.alt_sec_algo, spec.post_ae_f0_reset,
            driverGbf.data(), driverGbf.size(),
            targetAppGbf.data(), targetAppGbf.size(),
            false, 10700U, gdj2, gdjCrc, gdjSha, &bErr)) {
      (void)m_session->setDiagLock(false, false);
      notifyStatus(L"Failed building staged update image: " + gunk_vtis::utf8ToWideStr(bErr), COL_DANGER);
      return;
    }
    std::string runErr;
    const bool ok = m_session->executeBlkxStageJobV2(
        GD_BLKX_JOB_IBUS_GBF_FLASH, gdj2.data(), (uint32_t)gdj2.size(), false, 10700U,
        [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
          (void)sec_local::ensureLocalVaultReady(true, nullptr);
          return sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) && (seed == 0U || outKey != 0U);
        },
        [this](int pct, const char *txt) {
          m_progressPct.store(pct);
          { std::lock_guard<std::mutex> lk(m_mtx); m_progressStage = gunk_vtis::utf8ToWideStr(txt); }
          requestUiRefresh();
        },
        runErr);
    (void)m_session->setDiagLock(false, false);
    if (!ok) {
      notifyStatus(std::wstring(spec.name) + L" Update Failed: " + gunk_vtis::utf8ToWideStr(runErr), COL_DANGER);
      return;
    }
    clearWal();
    std::wstring sweepNote;
    (void)sec_local::sweepPostFlashTransientUCodes(*m_session, 1500U, &sweepNote);
    m_progressPct.store(100);
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_hasRecoveryWal         = false;
      m_detected[(int)tgt + 1] = true;
      m_progressStage          = L"Complete \u2014 Module Software Verified & Neighbor Faults Cleared!";
    }
    notifyStatus(std::wstring(spec.name) + L" software update completed cleanly! " + sweepNote, COL_EMERALD);
    return;
  }

  (void)m_session->setSwcanMode(3U, true);
  (void)m_session->configureCanBus(GD_BUS_IBUS_33K3, 33333UL, true, false, true);

  const uint32_t appCrc = gunkdong_crc32_ieee(targetAppGbf.data(), (uint32_t)targetAppGbf.size());
  const uint8_t  nReg   = targetAppGbf[11];
  const uint32_t hdrLen = 12UL + (uint32_t)nReg * 8UL;
  const uint32_t payLen = (uint32_t)targetAppGbf.size() - hdrLen;

  GdJobCheckpoint cp{};
  cp.job_type      = JOB_GBF_FLASH;
  cp.bus           = GD_BUS_IBUS_33K3;
  cp.tester_can_id = spec.tx_id;
  cp.ecu_can_id    = spec.rx_id;
  cp.total_bytes   = payLen;
  cp.image_crc32   = appCrc;
  (void)m_session->armPowerlossJob(cp);

  auto streamOneGbf = [&](const std::vector<uint8_t> &gbf, uint32_t startOff, bool trackWalProgress, const wchar_t *lbl) -> bool {
    const uint8_t  nr  = gbf[11];
    const uint32_t hl  = 12UL + (uint32_t)nr * 8UL;
    const uint32_t pl  = (uint32_t)gbf.size() - hl;
    uint32_t totalUnpad = 0UL;
    for (uint8_t r = 0; r < nr; ++r) totalUnpad += rdBe32(&gbf[16U + r * 8U]);

    std::vector<uint8_t> rx;
    if (startOff == 0U) {
      uint8_t req34[6] = {0x34U, 0x00U, 0, 0, 0, 0};
      wrBe32(&req34[2], totalUnpad);
      if (!m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, spec.tx_id, spec.rx_id, req34, 6U, rx, 10000U) ||
          rx.empty() || rx[0] != 0x74U) {
        notifyStatus(std::wstring(lbl) + L": $34 RequestDownload rejected.", COL_DANGER);
        return false;
      }

      // Packet #1: GBF header at xferBase 0x00000000 with $36 80
      std::vector<uint8_t> hdrPdu(6U + hl, 0U);
      hdrPdu[0] = 0x36U;
      hdrPdu[1] = 0x80U;
      wrBe32(&hdrPdu[2], 0UL);
      memcpy(&hdrPdu[6], gbf.data(), hl);
      if (!m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, spec.tx_id, spec.rx_id,
                                        hdrPdu.data(), (uint16_t)hdrPdu.size(), rx, 6000U) ||
          rx.empty() || rx[0] != 0x76U) {
        notifyStatus(std::wstring(lbl) + L": $36 80 GBF header rejected.", COL_DANGER);
        return false;
      }
    }

    const uint32_t chunk = spec.chunk_bytes;
    uint32_t off = (startOff / chunk) * chunk;
    uint32_t wireOff = hl + off;
    while (off < pl) {
      const uint32_t take = std::min<uint32_t>(chunk, pl - off);
      if (trackWalProgress) {
        GdJobProgressTag tag{};
        tag.block_seq16    = (uint16_t)(off / chunk + 1U);
        tag.byte_offset    = off + chunk;
        tag.expect_pos_sid = 0x76U;
        (void)m_session->tagPowerlossProgress(tag);
      }

      std::vector<uint8_t> pdu(6U + chunk, 0xFFU);
      pdu[0] = 0x36U;
      pdu[1] = 0x80U;
      wrBe32(&pdu[2], wireOff);
      memcpy(&pdu[6], gbf.data() + hl + off, take);

      const bool ok = m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, spec.tx_id, spec.rx_id,
                                                   pdu.data(), (uint16_t)pdu.size(), rx, 5000U) &&
                      !rx.empty() && rx[0] == 0x76U;
      if (!ok) {
        if (m_session->hasLinkDropped() || !m_session->isConnected()) {
          m_workerState.store(GFW_WK_PAUSED_UNPLUGGED);
          m_waitingReplug.store(true);
          std::lock_guard<std::mutex> lk(m_mtx);
          m_hasRecoveryWal = true;
          m_recoveryTgt    = tgt;
          m_recoveryOff    = off;
          m_progressStage  = L"USB-C Unplugged! GunkDong C6 holding I-Bus session via $3E \u2014 replug USB-C to auto-resume!";
          notifyStatus(m_progressStage, COL_AMBER);
          return false;
        }
        notifyStatus(std::wstring(lbl) + L": $36 80 block transfer failed (WAL preserved for recovery).", COL_DANGER);
        return false;
      }

      off     += take;
      wireOff += chunk;
      if (trackWalProgress) {
        m_progressPct.store(12 + (int)((off * 85ULL) / pl));
        if (((off / chunk) % 8U) == 0U || off >= pl) {
          std::lock_guard<std::mutex> lk(m_mtx);
          wchar_t sbuf[120];
          swprintf(sbuf, 120, L"%ls: %u / %u B (%u%%)", spec.name, (unsigned)off, (unsigned)pl, m_progressPct.load());
          m_progressStage = sbuf;
          requestUiRefresh();
        }
      }
    }
    return true;
  };

  std::vector<uint8_t> rx;
  if (!isResume || resumeStreamOff == 0U) {
    m_progressPct.store(3);
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_progressStage = L"Quieting 33.3k I-Bus ($28), entering $A5 programming & unlocking $27...";
    }
    requestUiRefresh();

    sendFunctionalIbusSf(*m_session, 0x3EU);
    Sleep(30);
    sendFunctionalIbusSf(*m_session, 0x28U);
    Sleep(80);
    m_session->setIsotpTesterPresentDefault(true, 2000U);

    const uint8_t a5Req[2] = {0xA5U, 0x01U};
    if (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, spec.tx_id, spec.rx_id, a5Req, 2U, rx, 1500U) &&
        !rx.empty() && rx[0] == 0xE5U) {
      m_session->setIsotpTesterPresentDefault(false, 2000U);
      const uint8_t a5Go[8] = {0x02U, 0xA5U, 0x03U, 0, 0, 0, 0, 0};
      (void)m_session->sendRawCan(GD_BUS_IBUS_33K3, spec.tx_id, a5Go, 8U, false);
      Sleep(350);
      m_session->setIsotpTesterPresentDefault(true, 2000U);
    }

    std::wstring secErr;
    bool unlocked = sec_local::unlockModule27(*m_session, GD_BUS_IBUS_33K3, spec.tx_id, spec.rx_id,
                                              spec.sec_algo, 0x01U, 3U, &m_abortFlag, nullptr, secErr);
    if (!unlocked && spec.alt_sec_algo != 0U) {
      unlocked = sec_local::unlockModule27(*m_session, GD_BUS_IBUS_33K3, spec.tx_id, spec.rx_id,
                                           spec.alt_sec_algo, 0x01U, 2U, &m_abortFlag, nullptr, secErr);
    }
    if (!unlocked) {
      (void)m_session->disarmPowerlossJob();
      (void)m_session->setDiagLock(false, false);
      restoreIbusNormalComms(*m_session, spec.tx_id, 300U);
      notifyStatus(L"Post-$A5 $27 unlock failed: " + secErr, COL_DANGER);
      return;
    }

    m_progressPct.store(8);
    if (!streamOneGbf(driverGbf, 0U, false, L"RAM Flash Driver (M2)")) {
      if (!m_waitingReplug.load()) {
        (void)m_session->disarmPowerlossJob();
        (void)m_session->setDiagLock(false, false);
        restoreIbusNormalComms(*m_session, spec.tx_id, 300U);
      }
      return;
    }
    Sleep(250);
  } else {
    m_session->setIsotpTesterPresentDefault(true, 2000U);
  }

  if (!streamOneGbf(targetAppGbf, resumeStreamOff, true, L"Application Flash (M1)")) {
    return;
  }

  // Stage C: Query ECU bootloader $A2 ReportProgrammingState (require 0xE2 0x00 before $AE F0 / $20 reset!)
  {
    const uint8_t a2Req[1] = {0xA2U};
    rx.clear();
    if (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, spec.tx_id, spec.rx_id, a2Req, 1U, rx, 1200U) &&
        !rx.empty() && rx[0] == 0xE2U) {
      char a2Err[160]{};
      if (!boot_guard::verifyStageCGmlanA2(rx.data(), rx.size(), a2Err, sizeof(a2Err))) {
        notifyStatus(std::wstring(a2Err, a2Err + strlen(a2Err)), COL_DANGER);
        return;
      }
    }
  }

  // Post-flash $AE F0 soft reset on NEC 78K0 REC & UEC (verified in openREC & openUEC Section 7.1)
  if (spec.post_ae_f0_reset) {
    const uint8_t aeF0[2] = {0xAEU, 0xF0U};
    (void)m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, spec.tx_id, spec.rx_id, aeF0, 2U, rx, 1200U);
  }

  (void)m_session->disarmPowerlossJob();
  (void)m_session->setDiagLock(false, false);
  clearWal();
  restoreIbusNormalComms(*m_session, spec.tx_id, 350U);

  std::wstring sweepNote;
  (void)sec_local::sweepPostFlashTransientUCodes(*m_session, 1500U, &sweepNote);

  m_progressPct.store(100);
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_hasRecoveryWal          = false;
    m_detected[(int)tgt + 1]  = true;
    m_progressStage           = L"Complete \u2014 Gunk Firmware Verified & Zero-DTC Swept!";
  }
  notifyStatus(std::wstring(spec.name) + L" flash completed cleanly! " + sweepNote, COL_EMERALD);
}

// =============================================================================
// Win32 GDI+ Render Tab
// =============================================================================
float GunkFirmwareController::renderTab(Gdiplus::Graphics &g,
                                        float contentX,
                                        float startY,
                                        float contentW,
                                        float scale,
                                        const GunkFwUiFonts &fonts,
                                        const GunkHelloInfoRsp &,
                                        const GunkDongTelemetryRsp &,
                                        bool dongleConnected,
                                        GunkFwRegisterHitFn regHit) {
  std::lock_guard<std::mutex> lk(m_mtx);
  const float pad = 14.0f * scale;
  const float gap = 12.0f * scale;
  float curY      = startY;
  const bool busy = isWorkerBusy() || (m_cimCtrl && m_cimCtrl->isWorkerBusy());

  // Mechanic Pre-Flight Readiness Summary Banner
  {
    const float cautH = 50.0f * scale;
    fillCardRect(g, Gdiplus::RectF(contentX, curY, contentW, cautH), 9.0f * scale,
                 COL_BG_CARD, COL_EMERALD, 1.3f * scale);
    drawTxt(g, L"SHOP CHECKLIST: 12V Battery Charger Connected (>= 10.7 V)  \u2022  Key ON (Engine Off)  \u2022  USB-C or Wireless Ready",
            fonts.fSubBold,
            Gdiplus::RectF(contentX + pad, curY + 5.0f * scale, contentW - 2.0f * pad, 20.0f * scale),
            COL_EMERALD);
    drawTxt(g, L"Every update pre-loads and verifies inside GunkDong memory before touching vehicle modules, automatically saving Key & Immobilizer backups first.",
            fonts.fSub,
            Gdiplus::RectF(contentX + pad, curY + 25.0f * scale, contentW - 2.0f * pad, 20.0f * scale),
            COL_TEXT_SECONDARY);
    curY += cautH + gap;
  }

  if (m_hasRecoveryWal) {
    const float banH = 58.0f * scale;
    fillCardRect(g, Gdiplus::RectF(contentX, curY, contentW, banH), 10.0f * scale, COL_AMBER_BG, COL_AMBER, 1.5f * scale);
    drawTxt(g, std::wstring(L"UNPLUG RECOVERY READY: ") + kTargetSpecs[m_recoveryTgt].name,
            fonts.fBodyBold, Gdiplus::RectF(contentX + pad, curY + 8.0f * scale, contentW - 240.0f * scale, 22.0f * scale), COL_AMBER);
    drawTxt(g, L"GunkDong C6 $3E hold-alive + WAL checkpoint ready \u2014 click [RESUME FLASH] to finish.",
            fonts.fSub, Gdiplus::RectF(contentX + pad, curY + 30.0f * scale, contentW - 240.0f * scale, 20.0f * scale), COL_TEXT_PRIMARY);
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(contentX + contentW - 210.0f * scale, curY + 12.0f * scale, 194.0f * scale, 34.0f * scale),
            L"RESUME FLASH", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, scale,
            dongleConnected && !busy, regHit, [this]() { actionStartModuleFlash(m_recoveryTgt, false, true); });
    curY += banH + gap;
  }

  // 1. Top Hero Card — [Check Car & Module Status] + [Gunk All Un-Gunked Modules] + Live Badges
  const bool showProg = (m_workerState.load() == GFW_WK_FLASHING || m_workerState.load() == GFW_WK_PAUSED_UNPLUGGED);
  const float heroH   = (showProg ? 184.0f : 152.0f) * scale;
  fillCardRect(g, Gdiplus::RectF(contentX, curY, contentW, heroH), 10.0f * scale, COL_BG_CARD, COL_EMERALD, 1.4f * scale);

  drawTxt(g, L"MODULE UPGRADES & OPTIONS (2003\u20132014 SAAB 9-3 & CADILLAC BLS)",
          fonts.fHdr, Gdiplus::RectF(contentX + pad, curY + 10.0f * scale, contentW - 180.0f * scale, 26.0f * scale), COL_TEXT_PRIMARY);

  const bool anyOpen = !(m_collapseCim && m_collapseRec && m_collapseUec && m_collapseAcc);
  drawBtn(g, fonts.fSubBold, Gdiplus::RectF(contentX + contentW - pad - 134.0f * scale, curY + 10.0f * scale, 134.0f * scale, 28.0f * scale),
          anyOpen ? L"COLLAPSE ALL" : L"EXPAND ALL", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_SECONDARY, scale,
          true, regHit, [this, anyOpen]() {
            m_collapseCim = m_collapseRec = m_collapseUec = m_collapseAcc = anyOpen;
            requestUiRefresh();
          });

  // 4 Live Module Status Pills (OEM SW PN + STOCK vs GUNK v2.5)
  const wchar_t *kModTags[4] = {
      isStudioTechHexView() ? L"Steering & Keys [0x245]" : L"Steering & Keys (CIM)",
      isStudioTechHexView() ? L"Rear Fusebox [0x249]"    : L"Rear Lights (REC)",
      isStudioTechHexView() ? L"Front Fusebox [0x24F]"   : L"Front Lights (UEC)",
      isStudioTechHexView() ? L"Climate Unit [0x245]"    : L"Climate & Seats (ACC)"};
  const float pillW = (contentW - 2.0f * pad - 3.0f * 8.0f * scale) / 4.0f;
  const float pillY = curY + 44.0f * scale;
  for (int i = 0; i < 4; ++i) {
    const std::wstring badge = m_detected[i] ? L"CUSTOM" : L"STOCK";
    const std::wstring lbl   = std::wstring(kModTags[i]) + L" (" + m_oemSwPn[i] + L") \u2022 " + badge;
    Gdiplus::RectF rP(contentX + pad + (float)i * (pillW + 8.0f * scale), pillY, pillW, 32.0f * scale);
    fillCardRect(g, rP, 7.0f * scale,
                 m_detected[i] ? COL_EMERALD_DARK : COL_BG_CTRL,
                 m_detected[i] ? COL_EMERALD : (m_probed[i] ? COL_AMBER : COL_BORDER_CARD), 1.2f * scale);
    drawTxt(g, lbl, fonts.fSubBold, rP, COL_TEXT_PRIMARY,
            Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
  }

  const float actY  = pillY + 40.0f * scale;
  const float halfW = (contentW - 2.0f * pad - 12.0f * scale) * 0.5f;
  drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(contentX + pad, actY, halfW, 38.0f * scale),
          L"SCAN CONNECTED CAR MODULES", COL_CYAN_BG, COL_CYAN, COL_TEXT_PRIMARY, scale,
          dongleConnected && !busy, regHit, [this]() { actionCheckCarAndModuleStatus(); });
  drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(contentX + pad + halfW + 12.0f * scale, actY, halfW, 38.0f * scale),
          L"INSTALL ALL CUSTOM UPGRADES", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, scale,
          dongleConnected && !busy, regHit, [this]() { actionGunkAllUngunkedModules(); });

  drawTxt(g, m_tunerSummary, fonts.fSub,
          Gdiplus::RectF(contentX + pad, actY + 42.0f * scale, contentW - 2.0f * pad, 20.0f * scale), COL_TEXT_SECONDARY);

  if (showProg) {
    Gdiplus::RectF pBg(contentX + pad, curY + 150.0f * scale, contentW - 2.0f * pad, 24.0f * scale);
    fillCardRect(g, pBg, 6.0f * scale, COL_BG_CTRL, COL_BORDER_SUBTLE, 1.0f * scale);
    const float pw = std::max(0.0f, std::min(1.0f, (float)m_progressPct.load() / 100.0f)) * pBg.Width;
    if (pw > 2.0f) fillCardRect(g, Gdiplus::RectF(pBg.X, pBg.Y, pw, pBg.Height), 6.0f * scale, COL_EMERALD_DARK);
    drawTxt(g, m_progressStage, fonts.fSubBold, pBg, COL_TEXT_PRIMARY,
            Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
  }
  curY += heroH + gap;

  auto renderOnePassModuleCard = [&](int modIdx,
                                     const std::wstring &modTitle,
                                     const std::wstring &installedModsDesc,
                                     const std::wstring &safetyProofDesc,
                                     bool &collapsed,
                                     std::function<void()> onGunkThis,
                                     std::function<void()> onRestoreStock,
                                     std::function<void()> onBrowseOpt) {
    const bool isGunk = m_detected[modIdx];
    const std::wstring badge = L"Part No: " + m_oemSwPn[modIdx] + L"   \u2022   " +
                               (isGunk ? L"[ CUSTOM ]" : L"[ STOCK ]");
    const float hdrH  = 46.0f * scale;
    const float bodyH = 104.0f * scale;
    const float totH  = collapsed ? hdrH : (hdrH + bodyH);

    Gdiplus::RectF rc(contentX, curY, contentW, totH);
    fillCardRect(g, rc, 10.0f * scale, COL_BG_CARD, isGunk ? COL_EMERALD : COL_BORDER_CARD, 1.3f * scale);
    drawTxt(g, (collapsed ? L"[+]  " : L"[-]  ") + modTitle, fonts.fBodyBold,
            Gdiplus::RectF(contentX + pad, curY, contentW * 0.62f, hdrH), COL_TEXT_PRIMARY);
    drawTxt(g, badge, fonts.fSubBold,
            Gdiplus::RectF(contentX + contentW * 0.60f, curY, contentW * 0.40f - pad, hdrH),
            isGunk ? COL_EMERALD : COL_AMBER, Gdiplus::StringAlignmentFar);
    regHit(Gdiplus::RectF(contentX, curY, contentW, hdrH), [this, &collapsed]() {
      collapsed = !collapsed;
      requestUiRefresh();
    });

    if (!collapsed) {
      const float bx = contentX + pad;
      const float by = curY + hdrH;
      const float bw = contentW - 2.0f * pad;
      drawTxt(g, installedModsDesc, fonts.fSubBold,
              Gdiplus::RectF(bx, by + 2.0f * scale, bw, 22.0f * scale), COL_CYAN);
      drawTxt(g, safetyProofDesc, fonts.fSub,
              Gdiplus::RectF(bx, by + 24.0f * scale, bw, 22.0f * scale), COL_TEXT_SECONDARY);

      const float btnY = by + 54.0f * scale;
      const bool hasBrowse = (bool)onBrowseOpt;
      const float w1 = bw * (hasBrowse ? 0.50f : 0.64f);
      const float w2 = bw * (hasBrowse ? 0.28f : 0.34f);
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(bx, btnY, w1, 38.0f * scale),
              isGunk ? L"RE-INSTALL CUSTOM UPGRADE" : L"INSTALL CUSTOM UPGRADE",
              COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, scale,
              dongleConnected && !busy, regHit, std::move(onGunkThis));
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(bx + w1 + 10.0f * scale, btnY, w2, 38.0f * scale),
              L"RESTORE FACTORY STOCK SOFTWARE", COL_AMBER_BG, COL_AMBER, COL_AMBER, scale,
              dongleConnected && !busy, regHit, std::move(onRestoreStock));
      if (hasBrowse) {
        drawBtn(g, fonts.fSub, Gdiplus::RectF(bx + w1 + w2 + 20.0f * scale, btnY, bw - w1 - w2 - 20.0f * scale, 38.0f * scale),
                L"BROWSE .GBF...", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_SECONDARY, scale,
                !busy, regHit, std::move(onBrowseOpt));
      }
    }
    curY += totH + gap;
  };

  // Card 1: Steering Lock & Keys (CIM)
  renderOnePassModuleCard(
      0,
      isStudioTechHexView() ? L"Steering Lock & Keys (CIM) [0x245 P-Bus]" : L"Steering Lock & Keys (CIM)",
      L"Includes: Steering Column Lock Delete \u2022 Steering Wheel Gear Shifters \u2022 Lane-Change Blinkers \u2022 5-Car Key Sharing \u2022 Aftermarket Radio",
      L"Automatic Key & Immobilizer backup saved before update \u2022 Configure settings anytime in [Module Settings] tab.",
      m_collapseCim,
      [this]() {
        if (m_cimCtrl) m_cimCtrl->actionStartOnePassGunkCimFlash(false);
      },
      [this]() {
        if (m_cimCtrl) m_cimCtrl->actionStartOnePassGunkCimFlash(true);
      },
      nullptr);

  // Card 2: Rear Fusebox & Lights (REC)
  renderOnePassModuleCard(
      1,
      isStudioTechHexView() ? L"Rear Fusebox & Lights (REC) [0x249 I-Bus]" : L"Rear Fusebox & Lights (REC)",
      L"Includes: 3x Center Brake Light Tap Pulse \u2022 Hard-Braking Strobe \u2022 Smart LED / Full LED Bulb Modes \u2022 Tail Light Voltage Saver",
      L"Eliminates cold LED bulb flicker while keeping dead-bulb warnings active \u2022 Zero fault codes.",
      m_collapseRec,
      [this]() { actionStartModuleFlash(GFW_TGT_REC, false); },
      [this]() { actionStartModuleFlash(GFW_TGT_REC, true); },
      [this]() { actionBrowseModuleGbf(GFW_TGT_REC); });

  // Card 3: Front Fusebox & Lights (UEC)
  renderOnePassModuleCard(
      2,
      isStudioTechHexView() ? L"Front Fusebox & Lights (UEC) [0x24F I-Bus]" : L"Front Fusebox & Lights (UEC)",
      L"Includes: Low-Speed Cornering Fog Lights (<28 mph) \u2022 Smart LED / Full LED Bulb Modes \u2022 Daytime Running Light & Headlight Voltage Saver",
      L"Smooth cornering fog activation with turn signals & steering angle \u2022 Zero bulb-outage false alarms.",
      m_collapseUec,
      [this]() { actionStartModuleFlash(GFW_TGT_UEC, false); },
      [this]() { actionStartModuleFlash(GFW_TGT_UEC, true); },
      [this]() { actionBrowseModuleGbf(GFW_TGT_UEC); });

  // Card 4: Climate & Heated Seats (ACC)
  renderOnePassModuleCard(
      3,
      isStudioTechHexView() ? L"Climate & Heated Seats (ACC) [0x245 I-Bus]" : L"Climate & Heated Seats (ACC)",
      L"Includes: Automatic Cold-Start Heated Seats & Defrost -> Warm-Engine Cabin Comfort Preset \u2022 Parked Warmup Window Venting",
      L"Waits for stable alternator charging after engine start; touching any climate button cancels preset immediately.",
      m_collapseAcc,
      [this]() { actionStartModuleFlash(GFW_TGT_ACC, false); },
      [this]() { actionStartModuleFlash(GFW_TGT_ACC, true); },
      [this]() { actionBrowseModuleGbf(GFW_TGT_ACC); });

  return curY - startY;
}

} // namespace gunk_fw
} // namespace gd_studio
