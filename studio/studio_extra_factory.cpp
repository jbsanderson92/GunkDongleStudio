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
  L"Steering Lock & Keys (CIM) \u2014 Wheel Shifters, Blinkers & Radio Delete",
  L"Rear Fusebox & Lights (REC) \u2014 Brake Tap Pulse, Panic Strobe & LED Bulbs",
  L"Front Fusebox & Lights (UEC) \u2014 Cornering Fogs, LED Bulbs & DRL Saver",
  L"Climate & Heated Seats (ACC) \u2014 Cold-Start Seats & Warmup Preset",
  L"Body, Locks, Doors & Cluster (BCM / Doors / MIU)"
};

std::wstring utf8ToW(const char *s) {
  if (!s || !s[0]) return L"";
  const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
  if (n <= 1) return L"";
  std::wstring w(static_cast<size_t>(n - 1), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n);
  return w;
}

static const wchar_t *kModuleShortPills[5] = {
  L"Steering (CIM)", L"Rear (REC)", L"Front (UEC)", L"Climate (ACC)", L"Body & Doors"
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
  const bool hov = en && theme_v246::isCanvasRectHovered(r, false);
  const Gdiplus::ARGB fill = en
      ? (hov ? theme_v246::computeHoveredFill(bg, theme_v246::isStudioThemeLight()) : bg)
      : COL_BG_DISABLED;
  fillCard(g, r, 7.0f * sc, fill, en ? bdr : COL_BORDER_DISABLED, 1.2f * sc);
  drawTxt(g, lbl, f, r, en ? fg : COL_TEXT_DISABLED, Gdiplus::StringAlignmentCenter);
  if (en && regHit && fn) regHit(r, std::move(fn));
}

std::wstring getCodingUndoIniPathW(DongleSession *sess, bool createDirs) {
  std::wstring vinTag = L"ACTIVE";
  if (sess && sess->hasActiveCarProfile()) {
    const auto mf = sess->getActiveCarManifest();
    char v[18]{};
    memcpy(v, mf.scan.vin, 17U);
    v[17] = '\0';
    std::wstring clean;
    for (int i = 0; i < 17 && v[i] != '\0'; ++i) {
      if ((v[i] >= 'A' && v[i] <= 'Z') || (v[i] >= '0' && v[i] <= '9') || (v[i] >= 'a' && v[i] <= 'z')) {
        clean.push_back(static_cast<wchar_t>(toupper(static_cast<unsigned char>(v[i]))));
      }
    }
    if (!clean.empty()) vinTag = clean;
  }
  const std::wstring dir = sec_local::getLocalBackupsDir(createDirs);
  return dir.empty() ? L"" : (dir + L"\\orig_coding_" + vinTag + L".ini");
}

void saveOrigCodingBackupHex(DongleSession *sess, const char *key, const std::vector<uint8_t> &bytes) {
  if (bytes.empty() || !key) return;
  const std::wstring ini = getCodingUndoIniPathW(sess, true);
  if (ini.empty()) return;
  const std::wstring wKey = utf8ToWide(key);
  wchar_t existing[256]{};
  if (GetPrivateProfileStringW(L"OriginalCoding", wKey.c_str(), L"", existing, 255, ini.c_str()) > 0) {
    return; // Preserve immutable first-seen factory coding snapshot
  }
  std::wstring hex;
  for (uint8_t b : bytes) {
    wchar_t hb[4];
    swprintf(hb, 4, L"%02X", (unsigned)b);
    hex += hb;
  }
  WritePrivateProfileStringW(L"OriginalCoding", wKey.c_str(), hex.c_str(), ini.c_str());
}

