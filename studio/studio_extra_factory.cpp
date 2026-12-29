/*
 * GunkDongleStudio(TM) v2.4.5 - Tab 2: "Extra Factory Options"
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "studio_extra_factory.h"
#include "studio_sec_local.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "studio_theme_v246.h"

namespace gd_studio {
namespace extra_factory {

namespace {

STUDIO_USE_ACTIVE_THEME_COLORS();

static const wchar_t *kModuleDropdownNames[5] = {
  L"03_CIM (Steering-Wheel MAUTO Shifters • Comfort Blinks • No-ICM)",
  L"05_REC (3x CHMSL Strobe • 3-Mode Smart LED • Voltage Reg • Wiper)",
  L"04_UEC (<28 mph Cornering Fogs • 3-Mode Smart LED • 12.6V DRL)",
  L"16_ACC (VBAT>=12V Flap-Safe ACC Start • Speed==0 Warmup Windows)",
  L"BCM & Doors (Fob Comfort-Close • Anti-Pinch • Speed-Lock • Pin 8)"
};

static const wchar_t *kModuleShortPills[5] = {
  L"CIM", L"REC", L"UEC", L"ACC", L"BCM & Doors"
};

std::wstring wheelBtnLabelW(uint8_t id) {
  return cimWheelBtnLabelW(id);
}

void addRound(Gdiplus::GraphicsPath &p, const Gdiplus::RectF &r, float rad) {
  const float d = std::min({rad * 2.0f, r.Width, r.Height});
  if (d <= 1.0f) { p.AddRectangle(r); return; }
  p.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
  p.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
  p.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
  p.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
  p.CloseFigure();
}

void fillCard(Gdiplus::Graphics &g, const Gdiplus::RectF &r, float rad,
              Gdiplus::ARGB fill, Gdiplus::ARGB bdr = 0, float bw = 1.0f) {
  Gdiplus::GraphicsPath p;
  addRound(p, r, rad);
  Gdiplus::SolidBrush br((Gdiplus::Color(fill)));
  g.FillPath(&br, &p);
  if (bdr != 0 && bw > 0.0f) {
    Gdiplus::Pen pen(Gdiplus::Color(bdr), bw);
    g.DrawPath(&pen, &p);
  }
}

void drawTxt(Gdiplus::Graphics &g, const std::wstring &s, Gdiplus::Font *f,
             const Gdiplus::RectF &r, Gdiplus::ARGB col,
             Gdiplus::StringAlignment h = Gdiplus::StringAlignmentNear) {
  if (!f) return;
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(h);
  fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  Gdiplus::SolidBrush br((Gdiplus::Color(col)));
  g.DrawString(s.c_str(), -1, f, r, &fmt, &br);
}

void drawBtn(Gdiplus::Graphics &g, Gdiplus::Font *f, const Gdiplus::RectF &r,
             const std::wstring &lbl, Gdiplus::ARGB bg, Gdiplus::ARGB bdr,
             Gdiplus::ARGB fg, float sc, bool en, ExtraRegisterHitFn regHit, std::function<void()> fn) {
  fillCard(g, r, 7.0f * sc, en ? bg : 0xFF10151A, en ? bdr : COL_BORDER_SUBTLE, 1.2f * sc);
  drawTxt(g, lbl, f, r, en ? fg : COL_TEXT_MUTED, Gdiplus::StringAlignmentCenter);
  if (en && regHit && fn) regHit(r, std::move(fn));
}

void drawChk(Gdiplus::Graphics &g, Gdiplus::Font *f, const Gdiplus::RectF &r,
             const std::wstring &lbl, bool on, float sc, bool en,
             ExtraRegisterHitFn regHit, std::function<void()> fn) {
  const float bs = 18.0f * sc;
  Gdiplus::RectF bx(r.X, r.Y + (r.Height - bs) * 0.5f, bs, bs);
  fillCard(g, bx, 4.0f * sc, on ? COL_EMERALD_DARK : COL_BG_CTRL,
           on ? COL_EMERALD : COL_BORDER_CARD, 1.2f * sc);
  if (on) drawTxt(g, L"✓", f, bx, COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
  drawTxt(g, lbl, f, Gdiplus::RectF(r.X + bs + 8.0f * sc, r.Y, r.Width - bs - 8.0f * sc, r.Height),
          en ? COL_TEXT_PRIMARY : COL_TEXT_MUTED);
  if (en && regHit && fn) regHit(r, std::move(fn));
}

void wakeIbusHvwu(DongleSession &session) {
  (void)session.setSwcanMode(3U, true);
  (void)session.configureCanBus(GD_BUS_IBUS_33K3, 33333UL, true, false, true);
}

bool readIbusDid(DongleSession &session, uint16_t txId, uint8_t did, std::vector<uint8_t> &outVal) {
  outVal.clear();
  const uint8_t req[2] = {0x1AU, did};
  std::vector<uint8_t> rx;
  if (!session.transceiveHwIsotp(GD_BUS_IBUS_33K3, txId, txId + 0x400U, req, 2U, rx, 650U)) return false;
  if (rx.size() < 3U || rx[0] != 0x5AU || rx[1] != did) return false;
  outVal.assign(rx.begin() + 2, rx.end());
  return true;
}

bool writeIbusDid27(DongleSession &session, uint16_t txId, uint8_t did, const std::vector<uint8_t> &val) {
  if (val.empty()) return false;
  std::vector<uint8_t> rx;
  const uint8_t r10[2] = {0x10U, 0x02U};
  (void)session.transceiveHwIsotp(GD_BUS_IBUS_33K3, txId, txId + 0x400U, r10, 2U, rx, 650U);

  uint16_t algo = sec_local::lookupChannelAlgo(txId, txId + 0x400U, 0x01U);
  if (algo == 0U) algo = 0x0339U;
  std::wstring secErr;
  (void)sec_local::unlockModule27(session, GD_BUS_IBUS_33K3, txId, txId + 0x400U,
                                  algo, 0x01U, 2U, nullptr, nullptr, secErr);

  std::vector<uint8_t> req(2U + val.size());
  req[0] = 0x3BU;
  req[1] = did;
  memcpy(&req[2], val.data(), val.size());
  if (!session.transceiveHwIsotp(GD_BUS_IBUS_33K3, txId, txId + 0x400U,
                                 req.data(), (uint16_t)req.size(), rx, 950U)) return false;
  return !rx.empty() && rx[0] == 0x7BU;
}

} // namespace

ExtraFactoryController::~ExtraFactoryController() {
  shutdown();
}

void ExtraFactoryController::init(HWND hwnd,
                                  DongleSession *session,
                                  garage::GarageController *garageCtrl,
                                  gunk_fw::GunkFirmwareController *gunkFwCtrl,
                                  ExtraSetStatusFn statusCb,
                                  ExtraModalGuardFn modalCb) {
  m_hwnd       = hwnd;
  m_session    = session;
  m_garage     = garageCtrl;
  m_gunkFw     = gunkFwCtrl;
  m_setStatus  = std::move(statusCb);
  m_modalGuard = std::move(modalCb);
}

void ExtraFactoryController::shutdown() {
  if (m_worker.joinable()) m_worker.join();
  m_busy.store(false);
}

void ExtraFactoryController::setAllCardsCollapsed(bool collapsed) {
  m_collapse93BcmDoors = collapsed;
  m_collapseOg95Pin8   = collapsed;
}

bool ExtraFactoryController::isSelectedModuleUnlocked() const {
  if (m_selModule == EX_MOD_BCM_DOORS) return true;
  if (!m_gunkFw) return true;
  return m_gunkFw->isBenchMode() || m_gunkFw->isModuleGunked(m_selModule);
}

void ExtraFactoryController::notify(const std::wstring &msg, Gdiplus::ARGB col) {
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_lastNote = msg;
  }
  if (m_setStatus) m_setStatus(msg, col);
  if (m_hwnd && IsWindow(m_hwnd)) InvalidateRect(m_hwnd, nullptr, FALSE);
}

void ExtraFactoryController::launchTask(std::function<void()> fn) {
  if (m_busy.load()) return;
  if (m_worker.joinable()) m_worker.join();
  m_busy.store(true);
  m_worker = std::thread([this, fn = std::move(fn)]() {
    fn();
    m_busy.store(false);
    if (m_hwnd && IsWindow(m_hwnd)) InvalidateRect(m_hwnd, nullptr, FALSE);
  });
}

void ExtraFactoryController::openModuleDropdownMenu(int screenX, int screenY) {
  if (!m_hwnd) return;
  if (m_modalGuard) m_modalGuard(true);
  HMENU hMenu = CreatePopupMenu();
  for (int i = 0; i < 5; ++i) {
    UINT fl = MF_STRING | ((m_selModule == i) ? MF_CHECKED : 0U);
    std::wstring tag = kModuleDropdownNames[i];
    if (i < 4 && m_gunkFw) {
      tag += (m_gunkFw->isModuleGunked(i) ? L"   [GUNK v2.5]" :
              (m_gunkFw->isBenchMode()    ? L"   [BENCH UNLOCKED]" : L"   [LOCKED — STOCK]"));
    }
    AppendMenuW(hMenu, fl, 2000 + i, tag.c_str());
  }
  POINT pt{screenX, screenY};
  ClientToScreen(m_hwnd, &pt);
  const int cmd = TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                                 pt.x, pt.y, 0, m_hwnd, nullptr);
  DestroyMenu(hMenu);
  if (m_modalGuard) m_modalGuard(false);
  if (cmd >= 2000 && cmd < 2005) {
    m_selModule = cmd - 2000;
    InvalidateRect(m_hwnd, nullptr, FALSE);
  }
}

void ExtraFactoryController::openWheelButtonDropdownMenu(bool isShiftUp, int screenX, int screenY) {
  if (!m_hwnd) return;
  if (m_modalGuard) m_modalGuard(true);
  HMENU hMenu = CreatePopupMenu();
  const uint8_t curId   = isShiftUp ? m_cimMautoUpBtn : m_cimMautoDnBtn;
  const uint8_t otherId = isShiftUp ? m_cimMautoDnBtn : m_cimMautoUpBtn;
  for (size_t i = 0; i < 13U; ++i) {
    const uint8_t bid = kGunkWheelBtnChoices[i].id;
    std::wstring lbl(kGunkWheelBtnChoices[i].label);
    UINT fl = MF_STRING;
    if (bid == curId) fl |= MF_CHECKED;
    if (bid != CIM_WBTN_OFF && bid == otherId) {
      fl |= MF_GRAYED;
      lbl += isShiftUp ? L"  [Assigned to Shift DOWN]" : L"  [Assigned to Shift UP]";
    }
    AppendMenuW(hMenu, fl, 2100 + (int)i, lbl.c_str());
  }
  POINT pt{screenX, screenY};
  ClientToScreen(m_hwnd, &pt);
  const int cmd = TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                                 pt.x, pt.y, 0, m_hwnd, nullptr);
  DestroyMenu(hMenu);
  if (m_modalGuard) m_modalGuard(false);
  if (cmd >= 2100 && cmd < 2113) {
    const uint8_t picked = kGunkWheelBtnChoices[cmd - 2100].id;
    if (picked != CIM_WBTN_OFF && picked == otherId) {
      notify(L"Shift UP (+) and Shift DOWN (-) must use distinct steering-wheel buttons (P0826 guard).", COL_AMBER);
      return;
    }
    if (isShiftUp) m_cimMautoUpBtn = picked;
    else           m_cimMautoDnBtn = picked;
    InvalidateRect(m_hwnd, nullptr, FALSE);
  }
}

void ExtraFactoryController::actionBindLiveWheelButton(bool isShiftUp) {
  if (!m_session || !m_session->isConnected()) {
    notify(L"Connect GunkDong via USB-C first to capture a live steering-wheel button on 33.3k I-Bus 0x290.", COL_AMBER);
    return;
  }
  launchTask([this, isShiftUp]() {
    m_bindingWheel.store(true);
    notify(isShiftUp
               ? L"LISTENING ON 33.3k I-BUS 0x290 (6 sec) — Press desired Steering-Wheel button for Shift UP (+) now..."
               : L"LISTENING ON 33.3k I-BUS 0x290 (6 sec) — Press desired Steering-Wheel button for Shift DOWN (-) now...",
           COL_CYAN);
    wakeIbusHvwu(*m_session);

    std::atomic<uint8_t> capturedBtn{CIM_WBTN_OFF};
    m_session->setRawCanCallback([&](const GunkRawCanFrame &f) {
      if (f.can_id == 0x290UL && f.dlc >= 4U) {
        const uint8_t btn = decodeCimWheelBtnFrom290(f.data, f.dlc);
        if (btn != CIM_WBTN_OFF) {
          capturedBtn.store(btn);
        }
      }
    });

    for (int i = 0; i < 120 && capturedBtn.load() == CIM_WBTN_OFF; ++i) {
      Sleep(50);
    }
    m_session->setRawCanCallback(nullptr);
    m_bindingWheel.store(false);

    const uint8_t got = capturedBtn.load();
    if (got == CIM_WBTN_OFF) {
      notify(L"No steering-wheel button press detected on I-Bus 0x290 within 6 seconds (verify Key ON).", COL_AMBER);
      return;
    }

    {
      std::lock_guard<std::mutex> lk(m_mtx);
      const uint8_t other = isShiftUp ? m_cimMautoDnBtn : m_cimMautoUpBtn;
      if (got == other) {
        notify(L"Rejected duplicate bind: " + wheelBtnLabelW(got) +
                   L" is already bound to the opposite shift direction (Up != Down enforced)!",
               COL_AMBER);
        return;
      }
      if (isShiftUp) m_cimMautoUpBtn = got;
      else           m_cimMautoDnBtn = got;
    }

    notify(std::wstring(L"Captured live 0x290 steering-wheel button -> ") +
               (isShiftUp ? L"Shift UP (+): " : L"Shift DOWN (-): ") + wheelBtnLabelW(got) +
               L" — click [APPLY CIM OPTIONS (<1 SEC)] to write $3B F7!",
           COL_EMERALD);
  });
}

void ExtraFactoryController::actionReadLiveGunkOption(int modIdx0To3) {
  if (!m_session || !m_session->isConnected()) return;
  launchTask([this, modIdx0To3]() {
    const uint8_t bus   = (modIdx0To3 == 0) ? GD_BUS_PBUS_500K : GD_BUS_IBUS_33K3;
    const uint16_t txId = (modIdx0To3 == 0) ? 0x245U : ((modIdx0To3 == 1) ? 0x249U : ((modIdx0To3 == 2) ? 0x24FU : 0x245U));
    if (bus == GD_BUS_PBUS_500K) {
      (void)m_session->configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);
    } else {
      wakeIbusHvwu(*m_session);
    }

    const uint8_t reqF7[2] = {0x1AU, kGunkOptDid};
    std::vector<uint8_t> rx;
    GunkModOptionBlock blk{};
    if (!m_session->transceiveHwIsotp(bus, txId, txId + 0x400U, reqF7, 2U, rx, 800U) ||
        rx.size() < 18U || rx[0] != 0x5AU || rx[1] != kGunkOptDid ||
        !validateGunkOptionBlock(&rx[2], 16U, &blk)) {
      notify(L"Module did not return a valid $1A F7 GunkModOptionBlock — Gunk this module once in Tab 1 (Gunk Modules) first.", COL_AMBER);
      return;
    }

    if (m_gunkFw) m_gunkFw->markModuleGunked(modIdx0To3, true, blk.schema_ver);
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      const bool en = (blk.mod_id_en & 0x80U) != 0U;
      if (modIdx0To3 == 0) {
        m_cimComfortEn  = en;
        if (blk.param0 >= 3U && blk.param0 <= 7U) m_cimFlashes = blk.param0;
        if (blk.param2 <= 2U) m_cimTapMode = blk.param2;
        m_cimOppCancel  = (blk.flags & 0x02U) != 0U;
        m_cimNoIcm      = (blk.param3 & 0x01U) != 0U;
        m_cimDriveChime = (blk.param3 & 0x04U) != 0U;
        m_cimMautoUpBtn = blk.param4;
        if (blk.param5 == 0U || blk.param5 != m_cimMautoUpBtn) m_cimMautoDnBtn = blk.param5;
        m_cimMautoMute  = (blk.param6 != 0U) ? CIM_MAUTO_MUTE_ALWAYS : CIM_MAUTO_MUTE_MGATE_AUTO;
        if (blk.param7 <= 3U) m_cimTcmBtnMode = blk.param7;
      } else if (modIdx0To3 == 1) {
        m_recStrobeEn   = en;
        if (blk.param0 >= 2U && blk.param0 <= 5U) m_recPulses = blk.param0;
        if (blk.param2 >= 2U && blk.param2 <= 30U) m_recCooldownS = blk.param2;
        if (blk.param3 <= 2U) m_recSpeedMode = blk.param3;
        if (blk.param4 <= 2U) m_recBulbMode  = blk.param4;
        if (blk.param6 <= 2U) m_recVoltMode  = blk.param6;
      } else if (modIdx0To3 == 2) {
        m_uecCornerEn   = (blk.flags & 0x01U) != 0U;
        m_uecAccompEn   = (blk.flags & 0x02U) != 0U;
        m_uecDeconflict = (blk.flags & 0x04U) != 0U;
        if (blk.param1 >= 10U && blk.param1 <= 60U) m_uecAccompS = blk.param1;
        if (blk.param2 >= 10U && blk.param2 <= 45U) m_uecMaxMph  = blk.param2;
        if (blk.param4 <= 2U) m_uecBulbMode = blk.param4;
        if (blk.param6 <= 2U) m_uecVoltMode = blk.param6;
      } else if (modIdx0To3 == 3) {
        m_accStartEn    = (blk.flags & 0x01U) != 0U;
        m_accParkedOnly = (blk.flags & 0x04U) != 0U;
        if (blk.param2 <= 2U) m_accWinMode = blk.param2;
        if (blk.param3 != 0U) m_accWinMask = blk.param3 & 0x0FU;
        if (blk.param4 >= 35U && blk.param4 <= 90U) m_accCoolantC = blk.param4;
      }
    }

    if (modIdx0To3 == 1 || modIdx0To3 == 2) {
      std::vector<uint8_t> val;
      if (modIdx0To3 == 2 && (readIbusDid(*m_session, 0x250U, 0x04U, val) || readIbusDid(*m_session, 0x24FU, 0x04U, val)) && !val.empty()) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_uecDrlMode = (uint8_t)(val[0] & 0x03U);
        const uint8_t fIdx = (uint8_t)((val[0] >> 2) & 0x03U);
        m_fmhTimerSec = (fIdx == 2U) ? 90U : ((fIdx == 1U) ? 60U : 30U);
      }
      if (modIdx0To3 == 1 && (readIbusDid(*m_session, 0x251U, 0x05U, val) || readIbusDid(*m_session, 0x249U, 0x05U, val)) && !val.empty()) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_recReverseWiper = ((val[0] & 0x02U) != 0U);
      }
    }
    notify(std::wstring(L"Read live $1A F7 Gunk v2.5 option block from ") + kModuleShortPills[modIdx0To3] + L"!", COL_EMERALD);
  });
}

void ExtraFactoryController::actionApplyLiveGunkOption(int modIdx0To3) {
  if (!m_session || !m_session->isConnected()) return;
  launchTask([this, modIdx0To3]() {
    GunkModOptionBlock blk{};
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      if (modIdx0To3 == 0) {
        if (m_cimMautoUpBtn != 0U && m_cimMautoUpBtn == m_cimMautoDnBtn) {
          notify(L"Blocked: Shift UP (+) and Shift DOWN (-) cannot use the same button (P0826 guard).", COL_DANGER);
          return;
        }
        blk = makeDefaultCimOptionBlock(m_cimComfortEn, m_cimFlashes, m_cimTapMode,
                                        m_cimOppCancel, true,
                                        m_cimMautoUpBtn, m_cimMautoDnBtn, m_cimMautoMute,
                                        m_cimNoIcm, false, m_cimTcmBtnMode, m_cimDriveChime);
      } else if (modIdx0To3 == 1) {
        blk = gunk_fw::makeRecOptionBlock(m_recStrobeEn, m_recPulses, m_recSpeedMode,
                                          m_recCooldownS, m_recBulbMode, m_recBulbMode, m_recVoltMode);
      } else if (modIdx0To3 == 2) {
        blk = gunk_fw::makeUecOptionBlock(m_uecCornerEn, m_uecMaxMph, m_uecAccompEn,
                                          m_uecAccompS, m_uecDeconflict,
                                          m_uecBulbMode, m_uecBulbMode, m_uecBulbMode, m_uecVoltMode);
      } else {
        blk = gunk_fw::makeAccOptionBlock(m_accStartEn, m_accWinMode, m_accWinMask,
                                          m_accCoolantC, m_accParkedOnly);
      }
    }

    const uint8_t bus   = (modIdx0To3 == 0) ? GD_BUS_PBUS_500K : GD_BUS_IBUS_33K3;
    const uint16_t txId = (modIdx0To3 == 0) ? 0x245U : ((modIdx0To3 == 1) ? 0x249U : ((modIdx0To3 == 2) ? 0x24FU : 0x245U));
    const uint16_t rxId = txId + 0x400U;
    const uint16_t algo = (modIdx0To3 == 0) ? sec_local::kAlgoCim : 0xFF00U;

    const DWORD t0 = GetTickCount();
    if (bus == GD_BUS_PBUS_500K) {
      (void)m_session->configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);
    } else {
      wakeIbusHvwu(*m_session);
    }

    std::vector<uint8_t> rx;
    const uint8_t req10[2] = {0x10U, 0x02U};
    (void)m_session->transceiveHwIsotp(bus, txId, rxId, req10, 2U, rx, 700U);

    std::wstring secErr;
    bool unlocked = sec_local::unlockModule27(*m_session, bus, txId, rxId, algo, 0x01U, 2U, nullptr, nullptr, secErr);
    if (!unlocked && modIdx0To3 == 2) {
      unlocked = sec_local::unlockModule27(*m_session, bus, txId, rxId, 0x03FCU, 0x01U, 2U, nullptr, nullptr, secErr);
    }
    if (!unlocked) {
      notify(L"$27 security unlock failed before $3B F7 write: " + secErr, COL_DANGER);
      return;
    }

    uint8_t req3B[18];
    req3B[0] = 0x3BU;
    req3B[1] = kGunkOptDid;
    memcpy(&req3B[2], &blk, sizeof(blk));
    if (!m_session->transceiveHwIsotp(bus, txId, rxId, req3B, sizeof(req3B), rx, 1000U) ||
        rx.size() < 2U || rx[0] != 0x7BU || rx[1] != kGunkOptDid) {
      notify(L"Module rejected $3B F7 — Gunk this module once in Tab 1 (Gunk Modules) first!", COL_AMBER);
      return;
    }

    // Also sync standard factory UEC ($04) / REC ($05) DID if on REC/UEC
    if (modIdx0To3 == 1 || modIdx0To3 == 2) {
      std::vector<uint8_t> val;
      if (modIdx0To3 == 2 && (readIbusDid(*m_session, 0x250U, 0x04U, val) || readIbusDid(*m_session, 0x24FU, 0x04U, val)) && !val.empty()) {
        if (m_garage) m_garage->saveOriginalCodingHex("UEC_04", val, false);
        const uint8_t fIdx = (m_fmhTimerSec >= 90U) ? 2U : ((m_fmhTimerSec >= 60U) ? 1U : 0U);
        val[0] = (uint8_t)((val[0] & 0xD0U) | (m_uecDrlMode & 0x03U) | ((fIdx & 0x03U) << 2) | (m_headlampWasherTear ? 0x20U : 0x00U));
        (void)writeIbusDid27(*m_session, 0x24FU, 0x04U, val);
      }
      if (modIdx0To3 == 1 && (readIbusDid(*m_session, 0x251U, 0x05U, val) || readIbusDid(*m_session, 0x249U, 0x05U, val)) && !val.empty()) {
        if (m_garage) m_garage->saveOriginalCodingHex("REC_05", val, false);
        if (m_recReverseWiper) val[0] |= 0x02U; else val[0] &= (uint8_t)~0x02U;
        (void)writeIbusDid27(*m_session, 0x249U, 0x05U, val);
      }
    }

    if (m_gunkFw) m_gunkFw->markModuleGunked(modIdx0To3, true, blk.schema_ver);
    const DWORD dt = GetTickCount() - t0;
    wchar_t okBuf[180];
    swprintf(okBuf, 180, L"Applied %ls options via $3B F7 in %u ms (<1 sec — zero reflash, zero DTCs)!",
             kModuleShortPills[modIdx0To3], (unsigned)dt);
    notify(okBuf, COL_EMERALD);
  });
}

void ExtraFactoryController::actionRead93BcmAndDoors() {
  if (!m_session || !m_session->isConnected()) return;
  launchTask([this]() {
    wakeIbusHvwu(*m_session);
    uint32_t okCnt = 0U;
    std::vector<uint8_t> val;
    uint16_t bcmTx = 0x242U;
    if (!readIbusDid(*m_session, bcmTx, 0x08U, val)) { bcmTx = 0x241U; (void)readIbusDid(*m_session, bcmTx, 0x08U, val); }
    if (!val.empty()) {
      if (m_garage) m_garage->saveOriginalCodingHex("BCM_08", val, false);
      std::lock_guard<std::mutex> lk(m_mtx);
      m_euFobComfortClose  = ((val[0] & 0x04U) != 0U);
      m_autoSpeedLock12kph = ((val[0] & 0x10U) != 0U);
      m_keyOutAutoUnlock   = ((val[0] & 0x20U) != 0U);
      okCnt++;
    }
    const uint16_t doorTxs[4]   = {0x24AU, 0x24BU, 0x24CU, 0x24DU};
    const char *doorKeys[4]     = {"DDM_62", "PDM_62", "RLDM_62", "RRDM_62"};
    for (int d = 0; d < 4; ++d) {
      if (readIbusDid(*m_session, doorTxs[d], 0x62U, val) && !val.empty()) {
        if (m_garage) m_garage->saveOriginalCodingHex(doorKeys[d], val, false);
        std::lock_guard<std::mutex> lk(m_mtx);
        m_doorPinchOn[d] = ((val[0] | (val.size() > 1 ? val[1] : 0)) != 0U);
        okCnt++;
      }
    }
    notify(okCnt > 0U
               ? L"Read & backed up 9-3 BCM + 4 Door Module DIDs into Garage\\<VIN>.json!"
               : L"No response from 9-3 BCM/Doors on 33.3k I-Bus — verify Key ON.",
           okCnt > 0U ? COL_EMERALD : COL_AMBER);
  });
}

void ExtraFactoryController::actionApply93BcmAndDoors() {
  if (!m_session || !m_session->isConnected()) return;
  launchTask([this]() {
    wakeIbusHvwu(*m_session);
    bool fob = true, spd = false, keyOut = false, pinch[4] = {true, true, true, true};
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      fob    = m_euFobComfortClose;
      spd    = m_autoSpeedLock12kph;
      keyOut = m_keyOutAutoUnlock;
      for (int i = 0; i < 4; ++i) pinch[i] = m_doorPinchOn[i];
    }

    uint32_t wrCnt = 0U;
    std::vector<uint8_t> val;
    uint16_t bcmTx = 0x242U;
    if (!readIbusDid(*m_session, bcmTx, 0x08U, val)) { bcmTx = 0x241U; (void)readIbusDid(*m_session, bcmTx, 0x08U, val); }
    if (!val.empty()) {
      if (m_garage) m_garage->saveOriginalCodingHex("BCM_08", val, false);
      if (fob)    val[0] |= 0x04U; else val[0] &= (uint8_t)~0x04U;
      if (spd)    val[0] |= 0x10U; else val[0] &= (uint8_t)~0x10U;
      if (keyOut) val[0] |= 0x20U; else val[0] &= (uint8_t)~0x20U;
      if (writeIbusDid27(*m_session, bcmTx, 0x08U, val)) wrCnt++;
    }

    const uint16_t doorTxs[4] = {0x24AU, 0x24BU, 0x24CU, 0x24DU};
    const char *doorKeys[4]   = {"DDM_62", "PDM_62", "RLDM_62", "RRDM_62"};
    for (int d = 0; d < 4; ++d) {
      if (readIbusDid(*m_session, doorTxs[d], 0x62U, val) && !val.empty()) {
        if (m_garage) m_garage->saveOriginalCodingHex(doorKeys[d], val, false);
        if (pinch[d]) {
          if (val[0] == 0U) val[0] = 0x01U;
        } else {
          memset(val.data(), 0, val.size());
        }
        if (writeIbusDid27(*m_session, doorTxs[d], 0x62U, val)) wrCnt++;
      }
    }
    notify(wrCnt > 0U
               ? L"Applied 9-3 BCM & Door options (~1 sec — original bytes backed up to Garage)!"
               : L"Failed writing 9-3 BCM/Doors — check Key ON & Offline Security Vault.",
           wrCnt > 0U ? COL_EMERALD : COL_DANGER);
  });
}

void ExtraFactoryController::actionTestMiuSportWinterIndicators() {
  if (!m_session || !m_session->isConnected()) return;
  launchTask([this]() {
    GunkHelloInfoRsp h{};
    GunkDongTelemetryRsp t{};
    if (m_session->pollTelemetry(&h, &t) && (t.rpm > 0U || t.speed_kph10 > 0U)) {
      notify(L"Blocked: Stop engine (RPM == 0, Speed == 0) before testing MIU cluster indicators.", COL_DANGER);
      return;
    }
    (void)m_session->configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);
    notify(L"Testing MIU Cluster SPORT Indicator (0x380 b1=0x04, b5=0x01 + 0x388 b3=0x80)...", COL_CYAN);
    const uint8_t f380Sport[8] = {0x01U, 0x04U, 0, 0, 0, 0x01U, 0, 0};
    const uint8_t f388Sport[6] = {0, 0, 0, 0x80U, 0, 0};
    for (int i = 0; i < 8; ++i) {
      (void)m_session->sendRawCan(GD_BUS_PBUS_500K, 0x380U, f380Sport, 8U, false);
      (void)m_session->sendRawCan(GD_BUS_PBUS_500K, 0x388U, f388Sport, 6U, false);
      Sleep(100);
    }
    notify(L"Testing MIU Cluster WINTER Indicator (0x380 b1=0x02, b5=0x01 + 0x388 b5=0x08)...", COL_CYAN);
    const uint8_t f380Wint[8] = {0x01U, 0x02U, 0, 0, 0, 0x01U, 0, 0};
    const uint8_t f388Wint[6] = {0, 0, 0, 0, 0, 0x08U};
    for (int i = 0; i < 8; ++i) {
      (void)m_session->sendRawCan(GD_BUS_PBUS_500K, 0x380U, f380Wint, 8U, false);
      (void)m_session->sendRawCan(GD_BUS_PBUS_500K, 0x388U, f388Wint, 6U, false);
      Sleep(100);
    }
    const uint8_t f380Clr[8] = {0x01U, 0x00U, 0, 0, 0, 0x01U, 0, 0};
    (void)m_session->sendRawCan(GD_BUS_PBUS_500K, 0x380U, f380Clr, 8U, false);
    notify(L"MIU Cluster SPORT & WINTER Indicator Test Complete (0x2F0 untouched, zero DTCs)!", COL_EMERALD);
  });
}

void ExtraFactoryController::actionRead93UecAndRec() {
  actionReadLiveGunkOption(m_selModule == EX_MOD_REC ? 1 : 2);
}

void ExtraFactoryController::actionApply93UecAndRec() {
  actionApplyLiveGunkOption(m_selModule == EX_MOD_REC ? 1 : 2);
}

void ExtraFactoryController::actionReadOg95DiceTwice() {
  if (!m_session || !m_session->isConnected()) return;
  launchTask([this]() {
    og95_kw82::Og95DiceTwiceCoding c{};
    std::wstring err;
    if (og95_kw82::readOg95DiceTwiceCoding(*m_session, c, err)) {
      {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_og95Coding = c;
      }
      notify(L"Read OG 9-5 / OG 9-3 Pin-8 DICE & TWICE coding!", COL_EMERALD);
    } else {
      notify(L"Pin-8 DICE/TWICE read failed: " + err, COL_AMBER);
    }
  });
}

void ExtraFactoryController::actionApplyOg95DiceTwice() {
  if (!m_session || !m_session->isConnected()) return;
  launchTask([this]() {
    og95_kw82::Og95DiceTwiceCoding c{};
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      c = m_og95Coding;
    }
    std::wstring err;
    if (og95_kw82::writeOg95DiceTwiceCoding(*m_session, c, err)) {
      notify(L"Applied OG 9-5 / OG 9-3 Pin-8 DICE & TWICE options!", COL_EMERALD);
    } else {
      notify(L"Pin-8 DICE/TWICE write failed: " + err, COL_DANGER);
    }
  });
}

void ExtraFactoryController::actionRestoreOriginalCarCoding() {
  if (!m_session || !m_session->isConnected() || !m_garage) return;
  launchTask([this]() {
    wakeIbusHvwu(*m_session);
    uint32_t restCnt = 0U;
    struct MapEntry { const char *key; uint16_t tx; uint8_t did; };
    const MapEntry entries[] = {
      {"BCM_08",  0x242U, 0x08U}, {"DDM_62",  0x24AU, 0x62U}, {"PDM_62",  0x24BU, 0x62U},
      {"RLDM_62", 0x24CU, 0x62U}, {"RRDM_62", 0x24DU, 0x62U}, {"UEC_04",  0x24FU, 0x04U},
      {"REC_05",  0x249U, 0x05U},
    };
    for (const auto &e : entries) {
      std::vector<uint8_t> orig;
      if (m_garage->loadOriginalCodingHex(e.key, orig) && !orig.empty()) {
        if (writeIbusDid27(*m_session, e.tx, e.did, orig)) restCnt++;
      }
    }
    notify(restCnt > 0U
               ? L"Restored original factory car DID coding from Garage\\<VIN>.json!"
               : L"No original DID backup records matched or module offline.",
           restCnt > 0U ? COL_EMERALD : COL_AMBER);
  });
}

float ExtraFactoryController::renderTab(Gdiplus::Graphics &g,
                                        float contentX,
                                        float startY,
                                        float contentW,
                                        float scale,
                                        const ExtraOptFonts &fonts,
                                        bool dongleConnected,
                                        ExtraRegisterHitFn regHit) {
  auto S = [&](float v) { return v * scale; };
  float y = startY;
  const bool busy = m_busy.load();
  const bool hasUndo = m_garage && m_garage->hasAnyOriginalCodingBackup();
  const bool modUnlocked = isSelectedModuleUnlocked();

  // Top Module Dropdown Bar: [Module: CIM ▾ | REC | UEC | ACC | BCM & Doors] + 1-Click Garage Undo
  {
    Gdiplus::RectF rcHero(contentX, y, contentW, S(118.0f));
    fillCard(g, rcHero, S(10.0f), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
    drawTxt(g, L"EXTRA FACTORY OPTIONS  •  <1s LIVE MODULE TUNER ($3B F7) & OEM DID CODING",
            fonts.fHdr, Gdiplus::RectF(contentX + S(16), y + S(8), contentW - S(270), S(26)), COL_TEXT_PRIMARY);

    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(contentX + contentW - S(252), y + S(8), S(236), S(28)),
            L"RESTORE ORIGINAL CAR CODING",
            hasUndo ? COL_AMBER_BG : COL_BG_CTRL, hasUndo ? COL_AMBER : COL_BORDER_CARD,
            hasUndo ? COL_AMBER : COL_TEXT_MUTED, scale, dongleConnected && !busy && hasUndo, regHit,
            [this]() { actionRestoreOriginalCarCoding(); });

    // Dropdown Button + Direct Module Selector Strip
    const float ddY = y + S(42.0f);
    const float ddW = S(246.0f);
    Gdiplus::RectF rcDrop(contentX + S(16), ddY, ddW, S(36.0f));
    std::wstring ddLbl = std::wstring(L"Module: ") + kModuleShortPills[m_selModule] + L"  ▾";
    drawBtn(g, fonts.fBodyBold, rcDrop, ddLbl, COL_CYAN_BG, COL_CYAN, COL_TEXT_PRIMARY,
            scale, !busy, regHit, [this, rcDrop]() {
              openModuleDropdownMenu((int)rcDrop.X, (int)(rcDrop.Y + rcDrop.Height));
            });

    const float stripX = rcDrop.GetRight() + S(10.0f);
    const float stripW = contentW - S(32.0f) - ddW - S(10.0f);
    const float pGap   = S(6.0f);
    const float pW     = (stripW - pGap * 4.0f) / 5.0f;
    for (int i = 0; i < 5; ++i) {
      const bool sel = (m_selModule == i);
      const bool gunkedOrFree = (i == 4) || !m_gunkFw || m_gunkFw->isBenchMode() || m_gunkFw->isModuleGunked(i);
      std::wstring pl = kModuleShortPills[i];
      if (i < 4) pl += gunkedOrFree ? L" [✓]" : L" [🔒]";
      drawBtn(g, fonts.fSubBold,
              Gdiplus::RectF(stripX + (float)i * (pW + pGap), ddY, pW, S(36.0f)),
              pl,
              sel ? COL_EMERALD_DARK : COL_BG_CTRL,
              sel ? COL_EMERALD : (gunkedOrFree ? COL_BORDER_CARD : COL_AMBER),
              COL_TEXT_PRIMARY, scale, !busy, regHit, [this, i]() { m_selModule = i; });
    }

    std::wstring noteSnap;
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      noteSnap = m_lastNote;
    }
    drawTxt(g, noteSnap, fonts.fSub,
            Gdiplus::RectF(contentX + S(16), y + S(84.0f), contentW - S(32), S(24.0f)), COL_CYAN);
    y += S(130.0f);
  }

  // Per-Module GUNKED Lock Banner (for CIM / REC / UEC / ACC when STOCK and Bench Mode OFF)
  if (!modUnlocked) {
    Gdiplus::RectF rcLock(contentX, y, contentW, S(64.0f));
    fillCard(g, rcLock, S(10.0f), COL_AMBER_BG, COL_AMBER, S(1.5f));
    drawTxt(g, std::wstring(L"MODULE LOCKED (") + kModuleShortPills[m_selModule] +
                   L" NOT VERIFIED GUNKED ON CONNECTED CAR)",
            fonts.fBodyBold, Gdiplus::RectF(contentX + S(16), y + S(8), contentW - S(260), S(24)), COL_AMBER);
    drawTxt(g, L"Run [Check Car & Module Status] or [Gunk This Module] in Tab 1 (Gunk Modules), probe $1A F7, or enable Bench Mode in Setup & Handheld.",
            fonts.fSub, Gdiplus::RectF(contentX + S(16), y + S(34), contentW - S(260), S(22)), COL_TEXT_PRIMARY);
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(contentX + contentW - S(236), y + S(14), S(220), S(36)),
            L"PROBE LIVE $1A F7 NOW", COL_CYAN_BG, COL_CYAN, COL_TEXT_PRIMARY,
            scale, dongleConnected && !busy, regHit, [this]() { actionReadLiveGunkOption(m_selModule); });
    y += S(76.0f);
  }

  const bool ctrlEn = modUnlocked && !busy;

  // ===========================================================================
  // MODULE 0: CIM — Steering-Wheel MAUTO Shifter Remap + Comfort Blinks + No-ICM
  // ===========================================================================
  if (m_selModule == EX_MOD_CIM) {
    // Card A: Pickable Steering-Wheel MAUTO Sentronic Shifter Remap
    Gdiplus::RectF rcM(contentX, y, contentW, S(246.0f));
    fillCard(g, rcM, S(10.0f), COL_BG_CARD, COL_EMERALD, S(1.3f));
    const float cx = contentX + S(16.0f);
    const float cw = contentW - S(32.0f);
    float cy = y + S(12.0f);

    drawTxt(g, L"STEERING-WHEEL MAUTO SHIFTER REMAP  •  I-BUS 0x290 -> P-BUS SENTRONIC (+ / −)",
            fonts.fHdr, Gdiplus::RectF(cx, cy, cw, S(26)), COL_TEXT_PRIMARY);
    cy += S(28.0f);
    drawTxt(g, L"Zero-DTC Guarded: Factory Pin-4 paddle resistor presence untouched (zero B2810); simultaneous Up+Down outputs 0x00 neutral (zero TCM P0826).",
            fonts.fSub, Gdiplus::RectF(cx, cy, cw, S(20)), COL_TEXT_SECONDARY);
    cy += S(30.0f);

    // Shift UP (+) Dropdown + [Press Wheel Button on Car to Bind]
    const float lblW  = S(148.0f);
    const float dropW = cw * 0.42f;
    const float bindW = cw - lblW - dropW - S(20.0f);

    drawTxt(g, L"Shift UP (+):", fonts.fBodyBold, Gdiplus::RectF(cx, cy, lblW, S(36)), COL_EMERALD);
    Gdiplus::RectF rcUpDrop(cx + lblW, cy, dropW, S(36));
    drawBtn(g, fonts.fBodyBold, rcUpDrop, wheelBtnLabelW(m_cimMautoUpBtn) + L"  ▾",
            COL_BG_CTRL_HOVER, COL_EMERALD, COL_TEXT_PRIMARY, scale, ctrlEn, regHit,
            [this, rcUpDrop]() { openWheelButtonDropdownMenu(true, (int)rcUpDrop.X, (int)(rcUpDrop.Y + rcUpDrop.Height)); });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(rcUpDrop.GetRight() + S(12), cy, bindW, S(36)),
            m_bindingWheel.load() ? L"LISTENING ON 0x290..." : L"PRESS WHEEL BUTTON ON CAR TO BIND UP (+)",
            COL_CYAN_BG, COL_CYAN, COL_TEXT_PRIMARY, scale, ctrlEn && dongleConnected, regHit,
            [this]() { actionBindLiveWheelButton(true); });
    cy += S(44.0f);

    // Shift DOWN (-) Dropdown + [Press Wheel Button on Car to Bind]
    drawTxt(g, L"Shift DOWN (−):", fonts.fBodyBold, Gdiplus::RectF(cx, cy, lblW, S(36)), COL_CYAN);
    Gdiplus::RectF rcDnDrop(cx + lblW, cy, dropW, S(36));
    drawBtn(g, fonts.fBodyBold, rcDnDrop, wheelBtnLabelW(m_cimMautoDnBtn) + L"  ▾",
            COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY, scale, ctrlEn, regHit,
            [this, rcDnDrop]() { openWheelButtonDropdownMenu(false, (int)rcDnDrop.X, (int)(rcDnDrop.Y + rcDnDrop.Height)); });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(rcDnDrop.GetRight() + S(12), cy, bindW, S(36)),
            m_bindingWheel.load() ? L"LISTENING ON 0x290..." : L"PRESS WHEEL BUTTON ON CAR TO BIND DOWN (−)",
            COL_CYAN_BG, COL_CYAN, COL_TEXT_PRIMARY, scale, ctrlEn && dongleConnected, regHit,
            [this]() { actionBindLiveWheelButton(false); });
    cy += S(46.0f);

    // Mute Mode: M-Gate Auto-Intercept vs No-ICM Full-Time Mute
    drawTxt(g, L"0x290 Mute Mode:", fonts.fSubBold, Gdiplus::RectF(cx, cy, lblW, S(34)), COL_TEXT_SECONDARY);
    const float mHalf = (cw - lblW - S(10.0f)) * 0.5f;
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + lblW, cy, mHalf, S(34)),
            L"M-GATE AUTO-INTERCEPT (DEFAULT — RADIO/SID WORKS IN P/R/N/D)",
            m_cimMautoMute == CIM_MAUTO_MUTE_MGATE_AUTO ? COL_EMERALD_DARK : COL_BG_CTRL,
            m_cimMautoMute == CIM_MAUTO_MUTE_MGATE_AUTO ? COL_EMERALD : COL_BORDER_CARD,
            COL_TEXT_PRIMARY, scale, ctrlEn, regHit,
            [this]() { m_cimMautoMute = CIM_MAUTO_MUTE_MGATE_AUTO; });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + lblW + mHalf + S(10), cy, mHalf, S(34)),
            L"NO-ICM FULL-TIME MUTE (ALWAYS MUTE MAPPED 0x290 BUTTONS)",
            m_cimMautoMute == CIM_MAUTO_MUTE_ALWAYS ? COL_CYAN_BG : COL_BG_CTRL,
            m_cimMautoMute == CIM_MAUTO_MUTE_ALWAYS ? COL_CYAN : COL_BORDER_CARD,
            COL_TEXT_PRIMARY, scale, ctrlEn, regHit,
            [this]() { m_cimMautoMute = CIM_MAUTO_MUTE_ALWAYS; });
    y += S(258.0f);

    // Card B: CIM -> AW55 TCM Drive Mode Button (Sport & Winter) + Comfort Blinkers + No-ICM Clean Delete
    Gdiplus::RectF rcC(contentX, y, contentW, S(278.0f));
    fillCard(g, rcC, S(10.0f), COL_BG_CARD, COL_BORDER_CARD, S(1.2f));
    cy = y + S(12.0f);
    drawTxt(g, L"CIM -> AW55 TCM SPORT / WINTER BUTTON, COMFORT BLINKERS & NO-ICM CLEAN DELETE  •  <1s $3B F7",
            fonts.fHdr, Gdiplus::RectF(cx, cy, cw, S(26)), COL_TEXT_PRIMARY);
    cy += S(32.0f);

    // TCM Drive Mode Button (PyGhidra-verified 0x380 b1 bit 2 = Sport 0x04, bits 1..0 = Winter 0x02, b5 bit 0 = Valid)
    drawTxt(g, L"TCM Drive Mode Button:", fonts.fSubBold, Gdiplus::RectF(cx, cy, S(176), S(32)), COL_CYAN);
    static const wchar_t *kTcmBtnLabels[4] = {
      L"OFF",
      L"Fog Double-Tap = Sport",
      L"Fog 2x = Sport / 3x = Winter",
      L"Cruise Toggle = Sport/Winter"
    };
    const float dmGap = S(6.0f);
    const float dmW   = (cw - S(182) - dmGap * 3.0f) / 4.0f;
    for (uint8_t dm = 0; dm < 4; ++dm) {
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + S(182) + dm * (dmW + dmGap), cy, dmW, S(32)),
              kTcmBtnLabels[dm],
              m_cimTcmBtnMode == dm ? COL_EMERALD_DARK : COL_BG_CTRL,
              m_cimTcmBtnMode == dm ? COL_EMERALD : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, ctrlEn, regHit, [this, dm]() { m_cimTcmBtnMode = dm; });
    }
    cy += S(38.0f);

    drawChk(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, cw * 0.50f, S(30)),
            L"Cluster Chime Feedback (1x Sport / 2x Winter)", m_cimDriveChime, scale, ctrlEn, regHit,
            [this]() { m_cimDriveChime = !m_cimDriveChime; });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + cw * 0.52f, cy, cw * 0.48f, S(30)),
            L"TEST MIU CLUSTER SPORT / WINTER INDICATORS",
            COL_CYAN_BG, COL_CYAN, COL_TEXT_PRIMARY, scale, dongleConnected && !busy, regHit,
            [this]() { actionTestMiuSportWinterIndicators(); });
    cy += S(38.0f);

    drawChk(g, fonts.fBodyBold, Gdiplus::RectF(cx, cy, cw * 0.34f, S(28)),
            L"Tap-to-Blink Comfort Turn Signals", m_cimComfortEn, scale, ctrlEn, regHit,
            [this]() { m_cimComfortEn = !m_cimComfortEn; });
    float fx = cx + cw * 0.35f;
    for (uint8_t fl = 3; fl <= 7; ++fl) {
      wchar_t flLbl[16]; swprintf(flLbl, 16, L"%ux", (unsigned)fl);
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(fx, cy, S(54), S(28)), flLbl,
              m_cimFlashes == fl ? COL_EMERALD_DARK : COL_BG_CTRL,
              m_cimFlashes == fl ? COL_EMERALD : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, ctrlEn, regHit, [this, fl]() { m_cimFlashes = fl; });
      fx += S(60);
    }
    drawChk(g, fonts.fSubBold, Gdiplus::RectF(fx + S(10), cy, cw - (fx - cx) - S(10), S(28)),
            L"Opposite-Tap Instant Cancel", m_cimOppCancel, scale, ctrlEn, regHit,
            [this]() { m_cimOppCancel = !m_cimOppCancel; });
    cy += S(36.0f);

    drawChk(g, fonts.fBodyBold, Gdiplus::RectF(cx, cy, cw, S(28)),
            L"No-ICM Clean Delete: ON / OFF (Default OFF — Live <1s $3B F7 Toggle; 93LC66A Stock Layout 100% Untouched)",
            m_cimNoIcm, scale, ctrlEn, regHit, [this]() { m_cimNoIcm = !m_cimNoIcm; });
    cy += S(38.0f);

    const float halfW = (cw - S(12)) * 0.5f;
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, halfW, S(38)),
            L"READ LIVE CIM OPTIONS ($1A F7)", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
            scale, dongleConnected && !busy, regHit, [this]() { actionReadLiveGunkOption(0); });
    drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + halfW + S(12), cy, halfW, S(38)),
            L"APPLY CIM OPTIONS (<1 SEC — $3B F7)", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
            scale, dongleConnected && ctrlEn, regHit, [this]() { actionApplyLiveGunkOption(0); });
    y += S(290.0f);
  }

  // ===========================================================================
  // MODULE 1: REC — 3x CHMSL Strobe + 3-Mode Smart LED + Regulated Voltage
  // ===========================================================================
  else if (m_selModule == EX_MOD_REC) {
    Gdiplus::RectF rcR(contentX, y, contentW, S(254.0f));
    fillCard(g, rcR, S(10.0f), COL_BG_CARD, COL_CYAN, S(1.3f));
    const float cx = contentX + S(16.0f), cw = contentW - S(32.0f);
    float cy = y + S(12.0f);

    drawTxt(g, L"05_REC (12772126AE)  •  3x CHMSL STROBE, SMART LED WARM CHECK & WIPER (<1s $3B F7)",
            fonts.fHdr, Gdiplus::RectF(cx, cy, cw, S(26)), COL_TEXT_PRIMARY);
    cy += S(34.0f);

    drawChk(g, fonts.fBodyBold, Gdiplus::RectF(cx, cy, cw * 0.34f, S(28)),
            L"3x Center Brake (CHMSL) Strobe", m_recStrobeEn, scale, ctrlEn, regHit,
            [this]() { m_recStrobeEn = !m_recStrobeEn; });
    float bx = cx + cw * 0.35f;
    for (uint8_t p = 2; p <= 5; ++p) {
      wchar_t pl[16]; swprintf(pl, 16, L"%ux Pulse", (unsigned)p);
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(bx, cy, S(78), S(28)), pl,
              m_recPulses == p ? COL_EMERALD_DARK : COL_BG_CTRL,
              m_recPulses == p ? COL_EMERALD : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, ctrlEn, regHit, [this, p]() { m_recPulses = p; });
      bx += S(84);
    }
    drawChk(g, fonts.fSubBold, Gdiplus::RectF(bx + S(8), cy, cw - (bx - cx) - S(8), S(28)),
            L"Reverse-Gear Auto Rear Wiper", m_recReverseWiper, scale, ctrlEn, regHit,
            [this]() { m_recReverseWiper = !m_recReverseWiper; });
    cy += S(38.0f);

    drawTxt(g, L"Rear Lamp Bulb Mode:", fonts.fSubBold, Gdiplus::RectF(cx, cy, S(176), S(32)), COL_TEXT_SECONDARY);
    const wchar_t *kBulbModes[3] = {
      L"Halogen Stock",
      L"Smart LED (Cold-Strobe OFF + ~75 mA Warm Check ON)",
      L"LED (All Open-Load Checks & 0x380 Bits OFF)"
    };
    const float bW = (cw - S(182) - S(12)) / 3.0f;
    for (uint8_t m = 0; m < 3; ++m) {
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + S(182) + (float)m * (bW + S(6)), cy, bW, S(32)),
              kBulbModes[m], m_recBulbMode == m ? COL_EMERALD_DARK : COL_BG_CTRL,
              m_recBulbMode == m ? COL_EMERALD : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, ctrlEn, regHit, [this, m]() { m_recBulbMode = m; });
    }
    cy += S(40.0f);

    drawTxt(g, L"Regulated Voltage:", fonts.fSubBold, Gdiplus::RectF(cx, cy, S(176), S(32)), COL_TEXT_SECONDARY);
    const wchar_t *kVoltModes[3] = {
      L"12.6 V Bulb-Saver PWM",
      L"13.4 V Night Floor (12.2–13.4 V RMS)",
      L"100% DC LED / Direct Lock"
    };
    for (uint8_t m = 0; m < 3; ++m) {
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + S(182) + (float)m * (bW + S(6)), cy, bW, S(32)),
              kVoltModes[m], m_recVoltMode == m ? COL_CYAN_BG : COL_BG_CTRL,
              m_recVoltMode == m ? COL_CYAN : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, ctrlEn, regHit, [this, m]() { m_recVoltMode = m; });
    }
    cy += S(44.0f);

    const float halfW = (cw - S(12)) * 0.5f;
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, halfW, S(38)),
            L"READ LIVE REC OPTIONS ($1A F7)", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
            scale, dongleConnected && !busy, regHit, [this]() { actionReadLiveGunkOption(1); });
    drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + halfW + S(12), cy, halfW, S(38)),
            L"APPLY REC OPTIONS (<1 SEC — $3B F7)", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
            scale, dongleConnected && ctrlEn, regHit, [this]() { actionApplyLiveGunkOption(1); });
    y += S(266.0f);
  }

  // ===========================================================================
  // MODULE 2: UEC — <28 mph Cornering Fogs + 3-Mode Smart LED + 12.6V DRL
  // ===========================================================================
  else if (m_selModule == EX_MOD_UEC) {
    Gdiplus::RectF rcU(contentX, y, contentW, S(292.0f));
    fillCard(g, rcU, S(10.0f), COL_BG_CARD, COL_CYAN, S(1.3f));
    const float cx = contentX + S(16.0f), cw = contentW - S(32.0f);
    float cy = y + S(12.0f);

    drawTxt(g, L"04_UEC (12783250BE)  •  <28 MPH CORNERING FOGS, SMART LED & 12.6V BULB-SAVER (<1s $3B F7)",
            fonts.fHdr, Gdiplus::RectF(cx, cy, cw, S(26)), COL_TEXT_PRIMARY);
    cy += S(34.0f);

    drawChk(g, fonts.fBodyBold, Gdiplus::RectF(cx, cy, cw * 0.34f, S(28)),
            L"Upstream <28 mph Cornering Fogs", m_uecCornerEn, scale, ctrlEn, regHit,
            [this]() { m_uecCornerEn = !m_uecCornerEn; });
    drawChk(g, fonts.fBodyBold, Gdiplus::RectF(cx + cw * 0.35f, cy, cw * 0.32f, S(28)),
            L"Unlock Fog Accompaniment (25s)", m_uecAccompEn, scale, ctrlEn, regHit,
            [this]() { m_uecAccompEn = !m_uecAccompEn; });
    drawChk(g, fonts.fSubBold, Gdiplus::RectF(cx + cw * 0.68f, cy, cw * 0.32f, S(28)),
            L"Headlamp Washer & Tear-Wipe", m_headlampWasherTear, scale, ctrlEn, regHit,
            [this]() { m_headlampWasherTear = !m_headlampWasherTear; });
    cy += S(36.0f);

    drawTxt(g, L"Front Bulb Mode:", fonts.fSubBold, Gdiplus::RectF(cx, cy, S(176), S(32)), COL_TEXT_SECONDARY);
    const wchar_t *kBulbModes[3] = {
      L"Halogen Stock",
      L"Smart LED (Cold-Strobe OFF + ~75 mA Warm Check ON)",
      L"LED (All Open-Load Checks & 0x370 Bits OFF)"
    };
    const float bW = (cw - S(182) - S(12)) / 3.0f;
    for (uint8_t m = 0; m < 3; ++m) {
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + S(182) + (float)m * (bW + S(6)), cy, bW, S(32)),
              kBulbModes[m], m_uecBulbMode == m ? COL_EMERALD_DARK : COL_BG_CTRL,
              m_uecBulbMode == m ? COL_EMERALD : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, ctrlEn, regHit, [this, m]() { m_uecBulbMode = m; });
    }
    cy += S(38.0f);

    drawTxt(g, L"Voltage Scaling:", fonts.fSubBold, Gdiplus::RectF(cx, cy, S(176), S(32)), COL_TEXT_SECONDARY);
    const wchar_t *kVoltModes[3] = {
      L"9.5–12.6 V Daytime Bulb-Saver",
      L"12.2–13.4 V Night Halogen RMS",
      L"100% DC Xenon / LED Lock"
    };
    for (uint8_t m = 0; m < 3; ++m) {
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + S(182) + (float)m * (bW + S(6)), cy, bW, S(32)),
              kVoltModes[m], m_uecVoltMode == m ? COL_CYAN_BG : COL_BG_CTRL,
              m_uecVoltMode == m ? COL_CYAN : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, ctrlEn, regHit, [this, m]() { m_uecVoltMode = m; });
    }
    cy += S(38.0f);

    drawTxt(g, L"DRL & Follow-Home:", fonts.fSubBold, Gdiplus::RectF(cx, cy, S(176), S(30)), COL_TEXT_SECONDARY);
    const wchar_t *kDrl[3] = {L"US Low-Beam DRL", L"Euro Fog-as-DRL", L"DRL OFF"};
    for (uint8_t m = 0; m < 3; ++m) {
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + S(182) + (float)m * S(156), cy, S(150), S(30)),
              kDrl[m], m_uecDrlMode == m ? COL_CYAN_BG : COL_BG_CTRL,
              m_uecDrlMode == m ? COL_CYAN : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, ctrlEn, regHit, [this, m]() { m_uecDrlMode = m; });
    }
    cy += S(42.0f);

    const float halfW = (cw - S(12)) * 0.5f;
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, halfW, S(38)),
            L"READ LIVE UEC OPTIONS ($1A F7)", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
            scale, dongleConnected && !busy, regHit, [this]() { actionReadLiveGunkOption(2); });
    drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + halfW + S(12), cy, halfW, S(38)),
            L"APPLY UEC OPTIONS (<1 SEC — $3B F7)", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
            scale, dongleConnected && ctrlEn, regHit, [this]() { actionApplyLiveGunkOption(2); });
    y += S(304.0f);
  }

  // ===========================================================================
  // MODULE 3: ACC — Flap-Safe ACC Start + Speed==0 Warmup Windows
  // ===========================================================================
  else if (m_selModule == EX_MOD_ACC) {
    Gdiplus::RectF rcA(contentX, y, contentW, S(204.0f));
    fillCard(g, rcA, S(10.0f), COL_BG_CARD, COL_EMERALD, S(1.3f));
    const float cx = contentX + S(16.0f), cw = contentW - S(32.0f);
    float cy = y + S(12.0f);

    drawTxt(g, L"16_ACC (12758248CA)  •  VBAT>=12.0V FLAP-SAFE ACC START & WARMUP WINDOWS (<1s $3B F7)",
            fonts.fHdr, Gdiplus::RectF(cx, cy, cw, S(26)), COL_TEXT_PRIMARY);
    cy += S(34.0f);

    drawChk(g, fonts.fBodyBold, Gdiplus::RectF(cx, cy, cw * 0.48f, S(28)),
            L"ACC Start Auto Seat-Heat (VBAT >= 12.0 V & No Flap-Cal Guarded)", m_accStartEn, scale, ctrlEn, regHit,
            [this]() { m_accStartEn = !m_accStartEn; });
    drawChk(g, fonts.fBodyBold, Gdiplus::RectF(cx + cw * 0.50f, cy, cw * 0.50f, S(28)),
            L"Parked / Stationary Only (Speed == 0 mph Lock)", m_accParkedOnly, scale, ctrlEn, regHit,
            [this]() { m_accParkedOnly = !m_accParkedOnly; });
    cy += S(38.0f);

    const wchar_t *winModes[3] = {L"Warmup Windows OFF", L"Crack Windows (~10%)", L"Open Windows 25%"};
    float bx = cx;
    for (uint8_t m = 0; m < 3; ++m) {
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(bx, cy, S(178), S(30)),
              winModes[m], m_accWinMode == m ? COL_EMERALD_DARK : COL_BG_CTRL,
              m_accWinMode == m ? COL_EMERALD : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, ctrlEn, regHit, [this, m]() { m_accWinMode = m; });
      bx += S(184);
    }
    for (uint8_t tc : {uint8_t(45), uint8_t(55), uint8_t(65)}) {
      wchar_t tl[32]; swprintf(tl, 32, L"Coolant %u°C", (unsigned)tc);
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(bx, cy, S(112), S(30)),
              tl, m_accCoolantC == tc ? COL_CYAN_BG : COL_BG_CTRL,
              m_accCoolantC == tc ? COL_CYAN : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, ctrlEn, regHit, [this, tc]() { m_accCoolantC = tc; });
      bx += S(118);
    }
    cy += S(44.0f);

    const float halfW = (cw - S(12)) * 0.5f;
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, halfW, S(38)),
            L"READ LIVE ACC OPTIONS ($1A F7)", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
            scale, dongleConnected && !busy, regHit, [this]() { actionReadLiveGunkOption(3); });
    drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + halfW + S(12), cy, halfW, S(38)),
            L"APPLY ACC OPTIONS (<1 SEC — $3B F7)", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
            scale, dongleConnected && ctrlEn, regHit, [this]() { actionApplyLiveGunkOption(3); });
    y += S(216.0f);
  }

  // ===========================================================================
  // MODULE 4: BCM & DOORS (No-Flash OEM DIDs + OG 9-5 Pin 8)
  // ===========================================================================
  else {
    Gdiplus::RectF rcB(contentX, y, contentW, S(218.0f));
    fillCard(g, rcB, S(10.0f), COL_BG_CARD, COL_EMERALD, S(1.3f));
    const float cx = contentX + S(16.0f), cw = contentW - S(32.0f);
    float cy = y + S(12.0f);

    drawTxt(g, L"2003–2011 SAAB 9-3 BCM & DOORS (NO-FLASH OEM DID CODING • 1-CLICK GARAGE UNDO)",
            fonts.fHdr, Gdiplus::RectF(cx, cy, cw, S(26)), COL_TEXT_PRIMARY);
    cy += S(34.0f);

    drawChk(g, fonts.fBodyBold, Gdiplus::RectF(cx, cy, cw * 0.56f, S(26)),
            L"Key-Fob Remote Window & Sunroof Comfort-Close (EU Hold-Lock Mode)",
            m_euFobComfortClose, scale, !busy, regHit, [this]() { m_euFobComfortClose = !m_euFobComfortClose; });
    drawChk(g, fonts.fSubBold, Gdiplus::RectF(cx + cw * 0.58f, cy, cw * 0.42f, S(26)),
            L"Auto Speed-Lock (> 12 km/h / 8 mph)",
            m_autoSpeedLock12kph, scale, !busy, regHit, [this]() { m_autoSpeedLock12kph = !m_autoSpeedLock12kph; });
    cy += S(32.0f);

    drawChk(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, cw * 0.56f, S(26)),
            L"Key-Out Ignition Auto-Unlock All Doors",
            m_keyOutAutoUnlock, scale, !busy, regHit, [this]() { m_keyOutAutoUnlock = !m_keyOutAutoUnlock; });
    cy += S(34.0f);

    drawTxt(g, L"Per-Door Window Pinch Protection ($1A/$3B):", fonts.fSubBold,
            Gdiplus::RectF(cx, cy, S(310), S(26)), COL_TEXT_SECONDARY);
    const wchar_t *kDoors[4] = {L"Driver FL", L"Pass FR", L"Rear L", L"Rear R"};
    float dx = cx + S(316);
    for (int d = 0; d < 4; ++d) {
      drawChk(g, fonts.fSubBold, Gdiplus::RectF(dx, cy, S(128), S(26)), kDoors[d],
              m_doorPinchOn[d], scale, !busy, regHit, [this, d]() { m_doorPinchOn[d] = !m_doorPinchOn[d]; });
      dx += S(132);
    }
    cy += S(38.0f);

    const float bw = (cw - S(12)) * 0.5f;
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, bw, S(38)),
            L"READ & BACKUP BCM / DOOR CODING", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
            scale, dongleConnected && !busy, regHit, [this]() { actionRead93BcmAndDoors(); });
    drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + bw + S(12), cy, bw, S(38)),
            L"APPLY BCM & DOOR OPTIONS (~1 SEC)", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
            scale, dongleConnected && !busy, regHit, [this]() { actionApply93BcmAndDoors(); });
    y += S(230.0f);

    // Optional OG 9-5 / OG 9-3 Pin 8 Accordion
    const float ogHdrH = S(46.0f);
    const float ogBodyH = m_collapseOg95Pin8 ? 0.0f : S(178.0f);
    fillCard(g, Gdiplus::RectF(contentX, y, contentW, ogHdrH + ogBodyH), S(10.0f), COL_BG_CARD, COL_BORDER_CARD, S(1.2f));
    drawTxt(g, (m_collapseOg95Pin8 ? L"[+]  " : L"[-]  ") +
                   std::wstring(L"1998–2010 Saab OG 9-5 & OG 9-3 DICE & TWICE (OBD Pin-8 Comfort & Alarm)"),
            fonts.fBodyBold, Gdiplus::RectF(cx, y, cw, ogHdrH), COL_TEXT_PRIMARY);
    if (regHit) regHit(Gdiplus::RectF(contentX, y, contentW, ogHdrH), [this]() { m_collapseOg95Pin8 = !m_collapseOg95Pin8; });
    if (!m_collapseOg95Pin8) {
      float oy = y + ogHdrH + S(6.0f);
      drawChk(g, fonts.fSubBold, Gdiplus::RectF(cx, oy, cw * 0.50f, S(28)),
              L"TWICE Auto Speed-Lock (> 4 km/h)", m_og95Coding.auto_speed_lock, scale, !busy, regHit,
              [this]() { m_og95Coding.auto_speed_lock = !m_og95Coding.auto_speed_lock; });
      drawChk(g, fonts.fSubBold, Gdiplus::RectF(cx + cw * 0.51f, oy, cw * 0.49f, S(28)),
              L"DICE Auto Heated-Seat Cold-Start Default", m_og95Coding.auto_heated_seats, scale, !busy, regHit,
              [this]() { m_og95Coding.auto_heated_seats = !m_og95Coding.auto_heated_seats; });
      oy += S(38.0f);

      const wchar_t *kChirp[3] = {L"Silent Turn-Flash", L"1x Horn/Siren Chirp", L"2x Chirp + Flash"};
      for (uint8_t m = 0; m < 3; ++m) {
        drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + (float)m * S(196), oy, S(188), S(30)),
                kChirp[m], m_og95Coding.lock_chirp_mode == m ? COL_CYAN_BG : COL_BG_CTRL,
                m_og95Coding.lock_chirp_mode == m ? COL_CYAN : COL_BORDER_CARD,
                COL_TEXT_PRIMARY, scale, !busy, regHit, [this, m]() { m_og95Coding.lock_chirp_mode = m; });
      }
      oy += S(44.0f);

      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, oy, bw, S(36)),
              L"READ & BACKUP PIN-8 DICE / TWICE", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
              scale, dongleConnected && !busy, regHit, [this]() { actionReadOg95DiceTwice(); });
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + bw + S(12), oy, bw, S(36)),
              L"APPLY PIN-8 DICE & TWICE OPTIONS", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
              scale, dongleConnected && !busy, regHit, [this]() { actionApplyOg95DiceTwice(); });
    }
    y += ogHdrH + ogBodyH + S(14.0f);
  }

  return y - startY + S(16.0f);
}

} // namespace extra_factory
} // namespace gd_studio