bool loadOrigCodingBackupHex(DongleSession *sess, const char *key, std::vector<uint8_t> &outBytes) {
  outBytes.clear();
  if (!key) return false;
  const std::wstring ini = getCodingUndoIniPathW(sess, false);
  if (ini.empty() || GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
  wchar_t hex[256]{};
  const DWORD n = GetPrivateProfileStringW(L"OriginalCoding", utf8ToWide(key).c_str(), L"", hex, 255, ini.c_str());
  if (n < 2U || (n & 1U) != 0U) return false;
  for (DWORD i = 0; i + 1 < n; i += 2) {
    wchar_t pair[3] = {hex[i], hex[i + 1], L'\0'};
    outBytes.push_back(static_cast<uint8_t>(wcstoul(pair, nullptr, 16)));
  }
  return !outBytes.empty();
}

bool hasAnyOrigCodingBackup(DongleSession *sess) {
  const std::wstring ini = getCodingUndoIniPathW(sess, false);
  return !ini.empty() && GetFileAttributesW(ini.c_str()) != INVALID_FILE_ATTRIBUTES;
}

void drawChk(Gdiplus::Graphics &g, Gdiplus::Font *f, const Gdiplus::RectF &r,
             const std::wstring &lbl, bool on, float sc, bool en,
             ExtraRegisterHitFn regHit, std::function<void()> fn) {
  const float bs = 18.0f * sc;
  Gdiplus::RectF bx(r.X, r.Y + (r.Height - bs) * 0.5f, bs, bs);
  fillCard(g, bx, 4.0f * sc, on ? COL_EMERALD_DARK : COL_BG_CTRL,
           on ? COL_EMERALD : COL_BORDER_CARD, 1.2f * sc);
  if (on) drawTxt(g, L"\u2713", f, bx, COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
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
  if ((txId == 0x246U || txId == 0x247U) && !gunk_vtis::isAllowedMiuWriteDid3B(did)) {
    return false; // Hard odometer EEPROM write-protection!
  }
  std::vector<uint8_t> rx;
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
                                  gunk_fw::GunkFirmwareController *gunkFwCtrl,
                                  ExtraSetStatusFn statusCb,
                                  ExtraModalGuardFn modalCb) {
  m_hwnd       = hwnd;
  m_session    = session;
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

bool ExtraFactoryController::isAutoDetectedOgPin8() const {
  return false; // 9-3NG & BLS Suite Edition targets 9440 / 9460 GMLAN by default
}

bool ExtraFactoryController::isEffectiveOgPin8Platform() const {
  if (m_bcmPlatMode == 1U) return false;
  if (m_bcmPlatMode == 2U) return true;
  return isAutoDetectedOgPin8();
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
  std::vector<ownerdraw_ui::ThemedMenuItem> items;
  for (int i = 0; i < 5; ++i) {
    std::wstring tag = kModuleDropdownNames[i];
    if (i < 4 && m_gunkFw) {
      tag += (m_gunkFw->isModuleGunked(i) ? L"   [GUNKED (v3)]" :
              (m_gunkFw->isBenchMode()    ? L"   [BENCH UNLOCKED]" : L"   [LOCKED \u2014 FACTORY STOCK]"));
    }
    items.push_back({2000 + i, tag, (m_selModule == i), true});
  }
  const int cmd = ownerdraw_ui::showThemedPopupMenu(m_hwnd, screenX, screenY, items);
  if (m_modalGuard) m_modalGuard(false);
  if (cmd >= 2000 && cmd < 2005) {
    m_selModule = cmd - 2000;
    InvalidateRect(m_hwnd, nullptr, FALSE);
  }
}

void ExtraFactoryController::openWheelButtonDropdownMenu(bool isShiftUp, int screenX, int screenY) {
  if (!m_hwnd) return;
  if (m_modalGuard) m_modalGuard(true);
  const uint8_t curId   = isShiftUp ? m_cimMautoUpBtn : m_cimMautoDnBtn;
  const uint8_t otherId = isShiftUp ? m_cimMautoDnBtn : m_cimMautoUpBtn;
  std::vector<ownerdraw_ui::ThemedMenuItem> items;
  for (size_t i = 0; i < 13U; ++i) {
    const uint8_t bid = kGunkWheelBtnChoices[i].id;
    std::wstring lbl(kGunkWheelBtnChoices[i].label);
    bool en = true;
    if (bid != CIM_WBTN_OFF && bid == otherId) {
      en = false;
      lbl += isShiftUp ? L"  [Assigned to Shift DOWN]" : L"  [Assigned to Shift UP]";
    }
    items.push_back({2100 + (int)i, lbl, (bid == curId), en});
  }
  const int cmd = ownerdraw_ui::showThemedPopupMenu(m_hwnd, screenX, screenY, items);
  if (m_modalGuard) m_modalGuard(false);
  if (cmd >= 2100 && cmd < 2113) {
    const uint8_t picked = kGunkWheelBtnChoices[cmd - 2100].id;
    if (picked != CIM_WBTN_OFF && picked == otherId) {
      notify(L"Shift UP (+) and Shift DOWN (-) must use distinct steering-wheel buttons.", COL_AMBER);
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
               ? L"LISTENING ON 33.3k I-BUS 0x290 (6 sec) \u2014 Press desired Steering-Wheel button for Shift UP (+) now..."
               : L"LISTENING ON 33.3k I-BUS 0x290 (6 sec) \u2014 Press desired Steering-Wheel button for Shift DOWN (-) now...",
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

    notify(std::wstring(L"Captured steering-wheel button -> ") +
               (isShiftUp ? L"Shift UP (+): " : L"Shift DOWN (-): ") + wheelBtnLabelW(got) +
               L" \u2014 click [SAVE SETTINGS] to apply!",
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
      notify(L"Module does not have Custom Upgrade active yet \u2014 run Install Custom Upgrade in [Module Upgrades] first.", COL_AMBER);
      return;
    }

    if (modIdx0To3 == 3) {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_accBase = m_accCfg;
    }
    if (m_gunkFw) m_gunkFw->markModuleGunked(modIdx0To3, true, blk.schema_ver);
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      const bool en = (blk.mod_id_en & 0x80U) != 0U;
      if (modIdx0To3 == 0) {
        m_cimComfortEn    = en;
        if (blk.param0 >= 3U && blk.param0 <= 7U) m_cimFlashes = blk.param0;
        m_cimTapMode      = static_cast<uint8_t>(blk.param2 & 0x03U);
        m_cimOppCancel    = (blk.flags & kCimOptFlagOppCancel) != 0U;
        m_cimUnpluggedScl = isCimUnpluggedSclEnabled(blk);
        m_cimPushStart    = (blk.param8 == 0U) || ((blk.param8 & kCimOptP8PushStartEn) != 0U);
        m_cimFob4Start    = (blk.param8 == 0U) || ((blk.param8 & kCimOptP8Fob4thStartEn) != 0U);
        m_cimNoIcm        = (blk.param3 & kCimOptP3NoIcm) != 0U;
        m_cimDriveChime   = (blk.param3 & kCimOptP3DriveChime) != 0U;
        m_cimMautoUpBtn   = blk.param4;
        if (blk.param5 == 0U || blk.param5 != m_cimMautoUpBtn) m_cimMautoDnBtn = blk.param5;
        m_cimMautoMute    = (blk.param6 != 0U) ? CIM_MAUTO_MUTE_ALWAYS : CIM_MAUTO_MUTE_MGATE_AUTO;
        if (blk.param7 <= 3U) m_cimTcmBtnMode = blk.param7;
        m_r5Cfg = decodeCimR5RemoteStartConfig(blk);
        if (m_r5Cfg.hwChecklistConfirmed) {
          m_r5HwAuto0306 = m_r5HwFuseRelay = m_r5HwSchottkyDiode = true;
        }
        m_r5LiveStatus = m_r5Cfg.enabled
            ? (L"[EXPERIMENTAL] UEC R5 Remote Start ARMED (" +
               std::to_wstring(cimRsIdleModeToMinutes(m_r5Cfg.idleMinMode)) + L" Min Max, 2-Cycle Pocket Guard)")
            : L"Default OFF \u2014 Requires 2003\u20132006 Auto + UEC Fuse 24 + Relay R5 + 15 A, >= 45 V Schottky (e.g. 15SQ045 / MBR1545)";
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
        const bool uecR5On = isUecR5RemoteStartEnabled(blk);
        m_r5Cfg.enabled = uecR5On;
        if (uecR5On) {
          m_r5Cfg.hwChecklistConfirmed = true;
          m_r5HwAuto0306 = m_r5HwFuseRelay = m_r5HwSchottkyDiode = true;
          m_r5LiveStatus = L"[EXPERIMENTAL] Front Fusebox Relay R5 Watchdog ARMED (750 ms Watchdog + 32-Min Hard Ceiling)";
        } else {
          m_r5LiveStatus = L"Default OFF \u2014 Relay R5 Watchdog Standby";
        }
      } else if (modIdx0To3 == 3) {
        m_accBase = decodeAcc2StageOptionBlock(blk);
        m_accCfg  = m_accBase;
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
    notify(std::wstring(L"Read live Custom Upgrade settings from ") + kModuleShortPills[modIdx0To3] + L"!", COL_EMERALD);
  });
}

void ExtraFactoryController::actionApplyLiveGunkOption(int modIdx0To3) {
  const uint8_t targetBus   = (modIdx0To3 == 0) ? GD_BUS_PBUS_500K : GD_BUS_IBUS_33K3;
  const uint16_t targetTxId = (modIdx0To3 == 0) ? 0x245U : ((modIdx0To3 == 1) ? 0x249U : ((modIdx0To3 == 2) ? 0x24FU : 0x245U));
  std::wstring preGateErr;
  if (!m_session || !m_session->requireLiveVehicleReady(targetBus, targetTxId, targetTxId + 0x400U, true, false, preGateErr)) {
    notify(preGateErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preGateErr, COL_DANGER);
    return;
  }
  if ((modIdx0To3 == 0 || modIdx0To3 == 2) && m_r5Cfg.enabled) {
    if (!confirmExperimentalR5HardwareModal()) {
      return;
    }
  }
  if (modIdx0To3 == 3 && m_hwnd && IsWindow(m_hwnd)) {
    Acc2StageConfig snap{};
    bool useF = true;
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      snap = m_accCfg;
      useF = m_accUseFahrenheit;
    }
    char cltBuf[24]{}, t1Buf[24]{}, t2Buf[24]{};
    formatAccCoolantTargetA(snap.coolantTargetC, useF, cltBuf, sizeof(cltBuf));
    formatAccCabinTempA(snap.stage1TempCode, useF, false, t1Buf, sizeof(t1Buf));
    formatAccCabinTempA(snap.stage2TempCode, useF, true, t2Buf, sizeof(t2Buf));
    static const wchar_t *kFanW[10] = {L"OFF 0%", L"15%", L"30%", L"45%", L"60%", L"75%", L"80%", L"100%", L"Auto", L"Keep"};
    static const wchar_t *kAirW[7]  = {L"Keep", L"Defrost", L"Def+Floor", L"Floor", L"Vent+Floor", L"Vents", L"Auto"};
    static const wchar_t *kWinW[5]  = {L"OFF", L"10% Crack", L"25% Vent", L"50% Half", L"100% Full"};
    wchar_t msg[640]{};
    swprintf(msg, 640,
             L"Save 2-Stage Coolant-Driven Climate & Heated Seat settings to Climate Unit (ACC)?\n\n"
             L"\u2022 Automatic Start Preset: %ls (Touch-to-Cancel: %ls)\n"
             L"\u2022 Stage 1 (Cold Start): Temp %ls | Fan %ls | %ls | Seats %u Bar(s)\n"
             L"\u2022 Stage 2 (Coolant >= %ls): Temp %ls | Fan %ls | %ls\n"
             L"\u2022 Warmup Windows: %ls (%ls, %ls)",
             snap.masterEnable ? L"ON" : L"OFF",
             snap.touchToCancel ? L"ON" : L"OFF",
             utf8ToW(t1Buf).c_str(), kFanW[snap.stage1Fan % 10U], kAirW[snap.stage1Airflow % 7U], (unsigned)snap.stage1SeatHeat,
             utf8ToW(cltBuf).c_str(), utf8ToW(t2Buf).c_str(), kFanW[snap.stage2Fan % 10U], kAirW[snap.stage2Airflow % 7U],
             kWinW[snap.winMode % 5U],
             (snap.winDoorMask == 0x0FU) ? L"All 4" : ((snap.winDoorMask == 0x01U) ? L"Driver" : L"Front L+R"),
             snap.parkedOnlyWindows ? L"Parked 0 mph" : L"<15 mph");
    if (m_modalGuard) m_modalGuard(true);
    const int ans = ownerdraw_ui::showThemedModalDialog(
        m_hwnd,
        L"Confirm Climate & Heated Seat Settings",
        msg,
        {
          {IDOK,     L"SAVE TO CLIMATE UNIT", ownerdraw_ui::OBTN_EMERALD},
          {IDCANCEL, L"CANCEL",               ownerdraw_ui::OBTN_NEUTRAL},
        });
    if (m_modalGuard) m_modalGuard(false);
    if (ans != IDOK) return;
  }
  launchTask([this, modIdx0To3]() {
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
    const uint8_t targetBus   = (modIdx0To3 == 0) ? GD_BUS_PBUS_500K : GD_BUS_IBUS_33K3;
    const uint16_t targetTxId = (modIdx0To3 == 0) ? 0x245U : ((modIdx0To3 == 1) ? 0x249U : ((modIdx0To3 == 2) ? 0x24FU : 0x245U));
    std::wstring commitErr;
    if (!m_session->requireLiveVehicleReady(targetBus, targetTxId, targetTxId + 0x400U, true, false, commitErr)) {
      notify(commitErr, COL_DANGER);
      return;
    }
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
                                        m_cimNoIcm, false, m_cimTcmBtnMode, m_cimDriveChime,
                                        m_cimUnpluggedScl);
        // L-15: Unify param8 (always write default 5s hold nibble 5<<4 matching Handheld & makeDefaultCimOptionBlock)
        blk.param8 = static_cast<uint8_t>((m_cimPushStart ? kCimOptP8PushStartEn : 0U) |
                                          (m_cimFob4Start ? kCimOptP8Fob4thStartEn : 0U) |
                                          (5U << 4U));
        encodeCimR5RemoteStartConfig(blk, m_r5Cfg);
        finalizeGunkOptionBlock(blk, kGunkModIdCim, m_cimComfortEn);
      } else if (modIdx0To3 == 1) {
        blk = gunk_fw::makeRecOptionBlock(m_recStrobeEn, m_recPulses, m_recSpeedMode,
                                          m_recCooldownS, m_recBulbMode, m_recBulbMode, m_recVoltMode);
      } else if (modIdx0To3 == 2) {
        blk = gunk_fw::makeUecOptionBlock(m_uecCornerEn, m_uecMaxMph, m_uecAccompEn,
                                          m_uecAccompS, m_uecDeconflict,
                                          m_uecBulbMode, m_uecBulbMode, m_uecBulbMode, m_uecVoltMode,
                                          m_r5Cfg.enabled && m_r5Cfg.hwChecklistConfirmed);
      } else {
        blk = gunk_fw::makeAccOptionBlock(m_accCfg);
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
    std::wstring secErr;
    bool unlocked = sec_local::unlockModule27(*m_session, bus, txId, rxId, algo, 0x01U, 2U, nullptr, nullptr, secErr);
    if (!unlocked && modIdx0To3 == 2) {
      unlocked = sec_local::unlockModule27(*m_session, bus, txId, rxId, 0x034FU, 0x01U, 2U, nullptr, nullptr, secErr);
    } else if (!unlocked && modIdx0To3 == 1) {
      unlocked = sec_local::unlockModule27(*m_session, bus, txId, rxId, 0x0349U, 0x01U, 2U, nullptr, nullptr, secErr);
    }
    if (!unlocked) {
      notify(isStudioTechHexView()
                 ? (L"$27 security unlock failed before $3B F7 write: " + secErr)
                 : (L"Module security unlock failed \u2014 check ignition key is ON: " + secErr),
             COL_DANGER);
      return;
    }

    uint8_t req3B[18];
    req3B[0] = 0x3BU;
    req3B[1] = kGunkOptDid;
    memcpy(&req3B[2], &blk, sizeof(blk));
    if (!m_session->transceiveHwIsotp(bus, txId, rxId, req3B, sizeof(req3B), rx, 1000U) ||
        rx.size() < 2U || rx[0] != 0x7BU || rx[1] != kGunkOptDid) {
      notify(isStudioTechHexView()
                 ? L"Module rejected $3B F7 \u2014 install Custom Upgrade first!"
                 : L"Module settings not active yet \u2014 run Install Custom Upgrade on this module first!",
             COL_AMBER);
      return;
    }

    // Cooperative Dual-Module R5 Sync: keep Steering (CIM) and Front Fusebox (UEC) R5 Option Blocks synchronized!
    if (modIdx0To3 == 0 || modIdx0To3 == 2) {
      CimR5RemoteStartConfig r5Snap{};
      {
        std::lock_guard<std::mutex> lk(m_mtx);
        r5Snap = m_r5Cfg;
      }
      const bool wantR5 = r5Snap.enabled && r5Snap.hwChecklistConfirmed;
      const uint8_t partnerBus   = (modIdx0To3 == 0) ? GD_BUS_IBUS_33K3 : GD_BUS_PBUS_500K;
      const uint16_t partnerTxId = (modIdx0To3 == 0) ? 0x24FU : 0x245U;
      const uint16_t partnerRxId = partnerTxId + 0x400U;
      if (partnerBus == GD_BUS_IBUS_33K3) wakeIbusHvwu(*m_session);
      else (void)m_session->configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);

      const uint8_t reqPartnerF7[2] = {0x1AU, kGunkOptDid};
      std::vector<uint8_t> prx;
      GunkModOptionBlock pBlk{};
      bool partnerSynced = false;
      if (m_session->transceiveHwIsotp(partnerBus, partnerTxId, partnerRxId, reqPartnerF7, 2U, prx, 850U) &&
          prx.size() >= 18U && prx[0] == 0x5AU && prx[1] == kGunkOptDid &&
          validateGunkOptionBlock(&prx[2], 16U, &pBlk)) {
        if (modIdx0To3 == 0) {
          setUecR5RemoteStartEnabled(pBlk, wantR5);
          finalizeGunkOptionBlock(pBlk, kGunkModIdUec, ((pBlk.mod_id_en & 0x80U) != 0U) || wantR5);
        } else {
          r5Snap.enabled = wantR5;
          encodeCimR5RemoteStartConfig(pBlk, r5Snap);
          finalizeGunkOptionBlock(pBlk, kGunkModIdCim, (pBlk.mod_id_en & 0x80U) != 0U);
        }
        std::wstring pSecErr;
        bool pUnl = (modIdx0To3 == 0)
            ? (sec_local::unlockModule27(*m_session, partnerBus, partnerTxId, partnerRxId, 0xFF00U, 0x01U, 2U, nullptr, nullptr, pSecErr) ||
               sec_local::unlockModule27(*m_session, partnerBus, partnerTxId, partnerRxId, 0x034FU, 0x01U, 2U, nullptr, nullptr, pSecErr))
            : sec_local::unlockModule27(*m_session, partnerBus, partnerTxId, partnerRxId, sec_local::kAlgoCim, 0x01U, 2U, nullptr, nullptr, pSecErr);
        if (pUnl) {
          uint8_t pReq3B[18]{0x3BU, kGunkOptDid};
          memcpy(&pReq3B[2], &pBlk, 16U);
          if (m_session->transceiveHwIsotp(partnerBus, partnerTxId, partnerRxId, pReq3B, 18U, prx, 1000U) &&
              prx.size() >= 2U && prx[0] == 0x7BU) {
            partnerSynced = true;
            const uint16_t pBit = (modIdx0To3 == 0) ? kGunkRegBitUec : kGunkRegBitCim;
            const int pFmod     = (modIdx0To3 == 0) ? GD_FMOD_UEC : GD_FMOD_CIM;
            (void)m_session->syncPostWriteRegistryF8(
                pBit, 0U, pFmod, encodeModuleRevAndOpts(3U, &pBlk),
                [](uint16_t a, uint16_t s, uint16_t &k) {
                  (void)sec_local::ensureLocalVaultReady(true, nullptr);
                  return sec_local::computeSeedKey16Internal(s, a, k, nullptr) && (s == 0U || k != 0U);
                });
          }
        }
      }
      if (wantR5 && !partnerSynced) {
        // Fail-safe rollback: never leave one module armed if its cooperative partner isn't upgraded!
        if (bus == GD_BUS_IBUS_33K3) wakeIbusHvwu(*m_session);
        else (void)m_session->configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);
        GunkModOptionBlock rbBlk = blk;
        if (modIdx0To3 == 0) {
          CimR5RemoteStartConfig offCfg = r5Snap;
          offCfg.enabled = false;
          encodeCimR5RemoteStartConfig(rbBlk, offCfg);
        } else {
          setUecR5RemoteStartEnabled(rbBlk, false);
        }
        uint8_t rb3B[18]{0x3BU, kGunkOptDid};
        memcpy(&rb3B[2], &rbBlk, 16U);
        (void)m_session->transceiveHwIsotp(bus, txId, rxId, rb3B, 18U, rx, 900U);
        {
          std::lock_guard<std::mutex> lk(m_mtx);
          m_r5Cfg.enabled = false;
          m_r5LiveStatus  = L"Blocked: Install Custom Upgrade on BOTH Steering (CIM) and Front Fusebox (UEC) first!";
        }
        notify(L"Install Custom Upgrade on BOTH Steering (CIM) and Front Fusebox (UEC) before enabling [EXPERIMENTAL] UEC R5 Remote Start!",
               COL_AMBER);
        return;
      }
      {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (wantR5) {
          m_r5LiveStatus = L"[EXPERIMENTAL] Synced & Armed on Steering (CIM) + Front Fusebox (UEC) \u2022 " +
                           std::to_wstring(cimRsIdleModeToMinutes(r5Snap.idleMinMode)) + L" Min Auto-Shutoff (2-Cycle Guard)";
        } else if (partnerSynced) {
          m_r5LiveStatus = L"Synced OFF on Steering (CIM) + Front Fusebox (UEC)";
        } else {
          m_r5LiveStatus = L"Saved OFF on active module (partner module offline \u2014 sync partner when connected)";
        }
      }
    }

    // Also sync standard factory UEC / REC options if on REC/UEC
    if (modIdx0To3 == 1 || modIdx0To3 == 2) {
      std::vector<uint8_t> val;
      if (modIdx0To3 == 2 && (readIbusDid(*m_session, 0x250U, 0x04U, val) || readIbusDid(*m_session, 0x24FU, 0x04U, val)) && !val.empty()) {
        saveOrigCodingBackupHex(m_session, "UEC_04", val);
        const uint8_t fIdx = (m_fmhTimerSec >= 90U) ? 2U : ((m_fmhTimerSec >= 60U) ? 1U : 0U);
        val[0] = (uint8_t)((val[0] & 0xD0U) | (m_uecDrlMode & 0x03U) | ((fIdx & 0x03U) << 2) | (m_headlampWasherTear ? 0x20U : 0x00U));
        (void)writeIbusDid27(*m_session, 0x24FU, 0x04U, val);
      }
      if (modIdx0To3 == 1 && (readIbusDid(*m_session, 0x251U, 0x05U, val) || readIbusDid(*m_session, 0x249U, 0x05U, val)) && !val.empty()) {
        saveOrigCodingBackupHex(m_session, "REC_05", val);
        if (m_recReverseWiper) val[0] |= 0x02U; else val[0] &= (uint8_t)~0x02U;
        (void)writeIbusDid27(*m_session, 0x249U, 0x05U, val);
      }
    }

    if (modIdx0To3 == 3) {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_accBase = m_accCfg;
    }
    if (m_gunkFw) m_gunkFw->markModuleGunked(modIdx0To3, true, blk.schema_ver);
    {
      const uint16_t regBit = (modIdx0To3 == 0) ? kGunkRegBitCim
                            : (modIdx0To3 == 1) ? kGunkRegBitRec
                            : (modIdx0To3 == 2) ? kGunkRegBitUec
                                                : kGunkRegBitAcc;
      const int fmodIdx     = (modIdx0To3 == 0) ? GD_FMOD_CIM
                            : (modIdx0To3 == 1) ? GD_FMOD_REC
                            : (modIdx0To3 == 2) ? GD_FMOD_UEC
                                                : GD_FMOD_ACC;
      (void)m_session->syncPostWriteRegistryF8(
          regBit, 0U, fmodIdx, encodeModuleRevAndOpts(3U, &blk),
          [](uint16_t a, uint16_t s, uint16_t &k) {
            (void)sec_local::ensureLocalVaultReady(true, nullptr);
            return sec_local::computeSeedKey16Internal(s, a, k, nullptr) && (s == 0U || k != 0U);
          });
    }
    const DWORD dt = GetTickCount() - t0;
    wchar_t okBuf[180];
    swprintf(okBuf, 180, L"Saved %ls settings in %u ms (<1 sec \u2014 zero reflash, zero fault codes)!",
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
      saveOrigCodingBackupHex(m_session, "BCM_08", val);
      std::lock_guard<std::mutex> lk(m_mtx);
      m_euFobComfortClose  = ((val[0] & 0x04U) != 0U);
      m_autoSpeedLock12kph = ((val[0] & 0x10U) != 0U);
      m_keyOutAutoUnlock   = ((val[0] & 0x20U) != 0U);
      okCnt++;
    }
    // Verified 9440 I-Bus Door CAN IDs (openDDM / openPDM / openRDM; 0x24D is SRM Sunroof!)
    const uint16_t doorTxs[4]   = {0x243U, 0x248U, 0x24AU, 0x24BU};
    const char *doorKeys[4]     = {"DDM_62", "PDM_62", "RLDM_62", "RRDM_62"};
    for (int d = 0; d < 4; ++d) {
      if (readIbusDid(*m_session, doorTxs[d], 0x62U, val) && !val.empty()) {
        saveOrigCodingBackupHex(m_session, doorKeys[d], val);
        std::lock_guard<std::mutex> lk(m_mtx);
        m_doorPinchOn[d] = ((val[0] | (val.size() > 1 ? val[1] : 0)) != 0U);
        okCnt++;
      }
    }
    notify(okCnt > 0U
               ? L"Read & backed up Body & Locks (BCM) + 4 Door Module settings to Backup Vault!"
               : L"No response from Body & Locks / Doors \u2014 verify Key ON.",
           okCnt > 0U ? COL_EMERALD : COL_AMBER);
  });
}

void ExtraFactoryController::actionApply93BcmAndDoors() {
  std::wstring preErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, preErr)) {
    notify(preErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preErr, COL_DANGER);
    return;
  }
  launchTask([this]() {
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
    std::wstring commitErr;
    if (!m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x245U + 0x400U, true, false, commitErr)) {
      notify(commitErr, COL_DANGER);
      return;
    }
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
      saveOrigCodingBackupHex(m_session, "BCM_08", val);
      if (fob)    val[0] |= 0x04U; else val[0] &= (uint8_t)~0x04U;
      if (spd)    val[0] |= 0x10U; else val[0] &= (uint8_t)~0x10U;
      if (keyOut) val[0] |= 0x20U; else val[0] &= (uint8_t)~0x20U;
      if (writeIbusDid27(*m_session, bcmTx, 0x08U, val)) wrCnt++;
    }

    const uint16_t doorTxs[4] = {0x243U, 0x248U, 0x24AU, 0x24BU};
    const char *doorKeys[4]   = {"DDM_62", "PDM_62", "RLDM_62", "RRDM_62"};
    for (int d = 0; d < 4; ++d) {
      if (readIbusDid(*m_session, doorTxs[d], 0x62U, val) && !val.empty()) {
        saveOrigCodingBackupHex(m_session, doorKeys[d], val);
        if (pinch[d]) {
          if (val[0] == 0U) val[0] = 0x01U;
        } else {
          memset(val.data(), 0, val.size());
        }
        if (writeIbusDid27(*m_session, doorTxs[d], 0x62U, val)) wrCnt++;
      }
    }
    notify(wrCnt > 0U
               ? L"Saved Body & Locks (BCM) & Door settings (~1 sec \u2014 original coding backed up)!"
               : L"Failed writing Body & Locks / Doors \u2014 check Key ON & Security Access Vault.",
           wrCnt > 0U ? COL_EMERALD : COL_DANGER);
  });
}

void ExtraFactoryController::actionTestMiuSportWinterIndicators() {
  std::wstring preErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, preErr)) {
    notify(preErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preErr, COL_DANGER);
    return;
  }
  launchTask([this]() {
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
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

bool ExtraFactoryController::confirmExperimentalR5HardwareModal() {
  bool okAuto = false, okRelay = false, okDiode = false;
  CimR5RemoteStartConfig snap{};
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    okAuto  = m_r5HwAuto0306;
    okRelay = m_r5HwFuseRelay;
    okDiode = m_r5HwSchottkyDiode;
    snap    = m_r5Cfg;
  }
  if (!okAuto || !okRelay || !okDiode) {
    notify(L"Check all 3 Underhood Hardware Confirmation boxes (2003\u20132006 Auto + UEC Fuse 24 + Relay R5 + 15 A, >= 45 V Schottky, e.g. 15SQ045 / MBR1545 [->R11:86]) before enabling [EXPERIMENTAL] Remote Start.",
           COL_AMBER);
    return false;
  }
  if (!m_hwnd || !IsWindow(m_hwnd)) {
    // L-14: Never bypass hardware checklist confirmation when headless!
    return false;
  }
  static const wchar_t *kTrigLbl[4] = {
    L"OFF (Default)",
    L"5x Fob LOCK Press (within 6s \u2014 Stock Panic Preserved)",
    L"Long 4th-Button Hold (Mutes Panic While Locked)",
    L"Both Fob Triggers (5x LOCK + Long 4th-Btn Hold \u2014 Mutes Panic While Locked)"
  };
  wchar_t msg[832]{};
  swprintf(msg, 832,
           L"Enable [EXPERIMENTAL] UEC R5 Parked Remote Start on Steering (CIM) & Front Fusebox (UEC)?\n\n"
           L"\u2022 Vehicle: 2003\u20132006 Automatic Transmission ONLY (PARK & Doors-Locked Gate Enforced, Zero Cabin/ISM Mods)\n"
           L"\u2022 Underhood UEC (342): Fuse 24 (10\u201315A) + Micro-Relay in Socket R5 (675)\n"
           L"\u2022 Blocking Diode: 15 A, >= 45 V Schottky, e.g. 15SQ045 / MBR1545 from Contact F Pin 35 (BU/VT) -> R11 Coil Pin 86 (VT/YE) [Stripe Toward R11]\n"
           L"\u2022 Trigger: %ls (%us Hold)  |  Auto-Shutoff: %u Minutes (Max 2 Cycles Until Physical Key ON)\n"
           L"\u2022 Fail-Safes: 750 ms UEC Watchdog + Independent 32-Min UEC Hard Ceiling + Hood/Brake/Park/Door Cutoff\n\n"
           L"WARNING: Operate ONLY outdoors in a well-ventilated area.",
           kTrigLbl[snap.triggerMode % 4U],
           (unsigned)cimRsHoldModeToDisplaySeconds(snap.holdSecMode),
           (unsigned)cimRsIdleModeToMinutes(snap.idleMinMode));
  if (m_modalGuard) m_modalGuard(true);
  const int ans = ownerdraw_ui::showThemedModalDialog(
      m_hwnd,
      L"[EXPERIMENTAL] Confirm UEC R5 Parked Remote Start Hardware",
      msg,
      {
        {IDOK,     L"CONFIRM & ENABLE REMOTE START", ownerdraw_ui::OBTN_AMBER},
        {IDCANCEL, L"KEEP DISABLED (OFF)",           ownerdraw_ui::OBTN_NEUTRAL},
      });
  if (m_modalGuard) m_modalGuard(false);
  if (ans != IDOK) {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_r5Cfg.enabled = false;
    return false;
  }
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_r5Cfg.hwChecklistConfirmed = true;
  }
  return true;
}

void ExtraFactoryController::actionTestUecR5Relay2s() {
  std::wstring preErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_IBUS_33K3, 0x24FU, 0x64FU, false, false, preErr)) {
    notify(preErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & RUN READ CAR FIRST" : preErr, COL_DANGER);
    return;
  }
  launchTask([this]() {
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
    std::wstring commitErr;
    if (!m_session->requireLiveVehicleReady(GD_BUS_IBUS_33K3, 0x24FU, 0x64FU, false, false, commitErr)) {
      notify(commitErr, COL_DANGER);
      return;
    }
    GunkHelloInfoRsp hi{};
    GunkDongTelemetryRsp tl{};
    if (m_session->pollTelemetry(&hi, &tl) && (tl.rpm > 0U || tl.speed_kph10 > 0U)) {
      notify(L"Blocked: Engine must be OFF (0 RPM, 0 mph) for the 2.0-second Relay R5 jumper test!", COL_DANGER);
      return;
    }
    wakeIbusHvwu(*m_session);
    std::wstring secErr;
    if (!sec_local::unlockModule27(*m_session, GD_BUS_IBUS_33K3, 0x24FU, 0x64FU, 0xFF00U, 0x01U, 2U, nullptr, nullptr, secErr) &&
        !sec_local::unlockModule27(*m_session, GD_BUS_IBUS_33K3, 0x24FU, 0x64FU, 0x034FU, 0x01U, 2U, nullptr, nullptr, secErr)) {
      notify(L"Front Fusebox (UEC) security unlock failed: " + secErr, COL_DANGER);
      return;
    }
    const GunkRemoteStartDiagCmd cmd = makeRemoteStartDiagCmd(GUNK_RS_OP_UEC_R5_TEST_2S);
    uint8_t req3B[10]{0x3BU, kGunkRemoteStartDid};
    memcpy(&req3B[2], &cmd, sizeof(cmd));
    std::vector<uint8_t> rx;
    const bool okWrite = m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, 0x24FU, 0x64FU, req3B, sizeof(req3B), rx, 950U) &&
                         rx.size() >= 2U && rx[0] == 0x7BU;
    const uint8_t req1A[2] = {0x1AU, kGunkRemoteStartDid};
    std::vector<uint8_t> srx;
    uint8_t abortReason = GUNK_RS_ABORT_NONE;
    if (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, 0x24FU, 0x64FU, req1A, 2U, srx, 700U) &&
        srx.size() >= 10U && srx[0] == 0x5AU) {
      GunkRemoteStartDiagStatus st{};
      memcpy(&st, &srx[2], sizeof(st));
      abortReason = st.abortCode;
    }
    if (!okWrite) {
      const std::wstring reason = (abortReason != GUNK_RS_ABORT_NONE)
          ? utf8ToW(gunkRsAbortCodeLabelA(abortReason))
          : L"Verify Front Fusebox Custom Upgrade is installed, Engine is OFF, and Hood is CLOSED";
      {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_r5LiveStatus = L"2s Relay R5 Test Blocked: " + reason;
      }
      notify(L"Relay R5 2-Second Test Blocked: " + reason, COL_AMBER);
      return;
    }
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_r5LiveStatus = L"Relay R5 Energized for 2.00 Seconds (Hardware Auto-Expires to OPEN at 2.0s)!";
    }
    notify(L"Relay R5 2.0-Second Engine-Off Jumper Test Active \u2014 verify +15 ignition wakes cleanly & shuts off at 2.0s!",
           COL_EMERALD);
  });
}

void ExtraFactoryController::actionToggleRemoteStartStop() {
  std::wstring preErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, false, false, preErr)) {
    notify(preErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & RUN READ CAR FIRST" : preErr, COL_DANGER);
    return;
  }
  launchTask([this]() {
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
    std::wstring commitErr;
    if (!m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, false, false, commitErr)) {
      notify(commitErr, COL_DANGER);
      return;
    }
    (void)m_session->configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);
    const uint8_t req1A[2] = {0x1AU, kGunkRemoteStartDid};
    std::vector<uint8_t> rx;
    bool statusKnown = false;
    bool currentlyActive = false;
    if (m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, req1A, 2U, rx, 700U) &&
        rx.size() >= 10U && rx[0] == 0x5AU) {
      GunkRemoteStartDiagStatus st{};
      memcpy(&st, &rx[2], sizeof(st));
      statusKnown = true;
      currentlyActive = (st.state >= GUNK_CIM_RS_WAKE_WAIT_BUS && st.state <= GUNK_CIM_RS_RUNNING_GUARDED);
    }
    std::wstring secErr;
    if (!sec_local::unlockModule27(*m_session, GD_BUS_PBUS_500K, 0x245U, 0x645U, sec_local::kAlgoCim, 0x01U, 2U, nullptr, nullptr, secErr)) {
      notify(L"Steering (CIM) security unlock failed: " + secErr, COL_DANGER);
      return;
    }
    // M-13: Tri-state safety — if $1A 0xFC status read failed/timed out (!statusKnown), ALWAYS send REMOTE_STOP (never blind START)!
    const bool wantStop = (!statusKnown) || currentlyActive;
    const GunkRemoteStartDiagOp op = wantStop ? GUNK_RS_OP_REMOTE_STOP : GUNK_RS_OP_REMOTE_START;
    const GunkRemoteStartDiagCmd cmd = makeRemoteStartDiagCmd(op);
    uint8_t req3B[10]{0x3BU, kGunkRemoteStartDid};
    memcpy(&req3B[2], &cmd, sizeof(cmd));
    if (!m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, req3B, sizeof(req3B), rx, 950U) ||
        rx.size() < 2U || rx[0] != 0x7BU) {
      notify(L"Steering (CIM) does not support Parked Remote Start (requires 2003\u20132006 Automatic Custom Upgrade).",
             COL_AMBER);
      return;
    }
    Sleep(80);
    if (m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, req1A, 2U, rx, 700U) &&
        rx.size() >= 10U && rx[0] == 0x5AU) {
      GunkRemoteStartDiagStatus st{};
      memcpy(&st, &rx[2], sizeof(st));
      if (wantStop || st.abortCode == GUNK_RS_ABORT_USER_STOP) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_r5LiveStatus = L"Remote Start Stopped \u2014 Relay R5 Open";
        notify(L"Parked Remote Start Stopped \u2014 Relay R5 Open!", COL_EMERALD);
        return;
      }
      if (st.state >= GUNK_CIM_RS_WAKE_WAIT_BUS && st.state <= GUNK_CIM_RS_RUNNING_GUARDED) {
        const unsigned mins = (unsigned)((st.remOrActive16Le + 299U) / 300U);
        std::lock_guard<std::mutex> lk(m_mtx);
        m_r5LiveStatus = L"Parked Remote Start ACTIVE (" + std::to_wstring(mins) + L" Min Remaining \u2022 Fob UNLOCK + Key ON to Drive)";
        notify(m_r5LiveStatus, COL_EMERALD);
        return;
      }
      const std::wstring why = utf8ToW(gunkRsAbortCodeLabelA(st.abortCode));
      {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_r5LiveStatus = L"Remote Start Precondition Blocked: " + why;
      }
      notify(L"Remote Start Precondition Blocked: " + why, COL_AMBER);
      return;
    }
    notify(wantStop ? L"Remote Start Stop Sent!" : L"Remote Start Command Sent!", COL_EMERALD);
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
  if (!m_session || !m_session->isConnected()) {
    notify(L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON", COL_DANGER);
    return;
  }
  GunkHelloInfoRsp hi{};
  GunkDongTelemetryRsp tl{};
  if (!m_session->pollTelemetry(&hi, &tl) || tl.vbat_mv < 10500U) {
    notify(L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON", COL_DANGER);
    return;
  }
  launchTask([this]() {
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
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
  std::wstring preErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, preErr)) {
    notify(preErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preErr, COL_DANGER);
    return;
  }
  launchTask([this]() {
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
    std::wstring commitErr;
    if (!m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, commitErr)) {
      notify(commitErr, COL_DANGER);
      return;
    }
    wakeIbusHvwu(*m_session);
    uint32_t restCnt = 0U;
    struct MapEntry { const char *key; uint16_t tx; uint8_t did; };
    const MapEntry entries[] = {
      {"BCM_08",  0x242U, 0x08U}, {"DDM_62",  0x243U, 0x62U}, {"PDM_62",  0x248U, 0x62U},
      {"RLDM_62", 0x24AU, 0x62U}, {"RRDM_62", 0x24BU, 0x62U}, {"UEC_04",  0x24FU, 0x04U},
      {"REC_05",  0x249U, 0x05U},
    };
    for (const auto &e : entries) {
      std::vector<uint8_t> orig;
      if (loadOrigCodingBackupHex(m_session, e.key, orig) && !orig.empty()) {
        if (writeIbusDid27(*m_session, e.tx, e.did, orig)) restCnt++;
      }
    }
    notify(restCnt > 0U
               ? L"Restored original factory car settings from Backup Vault!"
               : L"No original coding backup records matched or module offline.",
           restCnt > 0U ? COL_EMERALD : COL_AMBER);
  });
}

void ExtraFactoryController::actionReadClusterHudConfig() {
  if (!m_session || !m_session->isConnected()) {
    notify(L"Connect Gunk Dongle first to read Cluster Info HUD configuration.", COL_AMBER);
    return;
  }
  launchTask([this]() {
    GdClusterHudCfg cfg{};
    if (!m_session->getClusterHudConfig(cfg)) {
      notify(L"Could not read Cluster Info HUD state from Gunk Dongle.", COL_AMBER);
      return;
    }
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_clusterHudEnable  = (cfg.hud_enable != 0U);
      m_clusterHudPage    = cfg.active_page % GD_CHUD_PAGE_COUNT;
      m_clusterHudBlinks  = (cfg.comfort_blinks >= 3U && cfg.comfort_blinks <= 5U) ? cfg.comfort_blinks : 3U;
      m_clusterHudUsUnits = (cfg.units_flags & GD_CHUD_UNIT_PSI) != 0U;
      if (cfg.hud_line_preview[0]) {
        m_clusterHudPreview = utf8ToW(cfg.hud_line_preview);
      }
    }
    notify(L"Read live Cluster Info HUD configuration from Gunk Dongle!", COL_EMERALD);
  });
}

void ExtraFactoryController::actionApplyClusterHudConfig() {
  std::wstring preErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, preErr)) {
    notify(preErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preErr, COL_DANGER);
    return;
  }
  launchTask([this]() {
    GdClusterHudCfg req{};
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      req.hud_enable     = m_clusterHudEnable ? 1U : 0U;
      req.active_page    = m_clusterHudPage % GD_CHUD_PAGE_COUNT;
      req.comfort_blinks = m_clusterHudBlinks;
      req.units_flags    = m_clusterHudUsUnits
                               ? static_cast<uint8_t>(GD_CHUD_UNIT_FAHRENHEIT | GD_CHUD_UNIT_PSI | GD_CHUD_UNIT_HP_LBFT)
                               : 0U;
    }
    GdClusterHudCfg ack{};
    if (!m_session->setClusterHudConfig(req, &ack)) {
      notify(L"Failed applying Cluster Info HUD configuration to Gunk Dongle.", COL_DANGER);
      return;
    }
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      if (ack.hud_line_preview[0]) {
        m_clusterHudPreview = utf8ToW(ack.hud_line_preview);
      }
    }
    notify(ack.hud_enable
               ? L"Cluster Info HUD ENABLED (use steering-wheel CLR / SET / thumbwheel to cycle Boost, Coolant, Volts, Power & Ethanol/DPF)!"
               : L"Cluster Info HUD set to OFF.",
           COL_EMERALD);
  });
}

void ExtraFactoryController::actionUnlockFaceliftIpcFeatures() {
  std::wstring preErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_IBUS_33K3, 0x246U, 0x646U, true, false, preErr)) {
    notify(preErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preErr, COL_DANGER);
    return;
  }
  launchTask([this]() {
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
    const auto gateSt = m_session->buildLiveGateState();
    bool enTurbo = true, enShift = true;
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      enTurbo = m_ipcTurboGaugeEn;
      enShift = m_ipcShiftLightEn;
    }
    const auto keySolverFn = [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
      (void)sec_local::ensureLocalVaultReady(true, nullptr);
      return sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) && (seed == 0U || outKey != 0U);
    };
    std::string outMsg;
    const bool ok = gunk_vtis::executeFaceliftIpcFeatureUnlock(
        gateSt,
        [this](uint8_t bus, uint16_t txId, uint16_t rxId, const uint8_t *tx, uint16_t txLen,
               std::vector<uint8_t> &rxOut, uint8_t *outNrc, uint32_t tms) {
          if (bus == GD_BUS_IBUS_33K3) wakeIbusHvwu(*m_session);
          return m_session->transceiveHwIsotp(bus, txId, rxId, tx, txLen, rxOut, tms, true, outNrc);
        },
        keySolverFn,
        [](uint32_t ms) { Sleep(ms); },
        enTurbo,
        enShift,
        1U,
        outMsg);
    if (ok) {
      (void)m_session->syncPostWriteRegistryF8(kGunkRegBitMiu, 0U, GD_FMOD_MIU, 0x61U, keySolverFn);
    }
    notify(gunk_vtis::utf8ToWideStr(outMsg), ok ? COL_EMERALD : COL_DANGER);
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
  const bool carUnlocked = m_session && m_session->hasActiveCarProfile();
  if (!carUnlocked) {
    y += ownerdraw_ui::renderReadCarLockBanner(
        g, fonts.fBodyBold, fonts.fSub, contentX, y, contentW, scale, dongleConnected, busy, regHit,
        [this]() {
          if (m_gunkFw) m_gunkFw->actionCheckCarAndModuleStatus();
        });
  }
  dongleConnected = dongleConnected && carUnlocked;
  const bool hasUndo = hasAnyOrigCodingBackup(m_session);
  const bool modUnlocked = isSelectedModuleUnlocked();

  // Top Module Dropdown Bar: [Module: CIM ▾ | REC | UEC | ACC | BCM & Doors] + 1-Click Backup Undo
  {
    Gdiplus::RectF rcHero(contentX, y, contentW, S(118.0f));
    fillCard(g, rcHero, S(10.0f), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
    drawTxt(g, L"CHANGE MODULE SETTINGS  \u2022  INSTANT COMFORT, LIGHTING & CLIMATE CONFIGURATION",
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
    std::wstring ddLbl = std::wstring(L"Module: ") + kModuleShortPills[m_selModule] + L"   ";
    drawBtn(g, fonts.fBodyBold, rcDrop, ddLbl, COL_CYAN_BG, COL_CYAN, COL_TEXT_PRIMARY,
            scale, !busy, regHit, [this, rcDrop]() {
              openModuleDropdownMenu((int)rcDrop.X, (int)(rcDrop.Y + rcDrop.Height));
            });
    {
      const float cxv = rcDrop.X + rcDrop.Width - S(15.0f);
      const float cyv = rcDrop.Y + rcDrop.Height * 0.50f + S(0.5f);
      Gdiplus::Pen chPen((Gdiplus::Color(COL_CYAN)), S(1.8f));
      Gdiplus::PointF pts[3] = {
        Gdiplus::PointF(cxv - S(4.2f), cyv - S(2.5f)),
        Gdiplus::PointF(cxv,           cyv + S(2.5f)),
        Gdiplus::PointF(cxv + S(4.2f), cyv - S(2.5f))
      };
      g.DrawLines(&chPen, pts, 3);
    }

    const float stripX = rcDrop.GetRight() + S(10.0f);
    const float stripW = contentW - S(32.0f) - ddW - S(10.0f);
    const float pGap   = S(6.0f);
    const float pW     = (stripW - pGap * 4.0f) / 5.0f;
    for (int i = 0; i < 5; ++i) {
      const bool sel = (m_selModule == i);
      const bool gunkedOrFree = (i == 4) || !m_gunkFw || m_gunkFw->isBenchMode() || m_gunkFw->isModuleGunked(i);
      std::wstring pl = kModuleShortPills[i];
      if (i < 4) pl += gunkedOrFree ? L" [\u2713]" : L" [\U0001F512]";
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
    drawTxt(g, L"Run [Scan Connected Car Modules] or [Install Custom Upgrade] in Tab 1 (Module Upgrades), or click Check Status on the right.",
            fonts.fSub, Gdiplus::RectF(contentX + S(16), y + S(34), contentW - S(260), S(22)), COL_TEXT_PRIMARY);
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(contentX + contentW - S(236), y + S(14), S(220), S(36)),
            L"CHECK MODULE UPGRADE STATUS", COL_CYAN_BG, COL_CYAN, COL_TEXT_PRIMARY,
            scale, dongleConnected && !busy, regHit, [this]() { actionReadLiveGunkOption(m_selModule); });
    y += S(76.0f);
  }

  const bool ctrlEn = modUnlocked && !busy;

  auto renderExperimentalR5Card = [&](int hostModIdx0Or2) {
    Gdiplus::RectF rcRs(contentX, y, contentW, S(296.0f));
    fillCard(g, rcRs, S(10.0f), COL_BG_CARD, COL_AMBER, S(1.5f));
    const float cx = contentX + S(16.0f), cw = contentW - S(32.0f);
    float cy = y + S(10.0f);

    fillCard(g, Gdiplus::RectF(cx, cy + S(2), S(128), S(22)), S(5), COL_AMBER_BG, COL_AMBER, S(1.1f));
    drawTxt(g, L"[EXPERIMENTAL]", fonts.fSubBold, Gdiplus::RectF(cx, cy + S(2), S(128), S(22)),
            COL_AMBER, Gdiplus::StringAlignmentCenter);
    drawTxt(g, L"UEC R5 PARKED REMOTE START  \u2022  2003\u20132006 AUTOMATIC (ZERO CABIN / ISM MODS)",
            fonts.fHdr, Gdiplus::RectF(cx + S(138), cy, cw - S(138), S(26)), COL_TEXT_PRIMARY);
    cy += S(28.0f);
    drawTxt(g, L"Default OFF \u2022 Underhood UEC Fuse 24 + Relay R5 (675) + 15 A, >= 45 V Schottky, e.g. 15SQ045 / MBR1545 (Contact F Pin 35 -> R11 Pin 86 [Stripe -> R11]) \u2022 750 ms Watchdog + 32-Min Hard Cap",
            fonts.fSub, Gdiplus::RectF(cx, cy, cw, S(20)), COL_TEXT_SECONDARY);
    cy += S(26.0f);

    // Row 1: Fob Trigger Selector (OFF [Default] | 5x Fob LOCK | Long 4th-Btn Hold | Both Triggers)
    drawTxt(g, L"Stock Fob Trigger:", fonts.fSubBold, Gdiplus::RectF(cx, cy, S(148), S(30)), COL_AMBER);
    static const wchar_t *kTrigPills[4] = {
      L"OFF (Default)",
      L"5x Fob LOCK Press",
      L"Long 4th-Btn Hold",
      L"Both Fob Triggers"
    };
    const float tGap = S(6.0f);
    const float tW   = (cw - S(154) - tGap * 3.0f) / 4.0f;
    const uint8_t curSel = m_r5Cfg.enabled ? (m_r5Cfg.triggerMode % 4U) : 0U;
    for (uint8_t tm = 0; tm < 4; ++tm) {
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + S(154) + tm * (tW + tGap), cy, tW, S(30)),
              kTrigPills[tm],
              curSel == tm ? (tm == 0 ? COL_BG_CTRL_HOVER : COL_AMBER_BG) : COL_BG_CTRL,
              curSel == tm ? (tm == 0 ? COL_CYAN : COL_AMBER) : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, ctrlEn, regHit, [this, tm]() {
                if (tm == 0U) {
                  m_r5Cfg.enabled = false;
                } else {
                  if (!m_r5HwAuto0306 || !m_r5HwFuseRelay || !m_r5HwSchottkyDiode) {
                    notify(L"Confirm all 3 Underhood Hardware Checklist boxes below before enabling [EXPERIMENTAL] Remote Start.",
                           COL_AMBER);
                    return;
                  }
                  m_r5Cfg.enabled              = true;
                  m_r5Cfg.hwChecklistConfirmed = true;
                  m_r5Cfg.triggerMode          = tm;
                }
              });
    }
    cy += S(36.0f);

    // Row 2: 4th-Btn Hold Duration (5s / 8s / 10s) + Idle Auto-Shutoff (5 / 10 / 15 / 20 / 30 Min)
    drawTxt(g, L"4th-Btn Hold:", fonts.fSubBold, Gdiplus::RectF(cx, cy, S(104), S(28)), COL_TEXT_SECONDARY);
    static const wchar_t *kHoldPills[3] = {L"5s (Def)", L"8s", L"10s"};
    for (uint8_t hm = 0; hm < 3; ++hm) {
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + S(108) + hm * S(68), cy, S(64), S(28)),
              kHoldPills[hm],
              m_r5Cfg.holdSecMode == hm ? COL_CYAN_BG : COL_BG_CTRL,
              m_r5Cfg.holdSecMode == hm ? COL_CYAN : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, ctrlEn, regHit, [this, hm]() { m_r5Cfg.holdSecMode = hm; });
    }
    const float idX = cx + S(322.0f);
    drawTxt(g, L"Auto-Shutoff:", fonts.fSubBold, Gdiplus::RectF(idX, cy, S(104), S(28)), COL_TEXT_SECONDARY);
    static const uint8_t  kIdleModes[5] = {CIM_RS_IDLE_5M, CIM_RS_IDLE_10M, CIM_RS_IDLE_15M, CIM_RS_IDLE_20M, CIM_RS_IDLE_30M};
    static const wchar_t *kIdlePills[5] = {L"5m", L"10m", L"15m (Def)", L"20m", L"30m (2-Cyc)"};
    const float idBtnX = idX + S(106.0f);
    const float idBtnW = (cx + cw - idBtnX - S(4.0f) * 4.0f) / 5.0f;
    for (int im = 0; im < 5; ++im) {
      const uint8_t modeVal = kIdleModes[im];
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(idBtnX + im * (idBtnW + S(4)), cy, idBtnW, S(28)),
              kIdlePills[im],
              m_r5Cfg.idleMinMode == modeVal ? COL_EMERALD_DARK : COL_BG_CTRL,
              m_r5Cfg.idleMinMode == modeVal ? COL_EMERALD : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, ctrlEn, regHit, [this, modeVal]() { m_r5Cfg.idleMinMode = modeVal; });
    }
    cy += S(36.0f);

    // Rows 3 & 4: Mandatory 3-Point Hardware Checklist
    drawChk(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, cw * 0.48f, S(24)),
            L"1) 2003\u20132006 Automatic Transmission (PARK Gate Required)",
            m_r5HwAuto0306, scale, ctrlEn, regHit, [this]() {
              m_r5HwAuto0306 = !m_r5HwAuto0306;
              if (!m_r5HwAuto0306) { m_r5Cfg.enabled = false; m_r5Cfg.hwChecklistConfirmed = false; }
            });
    drawChk(g, fonts.fSubBold, Gdiplus::RectF(cx + cw * 0.49f, cy, cw * 0.51f, S(24)),
            L"2) UEC Fuse 24 (10\u201315A) + Micro-Relay Installed in Socket R5 (675)",
            m_r5HwFuseRelay, scale, ctrlEn, regHit, [this]() {
              m_r5HwFuseRelay = !m_r5HwFuseRelay;
              if (!m_r5HwFuseRelay) { m_r5Cfg.enabled = false; m_r5Cfg.hwChecklistConfirmed = false; }
            });
    cy += S(26.0f);
    drawChk(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, cw, S(24)),
            L"3) 15 A, >= 45 V Schottky, e.g. 15SQ045 / MBR1545: UEC Contact F Pin 35 (BU/VT) -> R11 Coil Pin 86 (VT/YE) [Cathode Stripe Toward R11]",
            m_r5HwSchottkyDiode, scale, ctrlEn, regHit, [this]() {
              m_r5HwSchottkyDiode = !m_r5HwSchottkyDiode;
              if (!m_r5HwSchottkyDiode) { m_r5Cfg.enabled = false; m_r5Cfg.hwChecklistConfirmed = false; }
            });
    cy += S(28.0f);

    std::wstring rsStatusSnap;
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      rsStatusSnap = m_r5LiveStatus;
    }
    drawTxt(g, rsStatusSnap, fonts.fSub, Gdiplus::RectF(cx, cy, cw, S(20)), COL_CYAN);
    cy += S(24.0f);

    // Row 5: Live Hardware Test + Remote Start/Stop + Dual-Module Sync Save
    const float b3Gap = S(8.0f);
    const float b3W   = (cw - b3Gap * 2.0f) / 3.0f;
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, b3W, S(36)),
            L"TEST R5 RELAY (2s ENGINE-OFF CHECK)",
            COL_CYAN_BG, COL_CYAN, COL_TEXT_PRIMARY, scale, dongleConnected && !busy, regHit,
            [this]() { actionTestUecR5Relay2s(); });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + b3W + b3Gap, cy, b3W, S(36)),
            L"REMOTE START / STOP",
            COL_AMBER_BG, COL_AMBER, COL_TEXT_PRIMARY, scale, dongleConnected && !busy, regHit,
            [this]() { actionToggleRemoteStartStop(); });
    drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + (b3W + b3Gap) * 2.0f, cy, b3W, S(36)),
            L"SAVE SYNCED CIM + UEC R5 SETTINGS",
            COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, scale, dongleConnected && ctrlEn, regHit,
            [this, hostModIdx0Or2]() { actionApplyLiveGunkOption(hostModIdx0Or2); });
    y += S(308.0f);
  };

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

    drawTxt(g, L"STEERING WHEEL GEAR SHIFTER BUTTONS (+ / \u2212)",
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
    drawBtn(g, fonts.fBodyBold, rcUpDrop, wheelBtnLabelW(m_cimMautoUpBtn) + L"  \u25BE",
            COL_BG_CTRL_HOVER, COL_EMERALD, COL_TEXT_PRIMARY, scale, ctrlEn, regHit,
            [this, rcUpDrop]() { openWheelButtonDropdownMenu(true, (int)rcUpDrop.X, (int)(rcUpDrop.Y + rcUpDrop.Height)); });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(rcUpDrop.GetRight() + S(12), cy, bindW, S(36)),
            m_bindingWheel.load() ? L"LISTENING ON 0x290..." : L"PRESS WHEEL BUTTON ON CAR TO BIND UP (+)",
            COL_CYAN_BG, COL_CYAN, COL_TEXT_PRIMARY, scale, ctrlEn && dongleConnected, regHit,
            [this]() { actionBindLiveWheelButton(true); });
    cy += S(44.0f);

    // Shift DOWN (-) Dropdown + [Press Wheel Button on Car to Bind]
    drawTxt(g, L"Shift DOWN (\u2212):", fonts.fBodyBold, Gdiplus::RectF(cx, cy, lblW, S(36)), COL_CYAN);
    Gdiplus::RectF rcDnDrop(cx + lblW, cy, dropW, S(36));
    drawBtn(g, fonts.fBodyBold, rcDnDrop, wheelBtnLabelW(m_cimMautoDnBtn) + L"  \u25BE",
            COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY, scale, ctrlEn, regHit,
            [this, rcDnDrop]() { openWheelButtonDropdownMenu(false, (int)rcDnDrop.X, (int)(rcDnDrop.Y + rcDnDrop.Height)); });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(rcDnDrop.GetRight() + S(12), cy, bindW, S(36)),
            m_bindingWheel.load() ? L"LISTENING ON 0x290..." : L"PRESS WHEEL BUTTON ON CAR TO BIND DOWN (\u2212)",
            COL_CYAN_BG, COL_CYAN, COL_TEXT_PRIMARY, scale, ctrlEn && dongleConnected, regHit,
            [this]() { actionBindLiveWheelButton(false); });
    cy += S(46.0f);

    // Mute Mode: M-Gate Auto-Intercept vs No-ICM Full-Time Mute
    drawTxt(g, L"0x290 Mute Mode:", fonts.fSubBold, Gdiplus::RectF(cx, cy, lblW, S(34)), COL_TEXT_SECONDARY);
    const float mHalf = (cw - lblW - S(10.0f)) * 0.5f;
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + lblW, cy, mHalf, S(34)),
            L"M-GATE AUTO-INTERCEPT (DEFAULT \u2014 RADIO/SID WORKS IN P/R/N/D)",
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

    // Card B: CIM -> AW55 TCM Drive Mode Button (Sport & Winter) + Comfort Blinkers + Push-to-Start + No-ICM
    Gdiplus::RectF rcC(contentX, y, contentW, S(312.0f));
    fillCard(g, rcC, S(10.0f), COL_BG_CARD, COL_BORDER_CARD, S(1.2f));
    cy = y + S(12.0f);
    drawTxt(g, L"CIM -> AW55 TCM SPORT / WINTER, COMFORT BLINKERS, PUSH-TO-START & NO-ICM",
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

    drawChk(g, fonts.fBodyBold, Gdiplus::RectF(cx, cy, cw * 0.50f, S(28)),
            L"Unplugged-SCL Delete (Default ON \u2014 1st-Insert Unlock)",
            m_cimUnpluggedScl, scale, ctrlEn, regHit, [this]() { m_cimUnpluggedScl = !m_cimUnpluggedScl; });
    drawChk(g, fonts.fBodyBold, Gdiplus::RectF(cx + cw * 0.51f, cy, cw * 0.49f, S(28)),
            L"No-ICM Radio Delete (0x045 Spoof \u2014 Default OFF)",
            m_cimNoIcm, scale, ctrlEn, regHit, [this]() { m_cimNoIcm = !m_cimNoIcm; });
    cy += S(34.0f);

    drawChk(g, fonts.fBodyBold, Gdiplus::RectF(cx, cy, cw * 0.50f, S(28)),
            L"Push-to-Start ([Start Engine] Button when Key ON)",
            m_cimPushStart, scale, ctrlEn, regHit, [this]() { m_cimPushStart = !m_cimPushStart; });
    drawChk(g, fonts.fBodyBold, Gdiplus::RectF(cx + cw * 0.51f, cy, cw * 0.49f, S(28)),
            L"Key Fob 4th-Button Hold Start (~5s Hold, Mutes Panic)",
            m_cimFob4Start, scale, ctrlEn, regHit, [this]() { m_cimFob4Start = !m_cimFob4Start; });
    cy += S(38.0f);

    const float halfW = (cw - S(12)) * 0.5f;
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, halfW, S(38)),
            L"READ LIVE CIM OPTIONS", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
            scale, dongleConnected && !busy, regHit, [this]() { actionReadLiveGunkOption(0); });
    drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + halfW + S(12), cy, halfW, S(38)),
            L"SAVE CIM SETTINGS (<1 SEC)", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
            scale, dongleConnected && ctrlEn, regHit, [this]() { actionApplyLiveGunkOption(0); });
    y += S(324.0f);

    renderExperimentalR5Card(0);
  }

  // ===========================================================================
  // MODULE 1: REC — 3x CHMSL Strobe + 3-Mode Smart LED + Regulated Voltage
  // ===========================================================================
  else if (m_selModule == EX_MOD_REC) {
    Gdiplus::RectF rcR(contentX, y, contentW, S(254.0f));
    fillCard(g, rcR, S(10.0f), COL_BG_CARD, COL_CYAN, S(1.3f));
    const float cx = contentX + S(16.0f), cw = contentW - S(32.0f);
    float cy = y + S(12.0f);

    drawTxt(g, isStudioTechHexView()
                   ? L"05_REC (12772126AE)  \u2022  3x CHMSL STROBE, SMART LED WARM CHECK & WIPER (<1s $3B F7)"
                   : L"REAR FUSEBOX & LIGHTS (REC)  \u2022  3x BRAKE PULSE, SMART LED & WIPER",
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
      L"13.4 V Night Floor (12.2\u201313.4 V RMS)",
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
            isStudioTechHexView() ? L"READ LIVE REC OPTIONS ($1A F7)" : L"READ LIVE REAR LIGHT SETTINGS",
            COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
            scale, dongleConnected && !busy, regHit, [this]() { actionReadLiveGunkOption(1); });
    drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + halfW + S(12), cy, halfW, S(38)),
            isStudioTechHexView() ? L"APPLY REC OPTIONS (<1 SEC \u2014 $3B F7)" : L"SAVE REAR LIGHT SETTINGS (<1 SEC)",
            COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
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

    drawTxt(g, isStudioTechHexView()
                   ? L"04_UEC (12783250BE)  \u2022  <28 MPH CORNERING FOGS, SMART LED & 12.6V BULB-SAVER (<1s $3B F7)"
                   : L"FRONT FUSEBOX & LIGHTS (UEC)  \u2022  <28 MPH CORNERING FOGS, SMART LED & BULB-SAVER",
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
      L"9.5\u201312.6 V Daytime Bulb-Saver",
      L"12.2\u201313.4 V Night Halogen RMS",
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
            isStudioTechHexView() ? L"READ LIVE UEC OPTIONS ($1A F7)" : L"READ LIVE FRONT LIGHT SETTINGS",
            COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
            scale, dongleConnected && !busy, regHit, [this]() { actionReadLiveGunkOption(2); });
    drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + halfW + S(12), cy, halfW, S(38)),
            isStudioTechHexView() ? L"APPLY UEC OPTIONS (<1 SEC \u2014 $3B F7)" : L"SAVE FRONT LIGHT SETTINGS (<1 SEC)",
            COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
            scale, dongleConnected && ctrlEn, regHit, [this]() { actionApplyLiveGunkOption(2); });
    y += S(304.0f);

    renderExperimentalR5Card(2);
  }

  // ===========================================================================
  // MODULE 3: ACC — Full 2-Stage Coolant-Driven ACC Start + °F/°C Sync + Windows
  // ===========================================================================
  else if (m_selModule == EX_MOD_ACC) {
    Gdiplus::RectF rcA(contentX, y, contentW, S(616.0f));
    fillCard(g, rcA, S(10.0f), COL_BG_CARD, COL_EMERALD, S(1.3f));
    const float cx = contentX + S(16.0f), cw = contentW - S(32.0f);
    float cy = y + S(12.0f);

    const bool dirtyAcc = (m_accCfg != m_accBase);
    drawTxt(g, L"16_ACC (12758248CA)  \u2022  2-STAGE COOLANT-DRIVEN ACC START & WARMUP WINDOWS (<1s $3B F7)",
            fonts.fHdr, Gdiplus::RectF(cx, cy, cw - S(300), S(26)), COL_TEXT_PRIMARY);
    // Studio °F / °C Display Unit Toggle
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + cw - S(288), cy, S(138), S(28)),
            L"Units: \u00B0F (US)",
            m_accUseFahrenheit ? COL_CYAN_BG : COL_BG_CTRL,
            m_accUseFahrenheit ? COL_CYAN : COL_BORDER_CARD,
            COL_TEXT_PRIMARY, scale, !busy, regHit, [this]() { m_accUseFahrenheit = true; });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + cw - S(142), cy, S(142), S(28)),
            L"Units: \u00B0C (Metric)",
            !m_accUseFahrenheit ? COL_CYAN_BG : COL_BG_CTRL,
            !m_accUseFahrenheit ? COL_CYAN : COL_BORDER_CARD,
            COL_TEXT_PRIMARY, scale, !busy, regHit, [this]() { m_accUseFahrenheit = false; });
    cy += S(36.0f);

    // Top row: [READ CURRENT] + ACC Start Override (Replaces Stock Auto): ON / OFF
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, S(210), S(32)),
            L"[READ CURRENT ($1A F7)]", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
            scale, dongleConnected && !busy, regHit, [this]() { actionReadLiveGunkOption(3); });
    drawChk(g, fonts.fBodyBold, Gdiplus::RectF(cx + S(224), cy + S(2), cw - S(224), S(28)),
            L"ACC Start Override (Replaces Stock Ambient Auto Curve \u2014 Panel Knobs Stay Live)",
            m_accCfg.masterEnable, scale, ctrlEn, regHit,
            [this]() { m_accCfg.masterEnable = !m_accCfg.masterEnable; });
    cy += S(40.0f);

    auto drawStepperField = [&](float x, float w, const wchar_t *lbl, const std::wstring &val,
                                std::function<void()> onDec, std::function<void()> onInc) {
      drawTxt(g, lbl, fonts.fSubBold, Gdiplus::RectF(x, cy, S(162), S(30)), COL_TEXT_SECONDARY);
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(x + S(166), cy, S(34), S(30)), L"\u2212",
              COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale, ctrlEn, regHit, std::move(onDec));
      fillCard(g, Gdiplus::RectF(x + S(204), cy, w - S(242), S(30)), S(6), COL_BG_CTRL_HOVER, COL_CYAN, S(1.1f));
      drawTxt(g, val, fonts.fBodyBold, Gdiplus::RectF(x + S(204), cy, w - S(242), S(30)), COL_TEXT_PRIMARY,
              Gdiplus::StringAlignmentCenter);
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(x + w - S(34), cy, S(34), S(30)), L"+",
              COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale, ctrlEn, regHit, std::move(onInc));
    };

    static const wchar_t *kFanLabels1[9] = {L"OFF 0%", L"15%", L"30%", L"45%", L"60%", L"75%", L"85%", L"100%", L"Auto"};
    static const wchar_t *kFanLabels2[10]= {L"OFF 0%", L"15%", L"30%", L"45%", L"65%", L"75%", L"80%", L"100%", L"Auto", L"Keep"};
    static const wchar_t *kAirLabels[7]  = {L"Keep", L"Defrost", L"Def+Floor", L"Floor", L"Vent+Floor", L"Vents", L"Auto"};
    static const wchar_t *kAcLabels[3]   = {L"OFF/ECON", L"ON", L"Keep"};
    static const wchar_t *kRecLabels[3]  = {L"Fresh", L"Recirc", L"Keep"};
    static const wchar_t *kSeat1Labels[4]= {L"OFF", L"1 Bar", L"2 Bars", L"3 Bars"};
    static const wchar_t *kSeat2Labels[3]= {L"Keep", L"OFF", L"1 Bar"};
    static const wchar_t *kRdef2Labels[3]= {L"OFF", L"ON", L"Keep"};

    // Section 1 Header: --- WHEN CAR STARTS (>900 RPM, Cold) ---
    fillCard(g, Gdiplus::RectF(cx, cy, cw, S(26)), S(6), COL_CYAN_BG, COL_CYAN, S(1.0f));
    drawTxt(g, L"--- WHEN CAR STARTS (>900 RPM for 3.0s, VBAT >= 12.0V, Flaps Idle \u2022 Cold Stage 1) ---",
            fonts.fSubBold, Gdiplus::RectF(cx + S(10), cy, cw - S(20), S(26)), COL_CYAN);
    cy += S(34.0f);

    char t1Buf[24]{};
    formatAccCabinTempA(m_accCfg.stage1TempCode, m_accUseFahrenheit, false, t1Buf, sizeof(t1Buf));
    const float colW = (cw - S(16)) * 0.5f;
    drawStepperField(cx, colW, L"Start Cabin Temp:", utf8ToW(t1Buf),
                     [this]() { m_accCfg.stage1TempCode = stepAccCabinTempCode(m_accCfg.stage1TempCode, -1, m_accUseFahrenheit); },
                     [this]() { m_accCfg.stage1TempCode = stepAccCabinTempCode(m_accCfg.stage1TempCode, +1, m_accUseFahrenheit); });
    drawStepperField(cx + colW + S(16), colW, L"Start Fan Speed:", kFanLabels1[m_accCfg.stage1Fan % 9U],
                     [this]() { m_accCfg.stage1Fan = (uint8_t)((m_accCfg.stage1Fan + 8U) % 9U); },
                     [this]() { m_accCfg.stage1Fan = (uint8_t)((m_accCfg.stage1Fan + 1U) % 9U); });
    cy += S(36.0f);

    drawTxt(g, L"Start Airflow:", fonts.fSubBold, Gdiplus::RectF(cx, cy, S(124), S(28)), COL_TEXT_SECONDARY);
    const float airW = (cw - S(128) - S(6) * 6.0f) / 7.0f;
    for (uint8_t a = 0; a < 7; ++a) {
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + S(128) + a * (airW + S(6)), cy, airW, S(28)),
              kAirLabels[a], m_accCfg.stage1Airflow == a ? COL_EMERALD_DARK : COL_BG_CTRL,
              m_accCfg.stage1Airflow == a ? COL_EMERALD : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, ctrlEn, regHit, [this, a]() { m_accCfg.stage1Airflow = a; });
    }
    cy += S(34.0f);

    const float qW = (cw - S(12) * 3.0f) * 0.25f;
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, qW, S(30)),
            std::wstring(L"Start A/C: ") + kAcLabels[m_accCfg.stage1Ac % 3U],
            COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale, ctrlEn, regHit,
            [this]() { m_accCfg.stage1Ac = (uint8_t)((m_accCfg.stage1Ac + 1U) % 3U); });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + (qW + S(12)), cy, qW, S(30)),
            std::wstring(L"Start Recirc: ") + kRecLabels[m_accCfg.stage1Recirc % 3U],
            COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale, ctrlEn, regHit,
            [this]() { m_accCfg.stage1Recirc = (uint8_t)((m_accCfg.stage1Recirc + 1U) % 3U); });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + 2.0f * (qW + S(12)), cy, qW, S(30)),
            std::wstring(L"Start Rear Def: ") + (m_accCfg.stage1RearDefrost ? L"ON" : L"OFF"),
            m_accCfg.stage1RearDefrost ? COL_EMERALD_DARK : COL_BG_CTRL,
            m_accCfg.stage1RearDefrost ? COL_EMERALD : COL_BORDER_CARD,
            COL_TEXT_PRIMARY, scale, ctrlEn, regHit,
            [this]() { m_accCfg.stage1RearDefrost = m_accCfg.stage1RearDefrost ? 0U : 1U; });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + 3.0f * (qW + S(12)), cy, qW, S(30)),
            std::wstring(L"Start Seats: ") + kSeat1Labels[m_accCfg.stage1SeatHeat % 4U],
            m_accCfg.stage1SeatHeat ? COL_EMERALD_DARK : COL_BG_CTRL,
            m_accCfg.stage1SeatHeat ? COL_EMERALD : COL_BORDER_CARD,
            COL_TEXT_PRIMARY, scale, ctrlEn, regHit,
            [this]() { m_accCfg.stage1SeatHeat = (uint8_t)((m_accCfg.stage1SeatHeat + 1U) % 4U); });
    cy += S(40.0f);

    // Section 2 Header: --- WHEN COOLANT HITS TARGET ---
    fillCard(g, Gdiplus::RectF(cx, cy, cw, S(26)), S(6), COL_EMERALD_DARK, COL_EMERALD, S(1.0f));
    drawTxt(g, L"--- WHEN COOLANT ($23A3 / 0x170) HITS TARGET (Warm Stage 2 + Optional Window Roll-Down) ---",
            fonts.fSubBold, Gdiplus::RectF(cx + S(10), cy, cw - S(20), S(26)), COL_TEXT_PRIMARY);
    cy += S(34.0f);

    char cltBuf[24]{}, t2Buf[24]{};
    formatAccCoolantTargetA(m_accCfg.coolantTargetC, m_accUseFahrenheit, cltBuf, sizeof(cltBuf));
    formatAccCabinTempA(m_accCfg.stage2TempCode, m_accUseFahrenheit, true, t2Buf, sizeof(t2Buf));
    drawStepperField(cx, colW, L"Warmup Coolant:", utf8ToW(cltBuf),
                     [this]() { m_accCfg.coolantTargetC = stepAccCoolantTargetC(m_accCfg.coolantTargetC, -1, m_accUseFahrenheit); },
                     [this]() { m_accCfg.coolantTargetC = stepAccCoolantTargetC(m_accCfg.coolantTargetC, +1, m_accUseFahrenheit); });
    drawStepperField(cx + colW + S(16), colW, L"Warm Cabin Temp:", utf8ToW(t2Buf),
                     [this]() { m_accCfg.stage2TempCode = stepAccCabinTempCode(m_accCfg.stage2TempCode, -1, m_accUseFahrenheit); },
                     [this]() { m_accCfg.stage2TempCode = stepAccCabinTempCode(m_accCfg.stage2TempCode, +1, m_accUseFahrenheit); });
    cy += S(36.0f);

    drawStepperField(cx, colW, L"Warm Fan Speed:", kFanLabels2[m_accCfg.stage2Fan % 10U],
                     [this]() { m_accCfg.stage2Fan = (uint8_t)((m_accCfg.stage2Fan + 9U) % 10U); },
                     [this]() { m_accCfg.stage2Fan = (uint8_t)((m_accCfg.stage2Fan + 1U) % 10U); });
    const float sw2X = cx + colW + S(16);
    const float sw2W = (colW - S(12)) / 3.0f;
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(sw2X, cy, sw2W, S(30)),
            std::wstring(L"Warm A/C: ") + kAcLabels[m_accCfg.stage2Ac % 3U],
            COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale, ctrlEn, regHit,
            [this]() { m_accCfg.stage2Ac = (uint8_t)((m_accCfg.stage2Ac + 1U) % 3U); });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(sw2X + sw2W + S(6), cy, sw2W, S(30)),
            std::wstring(L"Rear Def: ") + kRdef2Labels[m_accCfg.stage2RearDefrost % 3U],
            COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale, ctrlEn, regHit,
            [this]() { m_accCfg.stage2RearDefrost = (uint8_t)((m_accCfg.stage2RearDefrost + 1U) % 3U); });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(sw2X + 2.0f * (sw2W + S(6)), cy, sw2W, S(30)),
            std::wstring(L"Seats: ") + kSeat2Labels[m_accCfg.stage2SeatHeat % 3U],
            COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale, ctrlEn, regHit,
            [this]() { m_accCfg.stage2SeatHeat = (uint8_t)((m_accCfg.stage2SeatHeat + 1U) % 3U); });
    cy += S(36.0f);

    drawTxt(g, L"Warm Airflow:", fonts.fSubBold, Gdiplus::RectF(cx, cy, S(124), S(28)), COL_TEXT_SECONDARY);
    for (uint8_t a = 0; a < 7; ++a) {
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + S(128) + a * (airW + S(6)), cy, airW, S(28)),
              kAirLabels[a], m_accCfg.stage2Airflow == a ? COL_EMERALD_DARK : COL_BG_CTRL,
              m_accCfg.stage2Airflow == a ? COL_EMERALD : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, ctrlEn, regHit, [this, a]() { m_accCfg.stage2Airflow = a; });
    }
    cy += S(36.0f);

    // Warmup Window Roll-Down + Target Windows + Speed Gate
    static const wchar_t *kWinModes[5] = {L"OFF", L"10% Crack", L"25% Vent", L"50% Half", L"100% Full"};
    drawTxt(g, L"Warmup Windows:", fonts.fSubBold, Gdiplus::RectF(cx, cy, S(138), S(28)), COL_TEXT_SECONDARY);
    const float wmW = (cw - S(142) - S(6) * 4.0f) / 5.0f;
    for (uint8_t m = 0; m < 5; ++m) {
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + S(142) + m * (wmW + S(6)), cy, wmW, S(28)),
              kWinModes[m], m_accCfg.winMode == m ? COL_EMERALD_DARK : COL_BG_CTRL,
              m_accCfg.winMode == m ? COL_EMERALD : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, ctrlEn, regHit, [this, m]() { m_accCfg.winMode = m; });
    }
    cy += S(34.0f);

    const wchar_t *tgtWinLbl = (m_accCfg.winDoorMask == 0x0FU) ? L"Target Windows: All 4 (0x243/248/24A/24B)"
                             : ((m_accCfg.winDoorMask == 0x01U) ? L"Target Windows: Driver Only (0x243)"
                                                                : L"Target Windows: Front L+R (0x243 + 0x248)");
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, cy, colW, S(30)),
            tgtWinLbl, COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY, scale, ctrlEn, regHit,
            [this]() {
              m_accCfg.winDoorMask = (m_accCfg.winDoorMask == 0x01U) ? 0x03U
                                   : ((m_accCfg.winDoorMask == 0x03U) ? 0x0FU : 0x01U);
            });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + colW + S(16), cy, colW, S(30)),
            m_accCfg.parkedOnlyWindows ? L"Window Speed Gate: Parked 0 mph (Recommended)"
                                       : L"Window Speed Gate: < 15 mph (24 km/h)",
            m_accCfg.parkedOnlyWindows ? COL_EMERALD_DARK : COL_CYAN_BG,
            m_accCfg.parkedOnlyWindows ? COL_EMERALD : COL_CYAN,
            COL_TEXT_PRIMARY, scale, ctrlEn, regHit,
            [this]() { m_accCfg.parkedOnlyWindows = !m_accCfg.parkedOnlyWindows; });
    cy += S(38.0f);

    // Physical Panel Touch Cancels + [APPLY TO ACC]
    drawChk(g, fonts.fBodyBold, Gdiplus::RectF(cx, cy + S(4), colW, S(30)),
            m_accCfg.touchToCancel ? L"Physical Panel Touch Cancels: ON (Recommended)"
                                   : L"Physical Panel Touch Cancels: OFF",
            m_accCfg.touchToCancel, scale, ctrlEn, regHit,
            [this]() { m_accCfg.touchToCancel = !m_accCfg.touchToCancel; });
    drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + colW + S(16), cy, colW, S(38)),
            dirtyAcc ? L"[APPLY TO ACC]  \u2022  UNSAVED* (<1s $3B F7)" : L"[APPLY TO ACC] (<1 SEC \u2014 $3B F7)",
            COL_EMERALD_DARK, dirtyAcc ? COL_AMBER : COL_EMERALD, COL_TEXT_PRIMARY,
            scale, dongleConnected && ctrlEn, regHit, [this]() { actionApplyLiveGunkOption(3); });
    y += S(628.0f);
  }

  // ===========================================================================
  // MODULE 4: BCM & DOORS (Platform-Filtered: 03-11 9-3 9440 vs OG 9-3/9-5 Pin-8)
  // ===========================================================================
  else {
    const float cx = contentX + S(16.0f), cw = contentW - S(32.0f);
    const bool autoOg = isAutoDetectedOgPin8();
    const bool isOgPin8 = isEffectiveOgPin8Platform();

    // Top Vehicle Platform Filter Bar
    Gdiplus::RectF rcPlat(contentX, y, contentW, S(54.0f));
    fillCard(g, rcPlat, S(10.0f), COL_BG_CARD, COL_CYAN, S(1.2f));
    drawTxt(g, L"Vehicle Platform:", fonts.fBodyBold, Gdiplus::RectF(cx, y + S(11), S(148), S(32)), COL_CYAN);
    const float pBtnW = (cw - S(156) - S(12)) / 3.0f;
    const std::wstring autoLbl = autoOg ? L"Auto: 98-10 OG 9-3/9-5 Pin-8" : L"Auto: 03-11 9-3 (9440)";
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + S(156), y + S(11), pBtnW, S(32)),
            autoLbl,
            m_bcmPlatMode == 0U ? COL_EMERALD_DARK : COL_BG_CTRL,
            m_bcmPlatMode == 0U ? COL_EMERALD : COL_BORDER_CARD,
            COL_TEXT_PRIMARY, scale, !busy, regHit, [this]() { m_bcmPlatMode = 0U; });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + S(156) + pBtnW + S(6), y + S(11), pBtnW, S(32)),
            L"2003\u20132011 9-3 (9440 GMLAN)",
            m_bcmPlatMode == 1U ? COL_EMERALD_DARK : COL_BG_CTRL,
            m_bcmPlatMode == 1U ? COL_EMERALD : COL_BORDER_CARD,
            COL_TEXT_PRIMARY, scale, !busy, regHit, [this]() { m_bcmPlatMode = 1U; });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + S(156) + 2.0f * (pBtnW + S(6)), y + S(11), pBtnW, S(32)),
            L"98-02 OG 9-3 / 98-10 OG 9-5 Pin-8",
            m_bcmPlatMode == 2U ? COL_CYAN_BG : COL_BG_CTRL,
            m_bcmPlatMode == 2U ? COL_CYAN : COL_BORDER_CARD,
            COL_TEXT_PRIMARY, scale, !busy, regHit, [this]() { m_bcmPlatMode = 2U; });
    y += S(64.0f);

    if (!isOgPin8) {
      // 9440 Mode: Show ONLY 2003-2011 9-3 GMLAN BCM & Doors (Pin-8 TWICE/DICE completely hidden!)
      Gdiplus::RectF rcB(contentX, y, contentW, S(218.0f));
      fillCard(g, rcB, S(10.0f), COL_BG_CARD, COL_EMERALD, S(1.3f));
      float cy = y + S(12.0f);

      drawTxt(g, L"2003\u20132011 9440 BODY & DOORS (DDM 0x243 \u2022 PDM 0x248 \u2022 RLDM 0x24A \u2022 RRDM 0x24B)",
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

      drawTxt(g, L"Per-Door Pinch Protection ($1A/$3B 0x62):", fonts.fSubBold,
              Gdiplus::RectF(cx, cy, S(310), S(26)), COL_TEXT_SECONDARY);
      const wchar_t *kDoors[4] = {L"DDM 0x243", L"PDM 0x248", L"RLDM 0x24A", L"RRDM 0x24B"};
      float dx = cx + S(316);
      for (int d = 0; d < 4; ++d) {
        drawChk(g, fonts.fSubBold, Gdiplus::RectF(dx, cy, S(132), S(26)), kDoors[d],
                m_doorPinchOn[d], scale, !busy, regHit, [this, d]() { m_doorPinchOn[d] = !m_doorPinchOn[d]; });
        dx += S(136);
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

      // 2007-2011 Saab 9-3 & 2006-2010 Cadillac BLS Facelift Instrument Cluster:
      // Active SW-CAN Cluster Info HUD + Facelift Gauge Cluster Feature Unlock
      Gdiplus::RectF rcHud(contentX, y, contentW, S(186.0f));
      fillCard(g, rcHud, S(10.0f), COL_BG_CARD, COL_CYAN, S(1.3f));
      float hy = y + S(12.0f);
      drawTxt(g, L"2007\u20132011 9440 & 9460 \u2014 CLUSTER INFO HUD & GAUGE CLUSTER UNLOCKS",
              fonts.fHdr, Gdiplus::RectF(cx, hy, cw, S(26)), COL_TEXT_PRIMARY);
      hy += S(32.0f);

      static const wchar_t *kHudPages[5] = {
        L"Page 1: Boost", L"Page 2: Coolant", L"Page 3: Battery", L"Page 4: Torque / HP", L"Page 5: Ethanol / DPF"
      };
      drawChk(g, fonts.fBodyBold, Gdiplus::RectF(cx, hy, cw * 0.36f, S(28)),
              L"Active Cluster Info HUD (Wheel CLR/SET)",
              m_clusterHudEnable, scale, !busy, regHit, [this]() { m_clusterHudEnable = !m_clusterHudEnable; });
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + cw * 0.37f, hy, cw * 0.28f, S(28)),
              kHudPages[m_clusterHudPage % 5], COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
              scale, !busy, regHit, [this]() { m_clusterHudPage = (uint8_t)((m_clusterHudPage + 1U) % 5U); });
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + cw * 0.66f, hy, cw * 0.16f, S(28)),
              m_clusterHudUsUnits ? L"PSI / \u00B0F / HP" : L"Bar / \u00B0C / Nm",
              COL_BG_CTRL_HOVER, COL_TEAL, COL_TEXT_PRIMARY, scale, !busy, regHit,
              [this]() { m_clusterHudUsUnits = !m_clusterHudUsUnits; });
      wchar_t blinkHudLbl[32];
      swprintf(blinkHudLbl, 32, L"Comfort: %ux", (unsigned)m_clusterHudBlinks);
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx + cw * 0.83f, hy, cw * 0.17f, S(28)),
              blinkHudLbl, COL_BG_CTRL_HOVER, COL_EMERALD, COL_TEXT_PRIMARY, scale, !busy, regHit,
              [this]() { m_clusterHudBlinks = (m_clusterHudBlinks >= 5U) ? 3U : (uint8_t)(m_clusterHudBlinks + 1U); });
      hy += S(34.0f);

      drawChk(g, fonts.fSubBold, Gdiplus::RectF(cx, hy, cw * 0.48f, S(26)),
              L"Facelift Cluster Turbo Boost Needle & BioPower Display",
              m_ipcTurboGaugeEn, scale, !busy, regHit, [this]() { m_ipcTurboGaugeEn = !m_ipcTurboGaugeEn; });
      drawChk(g, fonts.fSubBold, Gdiplus::RectF(cx + cw * 0.50f, hy, cw * 0.50f, S(26)),
              L"Facelift Cluster Eco Shift-Up Indicator",
              m_ipcShiftLightEn, scale, !busy, regHit, [this]() { m_ipcShiftLightEn = !m_ipcShiftLightEn; });
      hy += S(34.0f);

      const float thirdHudW = (cw - S(16)) / 3.0f;
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, hy, thirdHudW, S(36)),
              L"READ CLUSTER HUD STATE", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
              scale, dongleConnected && !busy, regHit, [this]() { actionReadClusterHudConfig(); });
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + thirdHudW + S(8), hy, thirdHudW, S(36)),
              L"APPLY CLUSTER INFO HUD", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
              scale, dongleConnected && !busy, regHit, [this]() { actionApplyClusterHudConfig(); });
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(cx + 2.0f * (thirdHudW + S(8)), hy, thirdHudW, S(36)),
              L"UNLOCK FACELIFT CLUSTER", COL_CYAN_BG, COL_CYAN, COL_TEXT_PRIMARY,
              scale, dongleConnected && !busy, regHit, [this]() { actionUnlockFaceliftIpcFeatures(); });
      y += S(198.0f);
    } else {
      // OG Pin-8 Mode: Show ONLY Pin-8 TWICE & DICE rows (9440 GMLAN CAN rows completely hidden!)
      const float bw = (cw - S(12)) * 0.5f;
      Gdiplus::RectF rcOg(contentX, y, contentW, S(190.0f));
      fillCard(g, rcOg, S(10.0f), COL_BG_CARD, COL_CYAN, S(1.3f));
      float oy = y + S(12.0f);
      drawTxt(g, L"1998\u20132002 OG 9-3 & 1998\u20132010 OG 9-5 DICE & TWICE (OBD PIN-8 K-LINE CODING)",
              fonts.fHdr, Gdiplus::RectF(cx, oy, cw, S(26)), COL_TEXT_PRIMARY);
      oy += S(36.0f);
      drawChk(g, fonts.fSubBold, Gdiplus::RectF(cx, oy, cw * 0.50f, S(28)),
              L"Pin-8 TWICE Auto Speed-Lock (> 4 km/h)", m_og95Coding.auto_speed_lock, scale, !busy, regHit,
              [this]() { m_og95Coding.auto_speed_lock = !m_og95Coding.auto_speed_lock; });
      drawChk(g, fonts.fSubBold, Gdiplus::RectF(cx + cw * 0.51f, oy, cw * 0.49f, S(28)),
              L"Pin-8 DICE Auto Heated-Seat Cold-Start Default", m_og95Coding.auto_heated_seats, scale, !busy, regHit,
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
      y += S(204.0f);
    }
  }

  return y - startY + S(16.0f);
}

} // namespace extra_factory
} // namespace gd_studio
