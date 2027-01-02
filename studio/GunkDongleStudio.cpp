/*
 * ============================================================================
 *  GunkDongleStudio(TM) v2.2.0 - Standalone Four-Page Windows Companion App
 *  Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 *  SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 * ============================================================================
 *  - Native static C++17 Win32 + GDI+ (Per-Monitor High-DPI V2, dark DWM bar,
 *    multi-size .ico, single-instance wake-up, WM_DEVICECHANGE hotplug, tray)
 *  - Dual Automatic COM Port Yielding:
 *      1. Cooperative J2534 Preemption via Local\GunkDongleYieldComPort (<25ms)
 *      2. Smart Auto-Yield When Unfocused / Minimized ([x] Auto-Yield COM)
 *  - Page 1: Dongle & Setup (Collapsible Accordions: LED Theme, Wireless, Cable Tester)
 *  - Page 2: ACC On / Comfort Blinks (2003–2006 Saab 9-3 Vehicle Features)
 *  - Page 3: Commercial Windows App + J2534 + ISO 22900-2 MVCI D-PDU (GunkDongleDPDU.dll)
 *            Installer, Saab Pin 7/8 Routing, GPIO0 220k/15k VBAT Presets & C6 Updater
 *  - Page 4: TCM Suite — AW55-50SN 3D Surface / Heatmap / 2D Shift Editor, Live $23
 *            Reader, Offline Local-Install Security Vault & Unplug-Safe SH7055 Flasher
 * ============================================================================
 */
#include "suite_edition.h"
#include "gunk68k_vm_core.h"
#include "gunk_virtual_tis.h"
#include "gunk_workspace_prep.h"
#include "studio_backend.h"
#include "studio_cim.h"
#include "studio_diag_sps.h"
#include "studio_extra_factory.h"
#include "studio_globaltis_import.h"
#include "studio_gunk_fw.h"
#include "studio_local_vault_ui.h"
#include "studio_manual.h"
#include "studio_ownerdraw_ui.h"
#include "studio_selftest_v24.h"
#include "studio_sid_custom.h"
#include "studio_tcm.h"

#include <commctrl.h>
#include <commdlg.h>
#include <dbt.h>
#include <dwmapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <windowsx.h>

#include <memory>
#include <sstream>
#include <thread>

using namespace gd_studio;

#include <winhttp.h>
#include "studio_theme_v246.h"

namespace {

STUDIO_USE_ACTIVE_THEME_COLORS();

static constexpr UINT WM_APP_CABLE_PROGRESS  = WM_APP + 11;
static constexpr UINT WM_APP_CABLE_FINISHED  = WM_APP + 12;
static constexpr UINT WM_APP_FLASH_PROGRESS  = WM_APP + 13;
static constexpr UINT WM_APP_FLASH_FINISHED  = WM_APP + 14;
static constexpr UINT WM_APP_YIELDED_J2534         = WM_APP + 15;
static constexpr UINT WM_APP_J2534_FINISHED        = WM_APP + 16;
static constexpr UINT WM_APP_TRAY_ICON             = WM_APP + 17;
static constexpr UINT WM_APP_STARTUP_DRIVER_PROMPT = WM_APP + 18;
static constexpr UINT WM_APP_DEFERRED_AUTOCONNECT  = WM_APP + 19;
static constexpr UINT WM_APP_CHECK_GITHUB_UPDATE      = WM_APP + 20;
static constexpr UINT WM_APP_GITHUB_UPDATE_FOUND      = WM_APP + 21;
static constexpr UINT WM_APP_GITHUB_UPDATE_DOWNLOADED = WM_APP + 22;
static constexpr UINT WM_APP_GUNK68K_FINISHED         = WM_APP + 23;
static constexpr UINT WM_APP_FIRST_LAUNCH_VAULT       = WM_APP + 24;
static constexpr UINT WM_APP_AUTO_PROV_P4_DONE        = WM_APP + 25;

static constexpr int kStudioVerMajor = 3;
static constexpr int kStudioVerMinor = 0;
static constexpr int kStudioVerPatch = 0;

struct GithubReleaseUpdateInfo {
  std::wstring tag;
  std::wstring asset_name;
  std::wstring download_url;
  bool         is_setup_installer = false;
  int          ver_major          = 0;
  int          ver_minor          = 0;
  int          ver_patch          = 0;
};

struct GithubDownloadedUpdate {
  bool         ok                 = false;
  bool         is_setup_installer = false;
  std::wstring tag;
  std::wstring local_path;
  std::wstring error_msg;
};

enum StudioPageIdx : int {
  PAGE_GUNK_FW       = 0, // Tab 1: Gunk Modules
  PAGE_EXTRA_FACTORY = 1, // Tab 2: Extra Factory Options
  PAGE_TCM_SUITE     = 2, // Tab 3: TCM Editor
  PAGE_CIM_SUITE     = 3, // Tab 4: CIM & Keys
  PAGE_DIAG_SPS      = 4, // Tab 5: Diagnostics
  PAGE_LOCAL_VAULT   = 5, // Tab 6: Setup & Handheld (Handheld, P4 Flasher & Local Vault)
  PAGE_DONGLE_SETUP  = 6, // Tab 6 Sub-View: Dongle TX/RX LEDs & BLE
  PAGE_DRIVERS_FW    = 7, // Tab 6 Sub-View: 1-Click Drivers & C6 FW
  PAGE_MANUAL_GUIDE  = 8, // Tab 6 Sub-View: Crash-Proof User Manual
  PAGE_SID_CUSTOM    = 9, // Tab 6 Sub-View: Custom SID
  PAGE_GUNK68K_LIVE  = 10,// Embedded Live 32 MB Gunk68K Card Emulator View
  PAGE_COUNT         = 11
};

static constexpr const wchar_t *kSingleInstanceMutexW = L"Local\\SandersonTech_GunkDongleStudio_SingleInstance";
static constexpr const wchar_t *kActivateMsgNameW     = L"WM_GUNKDONGLESTUDIO_ACTIVATE";
static UINT g_wmActivateInstance = 0;

static constexpr UINT_PTR TIMER_TELEM_POLL   = 1;
static constexpr UINT_PTR TIMER_SCREENSHOT   = 2;
static constexpr UINT_PTR TIMER_GUNK68K_VFD  = 3;

enum YieldBannerState : int {
  YIELD_NONE            = 0,
  YIELD_TO_J2534        = 1,
  YIELD_UNFOCUSED_FREE  = 2,
  YIELD_PORT_BUSY_OTHER = 3,
};

struct HitRegion {
  int             id = 0;
  Gdiplus::RectF  rc;
  bool            in_header = false;
  std::function<void()> onClick;
};

enum HitId : int {
  HIT_NONE             = 0,
  HIT_BRIGHT_SLIDER    = 5001,
  HIT_SCROLL_THUMB     = 5002,
  HIT_HEX_INPUT        = 5003,
  HIT_FASTINIT_INPUT   = 5004,
  HIT_CUSTOM_R1_INPUT  = 5005,
  HIT_CUSTOM_R2_INPUT  = 5006,
  HIT_TXRX_HEX_INPUT   = 5007,
};

static const wchar_t *kProtoSlotNames[8] = {
  L"1. Native COBS (USB-C)",
  L"2. Native COBS / ELM (BLE)",
  L"3. SAE J2534 Pass-Thru",
  L"4. Lawicel SLCAN",
  L"5. ELM327 / STN1170",
  L"6. SavvyCAN GVRET",
  L"7. ISO 9141 / KWP K-Line",
  L"8. Raw CAN Passthrough",
};

struct StudioState {
  HWND                      hwnd           = nullptr;
  UINT                      dpi            = 96;
  float                     scale          = 1.0f;

  // Windows System Font (Bahnschrift -> Consolas -> Segoe UI fallback; zero raw .ttf redistribution)
  std::unique_ptr<Gdiplus::FontFamily> fontFamily;
  std::wstring              loadedFontName = L"Bahnschrift";

  // 6-Tab Navigation, Accordion & Scroll State
  int                       activePage             = PAGE_GUNK_FW;
  int                       prevPageBeforeGunk68k  = PAGE_GUNK_FW;
  float                     mouseCanvasX           = -100.0f;
  float                     mouseCanvasY           = -100.0f;
  std::atomic<bool>         p4AutoProvInFlight{false};
  std::wstring              lastAutoProvP4Com;
  float                     scrollY           = 0.0f;
  float                     maxScrollY        = 0.0f;
  float                     headerHeightPx    = 190.0f;
  bool                      p1LedExpanded     = false;
  bool                      p1BleExpanded     = false;
  bool                      p1CableExpanded   = false;
  bool                      protoExpanded     = false;
  bool                      p5DiagExpanded    = false;
  bool                      p5KlineExpanded   = false;
  bool                      p5VbatExpanded    = false;
  bool                      p5FwExpanded      = false;
  bool                      showTempF         = true;

  // Dual Automatic COM Port Yield & Minimize-to-Tray State
  bool                      autoYieldOnUnfocus = false; // Disabled: manual Connect/Disconnect only
  bool                      minToTray          = true; // Minimize-to-Tray enabled
  bool                      trayIconAdded      = false;
  HICON                     hAppIconBig        = nullptr;
  HICON                     hAppIconSmall      = nullptr;
  bool                      inModalDialog      = false;
  YieldBannerState          yieldState         = YIELD_NONE;
  std::wstring              lastAutoYieldPort;
  HANDLE                    hYieldEvent        = nullptr;
  HANDLE                    hStopYieldThread   = nullptr;
  std::thread               yieldWatchThread;
  std::atomic<bool>         gunk68kRunning{false};
  std::thread               gunk68kWaitThread;
  std::atomic<bool>         updateCheckInFlight{false};
  std::atomic<bool>         updateDownloadInFlight{false};

  // Dragging & Inline Hex Edit State
  bool                      draggingSlider  = false;
  Gdiplus::RectF            sliderTrackRc{};
  bool                      draggingScroll  = false;
  float                     dragScrollGrabY = 0.0f;
  float                     dragScrollInit  = 0.0f;
  Gdiplus::RectF            scrollTrackRc{};
  Gdiplus::RectF            scrollThumbRc{};

  bool                      hexEditing      = false;
  std::wstring              hexEditBuf      = L"0E7A3A";
  bool                      txrxHexEditing  = false;
  std::wstring              txrxHexEditBuf  = L"00C8FF";
  bool                      fastInitEditing = false;
  std::wstring              fastInitEditBuf = L"24:8 28:8 70:8";
  bool                      r1Editing       = false;
  std::wstring              r1EditBuf       = L"220";
  bool                      r2Editing       = false;
  std::wstring              r2EditBuf       = L"15";
  int                       hoverId         = 0;
  int                       nextAutoHitId  = 100;
  std::vector<HitRegion>    hits;

  // COM Ports & Dongle Session
  std::vector<ComPortEntry> ports;
  int                       selectedPortIdx = -1;
  DongleSession             session;
  std::atomic<bool>         busyWorker{false};

  // Cached Hardware Snapshot & Editable Drafts
  bool                      isConnected    = false;
  GunkHelloInfoRsp          hello{};
  GunkDongTelemetryRsp      telem{};
  GdLedConfig               ledDraft{};
  GdBleConfig               bleDraft{};
  GdAutonomousConfig        autoDraft{};
  COLORREF                  customColors[16]{};

  // Cable Tester State
  bool                      cableRunning   = false;
  uint32_t                  cableDone      = 0;
  uint32_t                  cableTotal     = 200;
  CableTestResult           cableRes{};

  // Page 3: Commercial Installer, ISO 22900-2 MVCI D-PDU, Saab K-Line, GPIO0 VBAT & Firmware State
  J2534Status               j2534Status{};
  GunkDpduConfig            dpduDraft{};
  GdVbatCalConfig           vbatCalDraft{15667UL, 0U, 0U, 0U, 0U, 0U};
  int                       vbatPresetIdx  = 0;
  bool                      j2534Testing   = false;
  J2534ProbeResult          j2534Res{};
  bool                      flashRunning   = false;
  int                       flashPct       = 0;
  std::wstring              flashStatus    = L"Ready \u2014 accepts .app.bin (0x10000) or .merged.bin (0x0).";
  std::wstring              stagedFirmwareBinPath;

  // Page 3: AW55-50SN 3D TCM Suite, Reader & Unplug-Safe 64 KB Flasher
  tcm_suite::TcmSuiteController            tcm;
  // Page 4: Saab 9-3 (9440) CIM & Body Suite (93LC66A, Key Marriage, 5-ISK & Anti-Pinch)
  cim_suite::CimSuiteController            cim;
  // Page 5: Dongle-Free Gunk Firmware & <1s Option Tuner ($1A F7 / $3B F7)
  gunk_fw::GunkFirmwareController          gunkFw;
  // Page 6: 18-ECU Saab Dual-Bus Scanner, DTC Reader & All-Module Calibration .zip Flasher
  diag_sps::DiagSpsController              diagSps;
  // Page 7: Offline Local Security Vault & GunkDiag(TM) Handheld Provisioner
  local_vault_ui::LocalVaultUiController   vaultUi;
  // Built-In Gunk Dongle User Manual & Printable HTML Exporter
  manual_ui::ManualGuideController         manualUi;
  // "Module Settings" No-Flash Coding + 1-Click Backup Vault Undo
  extra_factory::ExtraFactoryController    extraFactory;
  // Multi-Era Cluster & SID Configurator
  sid_custom::SidCustomController          sidCustom;

  double                    lastAutoReadCarTryMs = 0.0;

  // Footer Status Banner
  std::wstring              statusMsg      = L"Ready. Select a Gunk Dongle USB-C port or plug in an ESP32-C6.";
  Gdiplus::ARGB             statusColor    = COL_TEXT_SECONDARY;

  // Optional automated screenshot target (--screenshot <path.png> [--page 1..6])
  std::wstring              screenshotPath;
  std::wstring              initCalPath;
  int                       initTcmView       = -1;
  int                       initTcmPreset     = -1;
  float                     initScrollLogical = 0.0f;
  bool                      autoCableForShot  = false;
  bool                      autoJ2534ForShot  = false;
} g_app;

inline bool isAnySuiteWorkerBusy() {
  return g_app.tcm.isWorkerBusy() || g_app.cim.isWorkerBusy() ||
         g_app.gunkFw.isWorkerBusy() || g_app.diagSps.isWorkerBusy() ||
         g_app.extraFactory.isBusy();
}

inline bool isAnySuiteJobOrPauseActive() {
  return g_app.tcm.isJobOrPauseActive() || g_app.cim.isJobOrPauseActive() ||
         g_app.gunkFw.isJobOrPauseActive() || g_app.diagSps.isJobOrPauseActive();
}

inline void pollAllSuiteHotplugWatchers() {
  if (g_app.tcm.isJobOrPauseActive())     g_app.tcm.onHotplugPollTick();
  if (g_app.cim.isJobOrPauseActive())     g_app.cim.onHotplugPollTick();
  if (g_app.gunkFw.isJobOrPauseActive())  g_app.gunkFw.onHotplugPollTick();
  if (g_app.diagSps.isJobOrPauseActive()) g_app.diagSps.onHotplugPollTick();
}

float S(float logicalPx) {
  return logicalPx * g_app.scale;
}

Gdiplus::Color argbToColor(Gdiplus::ARGB c) {
  return Gdiplus::Color(c);
}

Gdiplus::Color rgb24ToColor(uint32_t rgb24, BYTE alpha = 255) {
  return Gdiplus::Color(alpha,
                        (BYTE)((rgb24 >> 16) & 0xFFU),
                        (BYTE)((rgb24 >> 8) & 0xFFU),
                        (BYTE)(rgb24 & 0xFFU));
}

COLORREF rgb24ToColorRef(uint32_t rgb24) {
  return RGB((rgb24 >> 16) & 0xFFU, (rgb24 >> 8) & 0xFFU, rgb24 & 0xFFU);
}

uint32_t colorRefToRgb24(COLORREF cr) {
  return ((uint32_t)GetRValue(cr) << 16) |
         ((uint32_t)GetGValue(cr) << 8) |
         (uint32_t)GetBValue(cr);
}

std::wstring formatHexRgb(uint32_t rgb24) {
  wchar_t buf[16];
  swprintf(buf, 16, L"%06X", (unsigned)(rgb24 & 0x00FFFFFFUL));
  return buf;
}

void setStatus(const std::wstring &msg, Gdiplus::ARGB col = COL_TEXT_SECONDARY) {
  g_app.statusMsg   = msg;
  g_app.statusColor = col;
  if (g_app.hwnd) InvalidateRect(g_app.hwnd, nullptr, FALSE);
}

void loadSystemIcm2Font() {
  static const wchar_t *kCandidates[] = {L"Bahnschrift", L"Consolas", L"Segoe UI"};
  for (const wchar_t *name : kCandidates) {
    auto fam = std::make_unique<Gdiplus::FontFamily>(name);
    if (fam->IsAvailable()) {
      g_app.loadedFontName = name;
      g_app.fontFamily     = std::move(fam);
      return;
    }
  }
  g_app.loadedFontName = L"Sans-Serif";
  g_app.fontFamily.reset(Gdiplus::FontFamily::GenericSansSerif()->Clone());
}

std::unique_ptr<Gdiplus::Font> makeFont(float logicalPx, INT style = Gdiplus::FontStyleRegular) {
  return std::make_unique<Gdiplus::Font>(g_app.fontFamily.get(), S(logicalPx), style, Gdiplus::UnitPixel);
}

void addRoundedRectPath(Gdiplus::GraphicsPath &path, const Gdiplus::RectF &rc, float rad) {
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

void fillRoundRect(Gdiplus::Graphics &g, const Gdiplus::RectF &rc, float rad, Gdiplus::ARGB fillCol,
                   Gdiplus::ARGB borderCol = 0, float borderW = 1.0f) {
  Gdiplus::GraphicsPath path;
  addRoundedRectPath(path, rc, rad);
  if ((fillCol >> 24) != 0) {
    Gdiplus::SolidBrush br(argbToColor(fillCol));
    g.FillPath(&br, &path);
  }
  if ((borderCol >> 24) != 0 && borderW > 0.0f) {
    Gdiplus::Pen pen(argbToColor(borderCol), borderW);
    g.DrawPath(&pen, &path);
  }
}

void drawText(Gdiplus::Graphics &g, const std::wstring &txt, Gdiplus::Font *font,
              const Gdiplus::RectF &rc, Gdiplus::ARGB col,
              Gdiplus::StringAlignment hAlign = Gdiplus::StringAlignmentNear,
              Gdiplus::StringAlignment vAlign = Gdiplus::StringAlignmentCenter,
              bool noWrap = true) {
  Gdiplus::SolidBrush br(argbToColor(col));
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(hAlign);
  fmt.SetLineAlignment(vAlign);
  if (noWrap) {
    fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  }
  g.DrawString(txt.c_str(), -1, font, rc, &fmt, &br);
}

int registerHit(const Gdiplus::RectF &rc, bool inHeader, std::function<void()> fn, int explicitId = 0) {
  HitRegion hr;
  hr.id        = (explicitId != 0) ? explicitId : (++g_app.nextAutoHitId);
  hr.rc        = rc;
  hr.in_header = inHeader;
  hr.onClick   = std::move(fn);
  g_app.hits.push_back(std::move(hr));
  return g_app.hits.back().id;
}

bool drawButton(Gdiplus::Graphics &g, Gdiplus::Font *font, const Gdiplus::RectF &rc,
                const std::wstring &label, Gdiplus::ARGB bgCol, Gdiplus::ARGB borderCol,
                Gdiplus::ARGB textCol, bool inHeader, bool enabled, std::function<void()> onClick) {
  int id = 0;
  if (enabled && onClick) {
    id = registerHit(rc, inHeader, std::move(onClick));
  }
  const bool hovered = enabled && ((id != 0 && g_app.hoverId == id) || theme_v246::isCanvasRectHovered(rc, inHeader));
  Gdiplus::ARGB fill = enabled
      ? (hovered ? theme_v246::computeHoveredFill(bgCol, theme_v246::isStudioThemeLight()) : bgCol)
      : COL_BG_DISABLED;
  fillRoundRect(g, rc, S(7.0f), fill, enabled ? borderCol : COL_BORDER_DISABLED, S(1.2f));
  drawText(g, label, font, rc, enabled ? textCol : COL_TEXT_DISABLED,
           Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
  return hovered;
}

void drawPillToggle(Gdiplus::Graphics &g, Gdiplus::Font *font, const Gdiplus::RectF &rc,
                    bool isOn, bool enabled, std::function<void(bool)> onToggle) {
  const float halfW = rc.Width * 0.5f;
  Gdiplus::RectF rcOff(rc.X, rc.Y, halfW, rc.Height);
  Gdiplus::RectF rcOn(rc.X + halfW, rc.Y, halfW, rc.Height);

  fillRoundRect(g, rc, S(8.0f), enabled ? COL_BG_CTRL : COL_BG_DISABLED,
                enabled ? COL_BORDER_CARD : COL_BORDER_DISABLED, S(1.2f));

  if (!isOn) {
    Gdiplus::RectF inner(rcOff.X + S(2), rcOff.Y + S(2), rcOff.Width - S(4), rcOff.Height - S(4));
    fillRoundRect(g, inner, S(6.0f), enabled ? COL_BG_CTRL_HOVER : COL_BG_DISABLED,
                  enabled ? COL_BORDER_CARD : COL_BORDER_DISABLED, S(1.0f));
  } else {
    Gdiplus::RectF inner(rcOn.X + S(2), rcOn.Y + S(2), rcOn.Width - S(4), rcOn.Height - S(4));
    fillRoundRect(g, inner, S(6.0f), enabled ? COL_EMERALD_DARK : COL_BG_DISABLED,
                  enabled ? COL_EMERALD : COL_BORDER_DISABLED, S(1.2f));
  }

  drawText(g, L"OFF", font, rcOff, !enabled ? COL_TEXT_DISABLED : (!isOn ? COL_TEXT_PRIMARY : COL_TEXT_MUTED),
           Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
  drawText(g, L"ON", font, rcOn, !enabled ? COL_TEXT_DISABLED : (isOn ? COL_TEXT_PRIMARY : COL_TEXT_MUTED),
           Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);

  if (enabled && onToggle) {
    registerHit(rcOff, false, [onToggle]() { onToggle(false); });
    registerHit(rcOn,  false, [onToggle]() { onToggle(true); });
  }
}

void drawSegmentedSelector(Gdiplus::Graphics &g, Gdiplus::Font *font, const Gdiplus::RectF &rc,
                           const std::vector<std::wstring> &items, int activeIdx,
                           std::function<void(int)> onSelect) {
  fillRoundRect(g, rc, S(8.0f), COL_BG_CTRL, COL_BORDER_CARD, S(1.2f));
  if (items.empty()) return;
  const float segW = rc.Width / (float)items.size();
  for (size_t i = 0; i < items.size(); ++i) {
    Gdiplus::RectF seg(rc.X + segW * (float)i, rc.Y, segW, rc.Height);
    if ((int)i == activeIdx) {
      Gdiplus::RectF inner(seg.X + S(2), seg.Y + S(2), seg.Width - S(4), seg.Height - S(4));
      fillRoundRect(g, inner, S(6.0f), COL_EMERALD_DARK, COL_EMERALD, S(1.2f));
    }
    drawText(g, items[i], font, seg, ((int)i == activeIdx) ? COL_TEXT_PRIMARY : COL_TEXT_SECONDARY,
             Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
    if (onSelect) {
      const int idx = (int)i;
      registerHit(seg, false, [onSelect, idx]() { onSelect(idx); });
    }
  }
}

void drawStepperControl(Gdiplus::Graphics &g, Gdiplus::Font *font, const Gdiplus::RectF &rc,
                        const std::wstring &valText, std::function<void()> onDec,
                        std::function<void()> onInc, bool enabled = true) {
  const float btnW = S(46.0f);
  Gdiplus::RectF rcMinus(rc.X, rc.Y, btnW, rc.Height);
  Gdiplus::RectF rcVal(rc.X + btnW + S(6), rc.Y, rc.Width - (btnW * 2.0f) - S(12), rc.Height);
  Gdiplus::RectF rcPlus(rc.X + rc.Width - btnW, rc.Y, btnW, rc.Height);

  drawButton(g, font, rcMinus, L"\u2212", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, false, enabled, std::move(onDec));
  fillRoundRect(g, rcVal, S(7.0f), COL_BG_CTRL, COL_BORDER_SUBTLE, S(1.0f));
  drawText(g, valText, font, rcVal, enabled ? COL_TEXT_PRIMARY : COL_TEXT_MUTED,
           Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
  drawButton(g, font, rcPlus, L"+", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, false, enabled, std::move(onInc));
}

// ============================================================================
// Actions, Cooperative J2534 Preemption & Auto-Yield Synchronization
// ============================================================================
void refreshPortsList(bool autoSelect = true, uint32_t bleScanMs = 0U) {
  std::wstring prevPort = (g_app.selectedPortIdx >= 0 && g_app.selectedPortIdx < (int)g_app.ports.size())
                              ? g_app.ports[(size_t)g_app.selectedPortIdx].port
                              : L"";
  g_app.ports = enumerateDongleEndpoints(bleScanMs);
  g_app.selectedPortIdx = -1;

  if (!prevPort.empty()) {
    for (size_t i = 0; i < g_app.ports.size(); ++i) {
      if (_wcsicmp(g_app.ports[i].port.c_str(), prevPort.c_str()) == 0) {
        g_app.selectedPortIdx = (int)i;
        break;
      }
    }
  }
  if (g_app.selectedPortIdx < 0 && autoSelect && !g_app.ports.empty()) {
    g_app.selectedPortIdx = 0;
  }
}

struct VbatPresetOption {
  const wchar_t *label;
  uint32_t       r1_kohm;
  uint32_t       r2_kohm;
  uint32_t       ratio_milli;
};

static const VbatPresetOption kVbatPresets[8] = {
  {L"220k/15k [15.67x Official Default]", 220UL, 15UL, 15667UL},
  {L"220k/18k [13.22x]",                  220UL, 18UL, 13222UL},
  {L"220k/10k [23.00x]",                  220UL, 10UL, 23000UL},
  {L"200k/10k [21.00x]",                  200UL, 10UL, 21000UL},
  {L"150k/10k [16.00x]",                  150UL, 10UL, 16000UL},
  {L"100k/10k [11.00x]",                  100UL, 10UL, 11000UL},
  {L"100k/22k [5.55x Legacy - 3.3V Zener Req]", 100UL, 22UL, 5545UL},
  {L"Custom R1/R2",                         0UL,  0UL,     0UL},
};

int matchVbatPresetIdx(uint32_t ratioMilli) {
  for (int i = 0; i < 7; ++i) {
    if (std::abs((int)ratioMilli - (int)kVbatPresets[i].ratio_milli) <= 15) {
      return i;
    }
  }
  return 7;
}

void syncVbatUiFromCal() {
  if (g_app.vbatCalDraft.ratio_milli < 2000UL || g_app.vbatCalDraft.ratio_milli > 50000UL) {
    g_app.vbatCalDraft.ratio_milli = 15667UL;
  }
  g_app.vbatPresetIdx = matchVbatPresetIdx(g_app.vbatCalDraft.ratio_milli);
  if (g_app.vbatPresetIdx < 7) {
    g_app.r1EditBuf = std::to_wstring(kVbatPresets[g_app.vbatPresetIdx].r1_kohm);
    g_app.r2EditBuf = std::to_wstring(kVbatPresets[g_app.vbatPresetIdx].r2_kohm);
  }
}

void syncDraftsFromSession() {
  g_app.session.getSnapshot(g_app.hello, g_app.telem, g_app.ledDraft, g_app.bleDraft,
                            g_app.autoDraft, &g_app.vbatCalDraft);
  g_app.hexEditBuf     = formatHexRgb(g_app.ledDraft.idle_rgb);
  g_app.txrxHexEditBuf = formatHexRgb(g_app.ledDraft.txrx_rgb);
  syncVbatUiFromCal();
}

void connectSelectedPort(bool silentAutoResume = false) {
  if (g_app.busyWorker.load() || isAnySuiteWorkerBusy()) return;
  std::wstring port;
  if (silentAutoResume && !g_app.lastAutoYieldPort.empty()) {
    port = g_app.lastAutoYieldPort;
  } else {
    if (g_app.selectedPortIdx < 0 || g_app.selectedPortIdx >= (int)g_app.ports.size()) {
      refreshPortsList(true);
      if (g_app.selectedPortIdx < 0) {
        if (!silentAutoResume) {
          setStatus(L"No USB COM ports found. Plug in Gunk Dongle via USB-C and click REFRESH.", COL_AMBER);
        }
        return;
      }
    }
    port = g_app.ports[(size_t)g_app.selectedPortIdx].port;
  }

  std::wstring err;
  bool portBusy = false;
  if (g_app.session.connect(port, &err, &portBusy)) {
    g_app.isConnected = true;
    g_app.yieldState  = YIELD_NONE;
    g_app.lastAutoYieldPort.clear();
    syncDraftsFromSession();
    g_app.tcm.onDongleConnected();
    g_app.cim.onDongleConnected();
    g_app.gunkFw.onDongleConnected();
    g_app.diagSps.onDongleConnected();
    if (g_app.activePage == PAGE_GUNK68K_LIVE) {
      gunk68k_vm::attachLiveDongleSession(&g_app.session);
    }
    g_app.lastAutoReadCarTryMs = qpcNowMs();
    if (!g_app.session.hasActiveDongleJob() && g_app.telem.vbat_mv >= 11000U) {
      g_app.gunkFw.actionCheckCarAndModuleStatus();
    } else if (g_app.telem.vbat_mv < 10500U) {
      g_app.session.clearActiveCarProfile();
    }
    std::wstring devName = utf8ToWide(g_app.bleDraft.ble_name, sizeof(g_app.bleDraft.ble_name));
    if (devName.empty()) devName = L"Gunk Dongle";
    const bool onBle = g_app.session.isBleLinkMode();
    wchar_t msg[240];
    if (g_app.session.hasActiveDongleJob()) {
      swprintf(msg, 240,
               L"Connected to %ls (FW v%u.%u.%u) on %ls \u2014 Active Dongle Session preserved!",
               devName.c_str(), g_app.hello.fw_major, g_app.hello.fw_minor, g_app.hello.fw_patch, port.c_str());
    } else if (onBle) {
      swprintf(msg, 240,
               L"Connected wirelessly via Windows Bluetooth LE to %ls (FW v%u.%u.%u, %d dBm, MTU %u B).",
               devName.c_str(), g_app.hello.fw_major, g_app.hello.fw_minor, g_app.hello.fw_patch,
               (int)g_app.session.liveBleRssiDbm(), (unsigned)g_app.session.negotiatedBleMaxPdu());
    } else {
      swprintf(msg, 240,
               L"Connected via USB-C to %ls (FW v%u.%u.%u) on %ls.",
               devName.c_str(), g_app.hello.fw_major, g_app.hello.fw_minor, g_app.hello.fw_patch, port.c_str());
    }
    setStatus(msg, COL_EMERALD);
  } else {
    g_app.isConnected = false;
    if (portBusy) {
      g_app.yieldState        = YIELD_PORT_BUSY_OTHER;
      g_app.lastAutoYieldPort = port;
      setStatus(port + L" IN USE BY ANOTHER APP \u2014 Studio will stay out of the way until port is free.", COL_AMBER);
    } else if (!silentAutoResume) {
      g_app.yieldState = YIELD_NONE;
      setStatus(err, COL_DANGER);
    }
  }
}

void disconnectPort() {
  if (g_app.busyWorker.load() || isAnySuiteWorkerBusy()) return;
  gunk68k_vm::attachLiveDongleSession(nullptr);
  g_app.session.disconnect();
  g_app.session.clearActiveCarProfile();
  g_app.isConnected = false;
  g_app.yieldState  = YIELD_NONE;
  g_app.lastAutoYieldPort.clear();
  setStatus(L"Disconnected from Gunk Dongle (Gunk68K remains unlocked; vehicle write tools require READ CAR).", COL_TEXT_SECONDARY);
}

void connectSelectedPort(bool silentAutoResume);

void leaveEmbeddedGunk68kView() {
  if (g_app.activePage != PAGE_GUNK68K_LIVE) return;
  if (g_app.hwnd) KillTimer(g_app.hwnd, TIMER_GUNK68K_VFD);
  gunk68k_vm::attachLiveDongleSession(nullptr);
  g_app.gunk68kRunning.store(false);
  g_app.activePage = (g_app.prevPageBeforeGunk68k >= 0 && g_app.prevPageBeforeGunk68k < PAGE_GUNK68K_LIVE)
                         ? g_app.prevPageBeforeGunk68k
                         : PAGE_GUNK_FW;
  g_app.scrollY = 0.0f;
  if (g_app.hwnd) InvalidateRect(g_app.hwnd, nullptr, FALSE);
}

void triggerAsyncHandheldVaultProvision(HWND hwndTarget, bool forceRecheck = false) {
  if (!hwndTarget || g_app.p4AutoProvInFlight.load() || g_app.busyWorker.load() ||
      g_app.flashRunning || isAnySuiteJobOrPauseActive()) {
    return;
  }
  if (forceRecheck) g_app.lastAutoProvP4Com.clear();
  g_app.p4AutoProvInFlight.store(true);
  std::thread([hwndTarget]() {
    auto rep = workspace_prep::autoProvisionConnectedHandheldFromVault(L"", true, nullptr);
    auto *pSummary = new std::wstring();
    bool notify = false;
    if (rep.handheld_detected && (rep.com_port != g_app.lastAutoProvP4Com || rep.sec_nvs_pushed || rep.gpack_pushed)) {
      g_app.lastAutoProvP4Com = rep.com_port;
      *pSummary = rep.summary;
      notify = true;
    }
    g_app.p4AutoProvInFlight.store(false);
    if (notify && IsWindow(hwndTarget)) {
      PostMessageW(hwndTarget, WM_APP_AUTO_PROV_P4_DONE, rep.sec_nvs_verified ? 1 : 0, reinterpret_cast<LPARAM>(pSummary));
    } else {
      delete pSummary;
    }
  }).detach();
}

void actionLaunchGunk68KTech2() {
  if (g_app.busyWorker.load() || g_app.flashRunning || isAnySuiteJobOrPauseActive()) {
    setStatus(L"Finish the active flash/diagnostic job before opening Gunk68K.", COL_AMBER);
    return;
  }
  if (g_app.activePage == PAGE_GUNK68K_LIVE) {
    leaveEmbeddedGunk68kView();
    setStatus(L"Returned to Suite Tabs (Gunk68K 32 MB card state preserved in RAM).", COL_TEAL);
    return;
  }

  // Never blocked by READ CAR or missing dongle! Only ensure self-contained vault_originals\ is ready.
  g_app.inModalDialog = true;
  std::wstring vaultBanner;
  bool freshImport = false;
  const bool wsOk = workspace_prep::runSmartFirstLaunchVaultFlow(
      g_app.hwnd, g_app.scale, true, false, &vaultBanner, &freshImport);
  g_app.inModalDialog = false;
  if (!wsOk) {
    setStatus(L"Complete First-Time File Import & Backup Vault to boot the 32 MB card.", COL_AMBER);
    return;
  }

  g_app.prevPageBeforeGunk68k = g_app.activePage;
  g_app.activePage            = PAGE_GUNK68K_LIVE;
  g_app.scrollY               = 0.0f;
  g_app.gunk68kRunning.store(true);

  gunk68k_vm::attachLiveDongleSession(g_app.isConnected ? &g_app.session : nullptr);
  if (!gunk68k_vm::isVmBootedAndRunning()) {
    std::wstring bootMsg;
    (void)gunk68k_vm::bootWorkingCardFromVault(&bootMsg);
  }
  const auto wsNow = workspace_prep::getCachedGunk68kWorkspaceAudit(true);
  if (freshImport && !vaultBanner.empty()) {
    gunk68k_vm::postOverlayToast(vaultBanner, 5000.0);
  } else if (wsNow.card_only_mode) {
    gunk68k_vm::postOverlayToast(
        L"Card-only couch-boot active \u2014 import calibrations & security in Settings before ECU programming.",
        5000.0);
  }
  gunk68k_vm::startInteractiveWorkerThread();
  if (g_app.hwnd) {
    SetTimer(g_app.hwnd, TIMER_GUNK68K_VFD, 16, nullptr);
    InvalidateRect(g_app.hwnd, nullptr, FALSE);
  }
  setStatus(g_app.isConnected
                ? L"Gunk68K Live Inside Suite \u2022 Sharing Active GunkDong Link (0 Handoff Delay)"
                : L"Gunk68K Live Inside Suite \u2022 Waiting for GunkDong (BLE / USB) \u2014 Virtual Bus Interface Active",
            COL_CYAN);
}

[[maybe_unused]] void handleWindowUnfocusYield() {
  // Intentionally disabled: Studio never disconnects on window unfocus or minimize.
}

void handleWindowFocusResume() {
  // Intentionally disabled: COM connection is strictly manual via CONNECT / DISCONNECT.
}

void startJ2534YieldWatcher(HWND hwnd) {
  if (!g_app.autoYieldOnUnfocus) return;
  g_app.hYieldEvent      = CreateEventW(nullptr, FALSE, FALSE, kYieldComEventNameW);
  g_app.hStopYieldThread = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  if (!g_app.hYieldEvent || !g_app.hStopYieldThread) return;

  g_app.yieldWatchThread = std::thread([hwnd]() {
    HANDLE waits[2] = {g_app.hStopYieldThread, g_app.hYieldEvent};
    while (true) {
      DWORD rc = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
      if (rc == WAIT_OBJECT_0) {
        break; // Shutdown
      }
      if (rc == WAIT_OBJECT_0 + 1) {
        // Immediate <25ms COM handle release when PassThruOpen() signals Local\GunkDongleYieldComPort
        // Suppressed strictly whenever a C6 firmware flash or TCM Read/Flash/Pause job is active!
        if (!g_app.flashRunning && !isAnySuiteJobOrPauseActive()) {
          g_app.session.disconnect();
          PostMessageW(hwnd, WM_APP_YIELDED_J2534, 0, 0);
        }
      }
    }
  });
}

void stopJ2534YieldWatcher() {
  if (g_app.hStopYieldThread) {
    SetEvent(g_app.hStopYieldThread);
  }
  if (g_app.yieldWatchThread.joinable()) {
    g_app.yieldWatchThread.join();
  }
  if (g_app.hYieldEvent) {
    CloseHandle(g_app.hYieldEvent);
    g_app.hYieldEvent = nullptr;
  }
  if (g_app.hStopYieldThread) {
    CloseHandle(g_app.hStopYieldThread);
    g_app.hStopYieldThread = nullptr;
  }
}

void applyHexInputToIdleRgb(bool sendPreview) {
  if (g_app.hexEditBuf.empty()) return;
  uint32_t val = (uint32_t)wcstoul(g_app.hexEditBuf.c_str(), nullptr, 16) & 0x00FFFFFFUL;
  g_app.ledDraft.idle_rgb = val;
  g_app.hexEditBuf        = formatHexRgb(val);
  if (sendPreview && g_app.isConnected && !g_app.busyWorker.load()) {
    g_app.session.previewLedRgb(val, 1800);
    setStatus(L"Live previewing #" + g_app.hexEditBuf + L" on Gunk Dongle WS2812 RGB LED (click SAVE LED SETTINGS to persist).", COL_TEAL);
  }
  if (g_app.hwnd) InvalidateRect(g_app.hwnd, nullptr, FALSE);
}

void applyHexInputToTxrxRgb(bool sendPreview) {
  if (g_app.txrxHexEditBuf.empty()) return;
  uint32_t val = (uint32_t)wcstoul(g_app.txrxHexEditBuf.c_str(), nullptr, 16) & 0x00FFFFFFUL;
  g_app.ledDraft.txrx_rgb = val;
  g_app.txrxHexEditBuf    = formatHexRgb(val);
  if (sendPreview && g_app.isConnected && !g_app.busyWorker.load()) {
    g_app.session.previewLedRgb(val | 0x80000000UL, 1800);
    setStatus(L"Live strobe-previewing TX/RX #" + g_app.txrxHexEditBuf + L" on Gunk Dongle WS2812 RGB LED (click SAVE LED SETTINGS to persist).", COL_TEAL);
  }
  if (g_app.hwnd) InvalidateRect(g_app.hwnd, nullptr, FALSE);
}

void pickRgbColorDialog(uint32_t &inoutRgb, const std::wstring &slotLabel, bool strobePreview = false) {
  g_app.hexEditing     = false;
  g_app.txrxHexEditing = false;
  g_app.inModalDialog  = true;
  CHOOSECOLORW cc = {};
  cc.lStructSize  = sizeof(cc);
  cc.hwndOwner    = g_app.hwnd;
  cc.lpCustColors = g_app.customColors;
  cc.rgbResult    = rgb24ToColorRef(inoutRgb);
  cc.Flags        = CC_FULLOPEN | CC_RGBINIT;
  BOOL picked = ChooseColorW(&cc);
  g_app.inModalDialog = false;
  if (picked) {
    inoutRgb = colorRefToRgb24(cc.rgbResult);
    if (&inoutRgb == &g_app.ledDraft.idle_rgb) {
      g_app.hexEditBuf = formatHexRgb(inoutRgb);
    } else if (&inoutRgb == &g_app.ledDraft.txrx_rgb) {
      g_app.txrxHexEditBuf = formatHexRgb(inoutRgb);
    }
    if (g_app.isConnected && !g_app.busyWorker.load()) {
      g_app.session.previewLedRgb(strobePreview ? (inoutRgb | 0x80000000UL) : inoutRgb,
                                  strobePreview ? 1800 : 2000);
    }
    setStatus(L"Selected #" + formatHexRgb(inoutRgb) + L" for " + slotLabel + L" (live preview pulsed on dongle).", COL_TEAL);
  }
}

void actionSaveLeds() {
  g_app.hexEditing     = false;
  g_app.txrxHexEditing = false;
  applyHexInputToIdleRgb(false);
  applyHexInputToTxrxRgb(false);
  if (!g_app.isConnected) {
    setStatus(L"Connect Gunk Dongle over USB-C first to save LED settings to NVS.", COL_AMBER);
    return;
  }
  GdLedConfig ack = {};
  if (g_app.session.saveLedConfig(g_app.ledDraft, ack)) {
    g_app.ledDraft       = ack;
    g_app.hexEditBuf     = formatHexRgb(ack.idle_rgb);
    g_app.txrxHexEditBuf = formatHexRgb(ack.txrx_rgb);
    setStatus(L"Saved Dongle LED configuration (GLE4 w/ TX/RX strobe color) to ESP32-C6 NVS.", COL_EMERALD);
  } else {
    setStatus(L"Failed saving LED settings \u2014 check USB-C connection.", COL_DANGER);
  }
}

void actionResetLeds() {
  g_app.hexEditing     = false;
  g_app.txrxHexEditing = false;
  if (!g_app.isConnected) {
    makeFactoryLedDefaults(g_app.ledDraft);
    g_app.hexEditBuf     = formatHexRgb(g_app.ledDraft.idle_rgb);
    g_app.txrxHexEditBuf = formatHexRgb(g_app.ledDraft.txrx_rgb);
    setStatus(L"Reset draft LED controls to factory defaults (connect dongle to write NVS).", COL_AMBER);
    return;
  }
  GdLedConfig ack = {};
  if (g_app.session.resetLedDefaults(ack)) {
    g_app.ledDraft   = ack;
    g_app.hexEditBuf = formatHexRgb(ack.idle_rgb);
    setStatus(L"Restored factory LED colors, 100% brightness, and default idle mode in NVS.", COL_EMERALD);
  } else {
    setStatus(L"Failed resetting LED defaults over USB-C.", COL_DANGER);
  }
}

void actionToggleDongleBluetooth(bool wantOn) {
  if (!wantOn && g_app.bleDraft.ble_enabled != 0U) {
    g_app.inModalDialog = true;
    int ans = ownerdraw_ui::showThemedModalDialog(
        g_app.hwnd,
        L"Confirm Disable Standalone Dongle Bluetooth",
        L"Turning Dongle Bluetooth OFF will keep wireless Bluetooth LE disabled when unplugged in the car.\n\n"
        L"You can re-enable Bluetooth anytime by:\n"
        L"  1. Plugging USB-C into a PC and turning Dongle Bluetooth ON here, OR\n"
        L"  2. Holding the internal BOOT button (GPIO9) for 3 seconds to Factory Reset.\n\n"
        L"Save Dongle Bluetooth = OFF?",
        {
          {IDYES, L"TURN BLUETOOTH OFF", ownerdraw_ui::OBTN_AMBER},
          {IDNO,  L"KEEP BLUETOOTH ON",  ownerdraw_ui::OBTN_EMERALD},
        },
        g_app.scale);
    g_app.inModalDialog = false;
    if (ans != IDYES) return;
  }

  g_app.bleDraft.ble_enabled  = wantOn ? 1U : 0U;
  g_app.bleDraft.elm_ble_mode = g_app.bleDraft.ble_enabled;
  g_app.bleDraft.clear_bonds  = 0U;

  if (!g_app.isConnected) {
    setStatus(L"Connect Gunk Dongle over USB-C to persist standalone Bluetooth radio state.", COL_AMBER);
    return;
  }
  GdBleConfig ack = {};
  if (g_app.session.saveBleConfig(g_app.bleDraft, ack)) {
    g_app.bleDraft = ack;
    setStatus(wantOn ? L"Saved Standalone Dongle Bluetooth = ON (auto-resumes 150 ms after USB-C unplug)."
                     : L"Saved Standalone Dongle Bluetooth = OFF (re-enable via USB-C or 3s BOOT reset).",
              wantOn ? COL_EMERALD : COL_AMBER);
  } else {
    setStatus(L"Failed updating Dongle Bluetooth NVS configuration.", COL_DANGER);
  }
}

void actionUnpairPhones() {
  if (!g_app.isConnected) {
    setStatus(L"Connect Gunk Dongle over USB-C first to clear phone BLE pairings.", COL_AMBER);
    return;
  }
  GdBleConfig ack = {};
  if (g_app.session.unpairAllPhones(ack)) {
    g_app.bleDraft = ack;
    setStatus(L"Cleared all saved phone BLE bonds (clear_bonds = 2).", COL_EMERALD);
  } else {
    setStatus(L"Failed sending Unpair All Phones command.", COL_DANGER);
  }
}

void actionRunCableTest() {
  if (g_app.busyWorker.load() || g_app.cableRunning) return;
  if (!g_app.isConnected) {
    connectSelectedPort();
    if (!g_app.isConnected) {
      g_app.cableRes     = CableTestResult{};
      g_app.cableRes.ran = true;
      g_app.cableRes.verdict = L"FAIL \u2014 CHARGE-ONLY CABLE, LOOSE CONNECTOR, OR CORRUPT FRAMES";
      g_app.cableRes.detail  = L"No USB-C data enumeration detected. Replace charge-only cable.";
      InvalidateRect(g_app.hwnd, nullptr, FALSE);
      return;
    }
  }

  g_app.busyWorker   = true;
  g_app.cableRunning = true;
  g_app.cableDone    = 0;
  g_app.cableTotal   = 200;
  setStatus(L"Running 200-frame ascending COBS USB-C cable integrity burst (32 B .. 1024 B)...", COL_CYAN);

  HWND hwndTarget = g_app.hwnd;
  std::thread([hwndTarget]() {
    auto res = new CableTestResult(
        g_app.session.runCableTest200([hwndTarget](uint32_t done, uint32_t total) {
          PostMessageW(hwndTarget, WM_APP_CABLE_PROGRESS, (WPARAM)done, (LPARAM)total);
        }));
    PostMessageW(hwndTarget, WM_APP_CABLE_FINISHED, 0, (LPARAM)res);
  }).detach();
}

static const wchar_t *kKlineProfileLabels[4] = {
  L"CAN-Only Build (2003\u20132014 NG9-3 HS-CAN + SW-CAN \u2014 Default v2.0 Hardware)",
  L"Dual K-Line Build: Pin 7 + Pin 8 Auto-Switch (TLIN1027 K1+K2) [DEFAULT]",
  L"Bridged Pins 7+8 OBD Cable (All -> Pin 7, Empty FastInitPins)",
  L"Custom Pin Map & FastInitPins",
};

std::wstring formatKlinePinChoice(int pinVal) {
  if (pinVal == 8)  return L"Pin 8 (K2)";
  if (pinVal == 78) return L"Pin 7 + L8";
  return L"Pin 7 (K1)";
}

int cycleKlinePinChoice(int cur, int delta) {
  static const int kSeq[3] = {7, 8, 78};
  int idx = (cur == 8) ? 1 : ((cur == 78) ? 2 : 0);
  idx = (idx + delta + 3) % 3;
  return kSeq[idx];
}

void commitCustomVbatEdit() {
  double r1k = _wtof(g_app.r1EditBuf.c_str());
  double r2k = _wtof(g_app.r2EditBuf.c_str());
  if (r1k >= 1.0 && r2k >= 0.5) {
    uint32_t rm = (uint32_t)std::lround(((r1k + r2k) * 1000.0) / r2k);
    g_app.vbatCalDraft.ratio_milli = std::clamp<uint32_t>(rm, 2000UL, 50000UL);
    g_app.vbatPresetIdx = 7;
  }
}

void actionSaveVbatCal(bool resetDefault = false) {
  g_app.r1Editing = false;
  g_app.r2Editing = false;
  if (resetDefault) {
    g_app.vbatCalDraft.ratio_milli     = 15667UL;
    g_app.vbatCalDraft.diode_offset_mv = 0U;
    syncVbatUiFromCal();
  } else if (g_app.vbatPresetIdx == 7) {
    commitCustomVbatEdit();
  }

  if (!g_app.isConnected) {
    setStatus(L"Connect Gunk Dongle over USB-C first to persist GPIO0 VBAT divider preset to C6 NVS.", COL_AMBER);
    return;
  }
  GdVbatCalConfig ack = {};
  if (g_app.session.saveVbatCal(g_app.vbatCalDraft.ratio_milli, g_app.vbatCalDraft.diode_offset_mv, ack)) {
    g_app.vbatCalDraft = ack;
    syncVbatUiFromCal();
    wchar_t msg[192];
    swprintf(msg, 192,
             L"Saved GPIO0 VBAT calibration to C6 NVS: %.2fx (%u milli, +%u mV diode, GPIO0=%u mV -> %.2f V).",
             (double)ack.ratio_milli / 1000.0, (unsigned)ack.ratio_milli,
             (unsigned)ack.diode_offset_mv, (unsigned)ack.raw_adc_mv,
             (double)ack.calc_vbat_mv / 1000.0);
    setStatus(msg, COL_EMERALD);
  } else {
    setStatus(L"Failed saving GPIO0 VBAT calibration to C6 NVS.", COL_DANGER);
  }
}

void openVbatPresetPopupMenu(int anchorX, int anchorY) {
  g_app.r1Editing     = false;
  g_app.r2Editing     = false;
  g_app.inModalDialog = true;
  std::vector<ownerdraw_ui::ThemedMenuItem> items;
  for (int i = 0; i < 8; ++i) {
    items.push_back({3000 + i, kVbatPresets[i].label, (i == g_app.vbatPresetIdx), true});
  }
  const int cmd = ownerdraw_ui::showThemedPopupMenu(g_app.hwnd, anchorX, anchorY, items, g_app.scale);
  g_app.inModalDialog = false;
  if (cmd >= 3000 && cmd < 3008) {
    int idx = cmd - 3000;
    g_app.vbatPresetIdx = idx;
    if (idx < 7) {
      g_app.vbatCalDraft.ratio_milli = kVbatPresets[idx].ratio_milli;
      g_app.r1EditBuf = std::to_wstring(kVbatPresets[idx].r1_kohm);
      g_app.r2EditBuf = std::to_wstring(kVbatPresets[idx].r2_kohm);
      if (g_app.isConnected) {
        actionSaveVbatCal(false);
      } else {
        setStatus(std::wstring(L"Selected GPIO0 VBAT Preset: ") + kVbatPresets[idx].label +
                      L" (connect USB-C & click SAVE VBAT PRESET to persist).",
                  COL_TEAL);
      }
    } else {
      commitCustomVbatEdit();
      setStatus(L"Custom R1/R2 selected \u2014 edit R1 (kOhm) & R2 (kOhm) and click SAVE VBAT PRESET.", COL_CYAN);
    }
    InvalidateRect(g_app.hwnd, nullptr, FALSE);
  }
}

void commitFastInitPinsEdit(bool showBanner = true) {
  g_app.dpduDraft.fast_init_pins = j2534::normalizeFastInitPins(wideToUtf8(g_app.fastInitEditBuf));
  g_app.fastInitEditBuf          = utf8ToWide(g_app.dpduDraft.fast_init_pins.c_str());
  j2534::saveDpduConfig(g_app.dpduDraft);
  if (showBanner) {
    setStatus(L"Saved FastInitPins = \"" + (g_app.fastInitEditBuf.empty() ? L"(empty / off)" : g_app.fastInitEditBuf) +
                  L"\" to C:\\ProgramData\\GunkDongle\\gunkdongle.ini.",
              COL_EMERALD);
  }
}

void applyKlineProfileAndSync(int newProf) {
  const bool prevRegKline = g_app.dpduDraft.kline_reg_enabled;
  j2534::applyProfilePreset(g_app.dpduDraft, newProf);
  g_app.fastInitEditBuf = utf8ToWide(g_app.dpduDraft.fast_init_pins.c_str());
  j2534::saveDpduConfig(g_app.dpduDraft);

  if (g_app.j2534Status.registered && (prevRegKline != g_app.dpduDraft.kline_reg_enabled)) {
    g_app.inModalDialog = true;
    std::wstring msg;
    j2534::runWithUacIfNeeded(g_app.hwnd, true, g_app.j2534Status.com_port, msg);
    g_app.inModalDialog = false;
    g_app.j2534Status   = j2534::queryStatus();
  }
  setStatus(std::wstring(L"Applied ISO 22900-2 / K-Line Profile: ") + kKlineProfileLabels[g_app.dpduDraft.profile] +
                L" -> C:\\ProgramData\\GunkDongle\\gunkdongle.ini",
            COL_EMERALD);
}

void openKlineProfilePopupMenu(int anchorX, int anchorY) {
  g_app.fastInitEditing = false;
  g_app.inModalDialog   = true;
  std::vector<ownerdraw_ui::ThemedMenuItem> items;
  for (int i = 0; i < 4; ++i) {
    items.push_back({2000 + i, kKlineProfileLabels[i], (i == g_app.dpduDraft.profile), true});
  }
  const int cmd = ownerdraw_ui::showThemedPopupMenu(g_app.hwnd, anchorX, anchorY, items, g_app.scale);
  g_app.inModalDialog = false;
  if (cmd >= 2000 && cmd < 2004) {
    applyKlineProfileAndSync(cmd - 2000);
    InvalidateRect(g_app.hwnd, nullptr, FALSE);
  }
}

void actionOpenTech2WinLog() {
  std::wstring logPath = j2534::dpduLogPathW();
  if (GetFileAttributesW(logPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
    setStatus(L"No D-PDU debug log file yet at " + logPath + L" \u2014 enable Debug Log and connect an ISO 22900-2 client first.", COL_AMBER);
    return;
  }
  HINSTANCE hr = ShellExecuteW(g_app.hwnd, L"open", logPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  if ((INT_PTR)hr <= 32) {
    setStatus(L"Could not open " + logPath + L".", COL_DANGER);
  } else {
    setStatus(L"Opened ISO 22900-2 D-PDU debug log: " + logPath, COL_TEAL);
  }
}

void actionInstallJ2534(bool install) {
  if (g_app.fastInitEditing) {
    g_app.fastInitEditing = false;
    commitFastInitPinsEdit(false);
  } else {
    j2534::saveDpduConfig(g_app.dpduDraft);
  }
  g_app.inModalDialog = true;
  std::wstring msg;
  bool ok = j2534::runWithUacIfNeeded(g_app.hwnd, install, L"AUTO", msg);
  g_app.inModalDialog = false;
  g_app.j2534Status     = j2534::queryStatus();
  g_app.dpduDraft       = j2534::loadDpduConfig();
  g_app.fastInitEditBuf = utf8ToWide(g_app.dpduDraft.fast_init_pins.c_str());
  setStatus(msg, ok ? COL_EMERALD : COL_AMBER);
}

void actionRunJ2534LiveTest() {
  if (g_app.busyWorker.load() || g_app.j2534Testing || g_app.flashRunning) return;

  std::wstring targetPort;
  bool wasConnected = g_app.isConnected;
  if (g_app.isConnected) {
    targetPort = g_app.session.connectedPort();
    // Auto-yield COMxx cleanly before launching the 32-bit WOW64 J2534 probe
    g_app.session.disconnect();
    g_app.isConnected = false;
  } else if (g_app.selectedPortIdx >= 0 && g_app.selectedPortIdx < (int)g_app.ports.size()) {
    targetPort = g_app.ports[(size_t)g_app.selectedPortIdx].port;
  } else {
    targetPort = L"AUTO";
  }

  g_app.busyWorker   = true;
  g_app.j2534Testing = true;
  g_app.j2534Res     = J2534ProbeResult{};
  g_app.j2534Res.ran = true;
  g_app.j2534Res.lines.push_back(L"[INFO] Auto-yielded " + targetPort + L" -> launching 32-bit WOW64 J2534 Pass-Thru self-test probe...");
  g_app.j2534Res.verdict = L"TESTING 32-BIT J2534 DRIVER...";
  setStatus(L"Running live 32-bit SAE J2534-1/-2 (04.04) self-test probe on " + targetPort + L"...", COL_CYAN);

  HWND hwndTarget = g_app.hwnd;
  std::thread([hwndTarget, targetPort, wasConnected]() {
    auto *res = new J2534ProbeResult(j2534::runLiveProbe32(targetPort));
    PostMessageW(hwndTarget, WM_APP_J2534_FINISHED, wasConnected ? 1 : 0, (LPARAM)res);
  }).detach();
}

void startEsp32FirmwareFlash(const std::wstring &chosenBin) {
  if (g_app.busyWorker.load() || g_app.flashRunning || chosenBin.empty()) return;

  // Read binary image into memory so we can auto-select Brick-Proof COBS Dual-OTA (USB or Bluetooth!)
  std::vector<uint8_t> fwBytes;
  {
    HANDLE hf = CreateFileW(chosenBin.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
      const DWORD sz = GetFileSize(hf, nullptr);
      if (sz >= 4096U && sz <= 16777216U) {
        fwBytes.resize(sz);
        DWORD rd = 0;
        if (!ReadFile(hf, fwBytes.data(), sz, &rd, nullptr) || rd != sz) fwBytes.clear();
      }
      CloseHandle(hf);
    }
  }

  const bool isValidC6OtaApp = !fwBytes.empty() &&
      gunk_vtis::validateEspFirmwareImage(fwBytes.data(), fwBytes.size(), GD_ESP_CHIP_ID_C6, nullptr);

  // Primary Path: Brick-Proof Dual-OTA (ota_0 <-> ota_1) over active USB-C or Bluetooth COBS link!
  if (g_app.isConnected && isValidC6OtaApp && (g_app.hello.cap_flags & GD_CAP_DUAL_OTA_C6) != 0U) {
    const std::wstring activePort = g_app.session.connectedPort();
    g_app.busyWorker   = true;
    g_app.flashRunning = true;
    g_app.flashPct     = 1;
    g_app.flashStatus  = L"Starting Dongle Dual-OTA Update (SHA-256 Protected)...";
    setStatus(L"Updating Dongle Firmware via Brick-Proof Dual-OTA (previous slot kept safe until SHA-256 passes)...", COL_AMBER);

    HWND hwndTarget = g_app.hwnd;
    std::thread([hwndTarget, activePort, fw = std::move(fwBytes)]() {
      auto *finalMsg = new std::wstring();
      gunk_vtis::HostFwOtaStats stats{};
      const bool ok = g_app.session.executeDongleDualOtaUpdate(
          fw.data(),
          static_cast<uint32_t>(fw.size()),
          0U,
          [hwndTarget](int pct, const char *st) {
            auto *pStr = new std::wstring(gunk_vtis::utf8ToWideStr(st ? st : ""));
            PostMessageW(hwndTarget, WM_APP_FLASH_PROGRESS, (WPARAM)pct, (LPARAM)pStr);
          },
          stats);
      if (ok) {
        wchar_t buf[192];
        swprintf(buf, 192, L"Dongle Dual-OTA Verified & Switched (Slot %u -> Slot %u, %lu KB, SHA-256 OK)!",
                 static_cast<unsigned>(stats.prev_slot),
                 static_cast<unsigned>(stats.target_slot),
                 static_cast<unsigned long>(stats.bytes_staged / 1024UL));
        *finalMsg = buf;
        g_app.session.disconnect();
        g_app.isConnected = false;
        Sleep(1600);
      } else {
        *finalMsg = gunk_vtis::utf8ToWideStr(stats.error);
      }
      PostMessageW(hwndTarget, WM_APP_FLASH_FINISHED, ok ? 1 : 0, (LPARAM)finalMsg);
    }).detach();
    return;
  }

  std::wstring targetPort;
  if (g_app.isConnected) {
    targetPort = g_app.session.connectedPort();
  } else if (g_app.selectedPortIdx >= 0 && g_app.selectedPortIdx < (int)g_app.ports.size()) {
    targetPort = g_app.ports[(size_t)g_app.selectedPortIdx].port;
  } else {
    refreshPortsList(true);
    if (g_app.selectedPortIdx >= 0) targetPort = g_app.ports[(size_t)g_app.selectedPortIdx].port;
  }
  if (targetPort.empty()) {
    setStatus(L"Connect Gunk Dongle over USB or Bluetooth before updating firmware.", COL_AMBER);
    return;
  }

  g_app.session.disconnect();
  g_app.isConnected  = false;
  g_app.busyWorker   = true;
  g_app.flashRunning = true;
  g_app.flashPct     = 1;
  g_app.flashStatus  = L"Preparing ESP32-C6 firmware update...";
  setStatus(L"Flashing " + chosenBin + L" to " + targetPort + L" \u2014 DO NOT UNPLUG USB-C...", COL_AMBER);

  HWND hwndTarget = g_app.hwnd;
  std::thread([hwndTarget, targetPort, chosenBin]() {
    auto *finalMsg = new std::wstring();
    bool ok = c6_flasher::flashEsp32C6Bin(
        targetPort, chosenBin,
        [hwndTarget](int pct, const std::wstring &st) {
          auto *pStr = new std::wstring(st);
          PostMessageW(hwndTarget, WM_APP_FLASH_PROGRESS, (WPARAM)pct, (LPARAM)pStr);
        },
        *finalMsg);
    if (ok) {
      Sleep(2000);
    }
    PostMessageW(hwndTarget, WM_APP_FLASH_FINISHED, ok ? 1 : 0, (LPARAM)finalMsg);
  }).detach();
}

void actionUpdateFirmwareBin() {
  if (g_app.busyWorker.load() || g_app.flashRunning) return;

  g_app.inModalDialog = true;
  wchar_t fileBuf[MAX_PATH] = {};
  OPENFILENAMEW ofn = {};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = g_app.hwnd;
  ofn.lpstrFilter = L"GunkDong ESP32-C6 Firmware (*.bin)\0*.bin\0All Files (*.*)\0*.*\0";
  ofn.lpstrFile   = fileBuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.lpstrTitle  = L"Select GunkDong Firmware (GunkDong.ino.bin / Update.bin for Dual-OTA or FullFlash_0x0.bin)";
  ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  BOOL okPick     = GetOpenFileNameW(&ofn);
  g_app.inModalDialog = false;
  if (!okPick) return;

  g_app.stagedFirmwareBinPath = fileBuf;
  startEsp32FirmwareFlash(g_app.stagedFirmwareBinPath);
}

std::wstring detectHandheldP4UsbComPort() {
  for (int n = 1; n <= 64; ++n) {
    wchar_t cand[16];
    swprintf(cand, 16, L"COM%d", n);
    if (isVid303aComPort(cand)) continue;
    std::wstring qPath = L"\\\\.\\" + std::wstring(cand);
    HANDLE h = CreateFileW(qPath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) continue;
    CloseHandle(h);
    HANDLE hp = openSerialNoReset(cand, 115200);
    if (hp == INVALID_HANDLE_VALUE) continue;
    const char probe[] = "\r\np4push status\r\n";
    DWORD wr = 0;
    WriteFile(hp, probe, (DWORD)strlen(probe), &wr, nullptr);
    std::string ln;
    const bool hit = p4_remote::waitForSerialTagLine(hp, "[P4PUSH_STATUS]", 450U, ln);
    CloseHandle(hp);
    if (hit) return cand;
  }
  return {};
}

void runAsyncHandheldPushJob(const char *kindTag, std::vector<uint8_t> payloadBytes, const std::wstring &jobTitle) {
  if (g_app.busyWorker.load() || g_app.flashRunning || payloadBytes.empty()) return;

  g_app.inModalDialog = true;
  const int transportChoice = ownerdraw_ui::showThemedModalDialog(
      g_app.hwnd,
      L"Handheld Update & SD-Free Vault Sync",
      jobTitle + L"\n\nSelect how to transfer to your GunkDiag Handheld:",
      {
        {IDYES,    L"WI-FI 6 PUSH (~5 SEC)", ownerdraw_ui::OBTN_CYAN},
        {IDNO,     L"WIRED USB-C PUSH",      ownerdraw_ui::OBTN_EMERALD},
        {IDCANCEL, L"CANCEL",                ownerdraw_ui::OBTN_NEUTRAL},
      },
      g_app.scale);
  g_app.inModalDialog = false;
  if (transportChoice == IDCANCEL) return;
  const bool useWifi = (transportChoice == IDYES);

  g_app.busyWorker   = true;
  g_app.flashRunning = true;
  g_app.flashPct     = 2;
  g_app.flashStatus  = useWifi ? L"Connecting to Handheld Wi-Fi 6 (192.168.4.1)..."
                               : L"Probing Handheld USB-C Serial Port...";
  setStatus(g_app.flashStatus, COL_AMBER);

  const std::string kindCopy(kindTag);
  HWND hwndTarget = g_app.hwnd;
  std::thread([hwndTarget, useWifi, kindCopy, data = std::move(payloadBytes)]() {
    auto *finalMsg = new std::wstring();
    bool ok = false;
    auto progFn = [hwndTarget](int pct, const std::wstring &st) {
      auto *pStr = new std::wstring(st);
      PostMessageW(hwndTarget, WM_APP_FLASH_PROGRESS, (WPARAM)pct, (LPARAM)pStr);
    };
    if (useWifi) {
      ok = p4_remote::pushPayloadToHandheldWifiHttp(
          L"192.168.4.1", kindCopy.c_str(), data.data(), static_cast<uint32_t>(data.size()),
          false, false, progFn, *finalMsg);
    } else {
      const std::wstring p4Port = detectHandheldP4UsbComPort();
      if (p4Port.empty()) {
        *finalMsg = L"No GunkDiag ESP32-P4 Handheld detected on USB-C (plug in USB-C or choose Wi-Fi 6).";
      } else {
        ok = p4_remote::pushPayloadToHandheldUsb(
            p4Port, kindCopy.c_str(), data.data(), static_cast<uint32_t>(data.size()),
            false, false, progFn, *finalMsg);
      }
    }
    PostMessageW(hwndTarget, WM_APP_FLASH_FINISHED, ok ? 1 : 0, (LPARAM)finalMsg);
  }).detach();
}

void actionUpdateHandheldFirmware() {
  if (g_app.busyWorker.load() || g_app.flashRunning) return;
  g_app.inModalDialog = true;
  wchar_t fileBuf[MAX_PATH] = {};
  OPENFILENAMEW ofn = {};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = g_app.hwnd;
  ofn.lpstrFilter = L"GunkDiag ESP32-P4 Handheld Firmware (*.bin)\0*.bin\0All Files (*.*)\0*.*\0";
  ofn.lpstrFile   = fileBuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.lpstrTitle  = L"Select GunkDiag ESP32-P4 Handheld Firmware (GunkDiag.ino.bin / Update.bin)";
  ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  BOOL okPick     = GetOpenFileNameW(&ofn);
  g_app.inModalDialog = false;
  if (!okPick) return;

  std::vector<uint8_t> bytes;
  HANDLE hf = CreateFileW(fileBuf, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  if (hf != INVALID_HANDLE_VALUE) {
    const DWORD sz = GetFileSize(hf, nullptr);
    if (sz >= 65536U && sz <= 6553600U) {
      bytes.resize(sz);
      DWORD rd = 0;
      if (!ReadFile(hf, bytes.data(), sz, &rd, nullptr) || rd != sz) bytes.clear();
    }
    CloseHandle(hf);
  }
  std::string vErr;
  if (!gunk_vtis::validateEspFirmwareImage(bytes.data(), bytes.size(), GD_ESP_CHIP_ID_P4, &vErr)) {
    setStatus(L"Rejected Handheld Firmware: " + gunk_vtis::utf8ToWideStr(vErr), COL_DANGER);
    return;
  }
  runAsyncHandheldPushJob("fw", std::move(bytes), L"Update GunkDiag ESP32-P4 Handheld Firmware (SHA-256 + Rollback Protected)");
}

void actionBuildAndPushGpack() {
  if (g_app.busyWorker.load() || g_app.flashRunning) return;
  g_app.inModalDialog = true;
  wchar_t dispName[MAX_PATH]{};
  BROWSEINFOW bi{};
  bi.hwndOwner      = g_app.hwnd;
  bi.pszDisplayName = dispName;
  bi.lpszTitle      = L"Select Local Calibration Folder to Compile Multi-Year SD-Free .gpack (2003-2011 9440 & 9460)";
  bi.ulFlags        = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_NONEWFOLDERBUTTON;
  PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
  wchar_t folderBuf[MAX_PATH]{};
  const bool gotDir = (pidl != nullptr) && SHGetPathFromIDListW(pidl, folderBuf);
  if (pidl) CoTaskMemFree(pidl);
  g_app.inModalDialog = false;
  if (!gotDir || folderBuf[0] == L'\0') return;

  setStatus(L"Compiling deduplicated multi-year gunk_my03_11.gpack from " + std::wstring(folderBuf) + L"...", COL_AMBER);
  std::vector<uint8_t> gpackBytes;
  std::string summaryUtf8, errUtf8;
  if (!gunk_gpack::compileGpackFromLocalTisDirectory(
          gunk_vtis::wideToUtf8Str(folderBuf), gpackBytes, &summaryUtf8, &errUtf8)) {
    setStatus(L"Could not compile .gpack: " + gunk_vtis::utf8ToWideStr(errUtf8), COL_DANGER);
    return;
  }

  const std::wstring outCacheW = gunk_vtis::getWindowsGunkSuiteSpsCacheDir(true) + L"\\gunk_my03_11.gpack";
  FILE *fp = _wfopen(outCacheW.c_str(), L"wb");
  if (fp) {
    (void)std::fwrite(gpackBytes.data(), 1U, gpackBytes.size(), fp);
    std::fclose(fp);
  }
  setStatus(L"Built SD-Free Pack -> " + outCacheW + L" (" + gunk_vtis::utf8ToWideStr(summaryUtf8) + L")", COL_EMERALD);

  runAsyncHandheldPushJob("gpack", std::move(gpackBytes),
                          L"Push Compiled gunk_my03_11.gpack Into Handheld 3.31 MB SPIFFS Vault (SD-Card-Free Operation)");
}

void jumpToManualChapter(int chapterIdx) {
  g_app.hexEditing      = false;
  g_app.r1Editing       = false;
  g_app.r2Editing       = false;
  g_app.fastInitEditing = false;
  g_app.tcm.cancelInlineEdits();
  g_app.manualUi.openToChapter(chapterIdx);
  g_app.activePage = PAGE_MANUAL_GUIDE;
  g_app.scrollY    = 0.0f;
  if (g_app.hwnd) InvalidateRect(g_app.hwnd, nullptr, FALSE);
}

void renderPageTopSubBar(Gdiplus::Graphics &g, Gdiplus::Font *fSubBold, Gdiplus::Font *fBodyBold,
                         float contentX, float &y, float contentW,
                         const std::wstring &subtitle, Gdiplus::ARGB subCol,
                         std::function<void()> onExpandAll,
                         std::function<void()> onCollapseAll,
                         int helpChapterIdx) {
  const float barH  = S(36.0f);
  const float helpW = S(36.0f);
  const float expW  = S(112.0f);
  const float colW  = S(122.0f);
  const float gap   = S(8.0f);
  const float rTot  = expW + colW + helpW + gap * 2.0f;

  drawText(g, subtitle, fSubBold,
           Gdiplus::RectF(contentX + S(4), y, contentW - rTot - S(12), barH), subCol);

  float rx = contentX + contentW - rTot;
  drawButton(g, fSubBold, Gdiplus::RectF(rx, y + S(2), expW, S(32)),
             L"EXPAND ALL", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_PRIMARY,
             false, true, std::move(onExpandAll));
  rx += expW + gap;

  drawButton(g, fSubBold, Gdiplus::RectF(rx, y + S(2), colW, S(32)),
             L"COLLAPSE ALL", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_SECONDARY,
             false, true, std::move(onCollapseAll));
  rx += colW + gap;

  drawButton(g, fBodyBold, Gdiplus::RectF(rx, y + S(2), helpW, S(32)),
             L"?", COL_BG_CTRL_HOVER, COL_CYAN, COL_CYAN,
             false, true, [helpChapterIdx]() { jumpToManualChapter(helpChapterIdx); });

  y += barH + S(10.0f);
}

void openComPortPopupMenu(int anchorX, int anchorY) {
  g_app.inModalDialog = true;
  refreshPortsList(false, 220U);
  std::vector<ownerdraw_ui::ThemedMenuItem> items;
  if (g_app.ports.empty()) {
    items.push_back({1, L"No USB-C or Bluetooth LE Gunk Dongle Detected", false, false});
  } else {
    for (size_t i = 0; i < g_app.ports.size(); ++i) {
      items.push_back({1000 + (int)i, g_app.ports[i].display, ((int)i == g_app.selectedPortIdx), true});
    }
  }
  const int cmd = ownerdraw_ui::showThemedPopupMenu(g_app.hwnd, anchorX, anchorY, items, g_app.scale);
  g_app.inModalDialog = false;
  if (cmd >= 1000 && (cmd - 1000) < (int)g_app.ports.size()) {
    g_app.selectedPortIdx = cmd - 1000;
    InvalidateRect(g_app.hwnd, nullptr, FALSE);
  }
}

void openThemePopupMenu(int anchorX, int anchorY) {
  g_app.inModalDialog = true;
  const int activeIdx = gd_studio::theme_v246::activeStudioThemeIndex();
  std::vector<ownerdraw_ui::ThemedMenuItem> items;
  for (int i = 0; i < (int)gd_studio::theme_v246::STUDIO_THEME_COUNT; ++i) {
    items.push_back({2000 + i, gd_studio::theme_v246::kStudioThemes[i].name, (i == activeIdx), true});
  }
  const int cmd = ownerdraw_ui::showThemedPopupMenu(g_app.hwnd, anchorX, anchorY, items, g_app.scale);
  g_app.inModalDialog = false;
  if (cmd >= 2000 && (cmd - 2000) < (int)gd_studio::theme_v246::STUDIO_THEME_COUNT) {
    gd_studio::theme_v246::setStudioTheme(cmd - 2000, true);
    ownerdraw_ui::applyImmersiveDarkWindowChrome(g_app.hwnd);
    setStatus(std::wstring(L"Interface Theme set to: ") +
                  gd_studio::theme_v246::activeStudioThemeName() + L" (saved).",
              COL_TEAL);
    InvalidateRect(g_app.hwnd, nullptr, FALSE);
  }
}

// ============================================================================
// Saab ICM2 Custom Four-Page Dynamic-Height Renderer (Per-Monitor DPI v2)
// ============================================================================
template <typename BodyFn>
float drawDynamicCard(Gdiplus::Graphics &gTarget, Gdiplus::Graphics &gMeasure,
                      float contentX, float y, float contentW,
                      Gdiplus::ARGB borderCol, float borderW, float bottomPad,
                      BodyFn &&emitBody) {
  const size_t hitsBefore       = g_app.hits.size();
  const int idBefore            = g_app.nextAutoHitId;
  const Gdiplus::RectF slBefore = g_app.sliderTrackRc;

  const float endCyMeasure = emitBody(gMeasure);
  const float cardH        = std::max(S(56.0f), (endCyMeasure - y) + bottomPad);

  g_app.hits.resize(hitsBefore);
  g_app.nextAutoHitId = idBefore;
  g_app.sliderTrackRc = slBefore;

  fillRoundRect(gTarget, Gdiplus::RectF(contentX, y, contentW, cardH), S(11.0f),
                COL_BG_CARD, borderCol, borderW);
  (void)emitBody(gTarget);
  return cardH;
}

float measureWrappedTextHeight(Gdiplus::Graphics &g, const std::wstring &txt,
                               Gdiplus::Font *font, float width, float minH) {
  if (txt.empty()) return minH;
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(Gdiplus::StringAlignmentNear);
  fmt.SetLineAlignment(Gdiplus::StringAlignmentNear);
  Gdiplus::RectF boundRc;
  g.MeasureString(txt.c_str(), -1, font, Gdiplus::RectF(0.0f, 0.0f, std::max(S(80.0f), width), S(400.0f)), &fmt, &boundRc);
  return std::max(minH, std::ceil(boundRc.Height) + S(2.0f));
}

void renderCardHeader(Gdiplus::Graphics &g, Gdiplus::Font *fHdr, Gdiplus::Font *fSub,
                      float x, float &y, float w, const std::wstring &title,
                      const std::wstring &subtitle, Gdiplus::ARGB accentCol = COL_EMERALD,
                      const std::wstring &rightBadge = L"") {
  Gdiplus::RectF bar(x, y + S(3), S(4.5f), S(24.0f));
  fillRoundRect(g, bar, S(2.0f), accentCol);

  float badgeW = 0.0f;
  if (!rightBadge.empty()) {
    badgeW = S(178.0f);
    Gdiplus::RectF rcBadge(x + w - badgeW, y + S(1), badgeW, S(28.0f));
    fillRoundRect(g, rcBadge, S(6.0f), COL_AMBER_BG, COL_AMBER, S(1.3f));
    drawText(g, rightBadge, fSub, rcBadge, COL_AMBER, Gdiplus::StringAlignmentCenter);
  }

  drawText(g, title, fHdr, Gdiplus::RectF(x + S(14), y, std::max(S(120.0f), w - S(18) - badgeW), S(30)), COL_TEXT_PRIMARY);
  y += S(31);
  if (!subtitle.empty()) {
    const float subW = std::max(S(120.0f), w - S(18));
    const float subH = measureWrappedTextHeight(g, subtitle, fSub, subW, S(22.0f));
    drawText(g, subtitle, fSub, Gdiplus::RectF(x + S(14), y, subW, subH), COL_TEXT_SECONDARY,
             Gdiplus::StringAlignmentNear, Gdiplus::StringAlignmentNear, false);
    y += subH + S(6.0f);
  } else {
    y += S(6.0f);
  }
}

void renderAccordionHeader(Gdiplus::Graphics &g, Gdiplus::Font *fHdr, Gdiplus::Font *fSub,
                           Gdiplus::Font *fSubBold, float x, float &y, float w,
                           bool expanded, const std::wstring &title, const std::wstring &subtitle,
                           Gdiplus::ARGB accentCol, const std::wstring &pillText,
                           Gdiplus::ARGB pillBg, Gdiplus::ARGB pillBdr, Gdiplus::ARGB pillFg,
                           bool hasSwatch, uint32_t swatchRgb, std::function<void()> onToggle) {
  const float hdrTop = y;
  Gdiplus::RectF bar(x, y + S(3), S(4.5f), S(26.0f));
  fillRoundRect(g, bar, S(2.0f), accentCol);

  // [+] / [-] Accordion Chevron Pill
  Gdiplus::RectF rcChev(x + S(12), y + S(1), S(42), S(28));
  fillRoundRect(g, rcChev, S(6.0f), expanded ? COL_BG_CTRL_HOVER : COL_BG_CTRL, accentCol, S(1.3f));
  drawText(g, expanded ? L"[\u2212]" : L"[+]", fSubBold, rcChev, COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);

  // Live Status Pill on Right of Accordion Header
  float pillW = 0.0f;
  if (!pillText.empty()) {
    Gdiplus::RectF boundRc;
    Gdiplus::StringFormat mFmt;
    mFmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    g.MeasureString(pillText.c_str(), -1, fSubBold, Gdiplus::PointF(0.0f, 0.0f), &mFmt, &boundRc);
    const float swPad = hasSwatch ? S(30.0f) : 0.0f;
    pillW = std::clamp(std::ceil(boundRc.Width) + S(24.0f) + swPad, S(112.0f), S(330.0f));

    Gdiplus::RectF rcPill(x + w - pillW, y + S(1), pillW, S(28));
    fillRoundRect(g, rcPill, S(7.0f), pillBg, pillBdr, S(1.3f));
    if (hasSwatch) {
      Gdiplus::RectF rcSw(rcPill.X + S(8), rcPill.Y + S(5), S(22), S(18));
      Gdiplus::GraphicsPath swPath;
      addRoundedRectPath(swPath, rcSw, S(4.0f));
      Gdiplus::SolidBrush swBr(rgb24ToColor(swatchRgb));
      g.FillPath(&swBr, &swPath);
      Gdiplus::Pen swPen(argbToColor(COL_TEXT_PRIMARY), S(1.0f));
      g.DrawPath(&swPen, &swPath);
      drawText(g, pillText, fSubBold,
               Gdiplus::RectF(rcPill.X + S(35), rcPill.Y, rcPill.Width - S(41), rcPill.Height),
               pillFg, Gdiplus::StringAlignmentNear, Gdiplus::StringAlignmentCenter);
    } else {
      drawText(g, pillText, fSubBold, rcPill, pillFg, Gdiplus::StringAlignmentCenter);
    }
  }

  const float titleX = x + S(62);
  const float titleW = std::max(S(120.0f), w - S(70) - pillW);
  drawText(g, title, fHdr, Gdiplus::RectF(titleX, y, titleW, S(30)), COL_TEXT_PRIMARY);
  y += S(32.0f);

  if (!subtitle.empty()) {
    const float subW = std::max(S(120.0f), w - S(66));
    const float subH = measureWrappedTextHeight(g, subtitle, fSub, subW, S(21.0f));
    drawText(g, subtitle, fSub, Gdiplus::RectF(titleX, y, subW, subH), COL_TEXT_SECONDARY,
             Gdiplus::StringAlignmentNear, Gdiplus::StringAlignmentNear, false);
    y += subH + S(4.0f);
  }

  registerHit(Gdiplus::RectF(x, hdrTop, w, y - hdrTop), false, std::move(onToggle));

  if (expanded) {
    Gdiplus::Pen divPen(argbToColor(COL_BORDER_SUBTLE), S(1.0f));
    g.DrawLine(&divPen, x, y + S(4.0f), x + w, y + S(4.0f));
    y += S(14.0f);
  }
}

void drawRowLabel(Gdiplus::Graphics &g, Gdiplus::Font *fLbl, Gdiplus::Font *fSub,
                  float x, float y, float labelW, float rowH,
                  const std::wstring &title, const std::wstring &helper = L"") {
  if (helper.empty()) {
    drawText(g, title, fLbl, Gdiplus::RectF(x, y, labelW, rowH), COL_TEXT_PRIMARY);
  } else {
    drawText(g, title, fLbl, Gdiplus::RectF(x, y + S(3), labelW, S(24)), COL_TEXT_PRIMARY,
             Gdiplus::StringAlignmentNear, Gdiplus::StringAlignmentCenter);
    drawText(g, helper, fSub, Gdiplus::RectF(x, y + S(26), labelW, S(20)), COL_TEXT_SECONDARY,
             Gdiplus::StringAlignmentNear, Gdiplus::StringAlignmentCenter);
  }
}

// ----------------------------------------------------------------------------
// PAGE 1: DONGLE & SETUP (CLICK-TO-EXPAND ACCORDION CARDS)
// ----------------------------------------------------------------------------
float renderPage1Content(Gdiplus::Graphics &gTarget, float contentX, float startY, float contentW,
                         Gdiplus::Font *fHdr, Gdiplus::Font *fBody, Gdiplus::Font *fBodyBold,
                         Gdiplus::Font *fSub, Gdiplus::Font *fSubBold) {
  Gdiplus::Bitmap measureBmp(1, 1, PixelFormat32bppARGB);
  Gdiplus::Graphics gMeasure(&measureBmp);
  gMeasure.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  gMeasure.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

  float y = startY;
  const float pad   = S(22.0f);
  const float rowH  = S(50.0f);
  const float gapY  = S(8.0f);
  const float cx    = contentX + pad;
  const float cw    = contentW - pad * 2.0f;
  const float ctrlW = std::min(S(470.0f), cw * 0.48f);
  const float ctrlX = cx + cw - ctrlW;
  const float lblW  = cw - ctrlW - S(16.0f);

  renderPageTopSubBar(
      gTarget, fSubBold, fBodyBold, contentX, y, contentW,
      L"Gunk Dongle\u2122 Hardware Theme, Wireless BLE 5.0 & 3-Second PRNG CRC-32 USB-C Cable Analyzer.",
      COL_EMERALD,
      []() { g_app.p1LedExpanded = g_app.p1BleExpanded = g_app.p1CableExpanded = true; },
      []() { g_app.p1LedExpanded = g_app.p1BleExpanded = g_app.p1CableExpanded = false; g_app.hexEditing = false; },
      manual_ui::MAN_CH_HARDWARE_PINOUT);

  // CARD A: DONGLE LED THEME / COLOR (Default collapsed at launch)
  {
    const bool ledOn   = (g_app.ledDraft.led_enabled != 0U);
    const int bright   = std::clamp<int>(g_app.ledDraft.brightness_pct, 10, 100);
    const wchar_t *mSt = ((g_app.ledDraft.idle_style & GD_LED_STYLE_STATIC_BIT) != 0U) ? L"STATIC" : L"PULSING";
    std::wstring ledPill = ledOn
                               ? (L"#" + formatHexRgb(g_app.ledDraft.idle_rgb) + L" \u2022 " + std::to_wstring(bright) + L"% \u2022 " + mSt)
                               : (L"MAIN LED OFF \u2022 #" + formatHexRgb(g_app.ledDraft.idle_rgb));
    const Gdiplus::ARGB ledPillBg  = ledOn ? COL_EMERALD_BG : COL_BG_CTRL;
    const Gdiplus::ARGB ledPillBdr = ledOn ? COL_EMERALD : COL_BORDER_CARD;

    const float cardAH = drawDynamicCard(
        gTarget, gMeasure, contentX, y, contentW, COL_BORDER_CARD, S(1.3f),
        g_app.p1LedExpanded ? S(20.0f) : S(14.0f),
        [&](Gdiplus::Graphics &g) -> float {
          float cy = y + S(16.0f);
          renderAccordionHeader(
              g, fHdr, fSub, fSubBold, cx, cy, cw, g_app.p1LedExpanded,
              L"DONGLE LED THEME / COLOR",
              L"Custom idle/protocol colors with shared PWM scaling across GPIO8 RGB LED & GPIO15 BT Status LED.",
              COL_EMERALD, ledPill, ledPillBg, ledPillBdr, COL_TEXT_PRIMARY,
              true, g_app.ledDraft.idle_rgb, []() {
                g_app.p1LedExpanded = !g_app.p1LedExpanded;
                if (!g_app.p1LedExpanded) g_app.hexEditing = false;
              });
          if (!g_app.p1LedExpanded) return cy;

          // 1. Main LED
          drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
                       L"Main LED", L"Master onboard WS2812 RGB status LED (GPIO8)");
          drawPillToggle(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(190), cy + S(4), S(190), S(42)),
                         g_app.ledDraft.led_enabled != 0U, true, [](bool on) {
                           g_app.ledDraft.led_enabled = on ? 1U : 0U;
                         });
          cy += rowH + gapY;

          // 2. BT Status LED
          const bool btLedOn = ((g_app.ledDraft.idle_style & GD_LED_BLE_PIN15_OFF_BIT) == 0U);
          drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
                       L"BT Status LED", L"Dedicated Bluetooth indicator LED on GPIO15 (1 Hz blink / TX flicker)");
          drawPillToggle(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(190), cy + S(4), S(190), S(42)),
                         btLedOn, true, [](bool on) {
                           if (on) g_app.ledDraft.idle_style &= (uint8_t)~GD_LED_BLE_PIN15_OFF_BIT;
                           else    g_app.ledDraft.idle_style |= (uint8_t)GD_LED_BLE_PIN15_OFF_BIT;
                         });
          cy += rowH + gapY;

          // 3. Universal MAIN LED SEND / RECEIVE STATUS
          int txrxLedMode = 0;
          if ((g_app.ledDraft.idle_style & GD_LED_MAIN_TXRX_OFF_BIT) != 0U) txrxLedMode = 2;
          else if ((g_app.ledDraft.idle_style & GD_LED_TXRX_TX_ONLY_BIT) != 0U) txrxLedMode = 1;
          drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
                       L"MAIN LED SEND / RECEIVE STATUS",
                       L"Universal 28 ms ON / 28 ms cooldown data strobe across USB-C, BLE, J2534, D-PDU, ELM, SLCAN & K-Line");
          drawSegmentedSelector(g, fBody, Gdiplus::RectF(ctrlX, cy + S(4), ctrlW, S(42)),
                                {L"FLASH TX + RX", L"FLASH TX ONLY", L"OFF"}, txrxLedMode, [](int sel) {
                                  g_app.ledDraft.idle_style &= (uint8_t)~(GD_LED_BLE_ALWAYS_BLUE_BIT |
                                                                          GD_LED_MAIN_TXRX_OFF_BIT |
                                                                          GD_LED_TXRX_TX_ONLY_BIT);
                                  if (sel == 1)      g_app.ledDraft.idle_style |= GD_LED_TXRX_TX_ONLY_BIT;
                                  else if (sel == 2) g_app.ledDraft.idle_style |= GD_LED_MAIN_TXRX_OFF_BIT;
                                });
          cy += rowH + gapY;

          // 3b. Main LED TX / RX Flash Color
          drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
                       L"Main LED TX / RX Flash Color",
                       L"Pickable packet-activity strobe color (default #00C8FF Cyan; PREVIEW demonstrates live blinking)");
          {
            Gdiplus::RectF rcSwatch(ctrlX, cy + S(4), S(146), S(42));
            Gdiplus::RectF rcHex(ctrlX + S(156), cy + S(4), S(162), S(42));
            Gdiplus::RectF rcPrev(ctrlX + S(328), cy + S(4), ctrlW - S(328), S(42));

            Gdiplus::GraphicsPath swPath;
            addRoundedRectPath(swPath, rcSwatch, S(7.0f));
            Gdiplus::SolidBrush swBr(rgb24ToColor(g_app.ledDraft.txrx_rgb));
            g.FillPath(&swBr, &swPath);
            Gdiplus::Pen swPen(argbToColor(COL_TEXT_PRIMARY), S(1.4f));
            g.DrawPath(&swPen, &swPath);
            drawText(g, L"PICK COLOR", fBodyBold, rcSwatch,
                     (((g_app.ledDraft.txrx_rgb >> 8) & 0xFFU) > 155U) ? 0xFF101418 : COL_TEXT_PRIMARY,
                     Gdiplus::StringAlignmentCenter);
            registerHit(rcSwatch, false, []() {
              pickRgbColorDialog(g_app.ledDraft.txrx_rgb, L"Main LED TX / RX Flash Color", true);
            });

            fillRoundRect(g, rcHex, S(7.0f), g_app.txrxHexEditing ? COL_BG_CTRL_HOVER : COL_BG_CTRL,
                          g_app.txrxHexEditing ? COL_CYAN : COL_BORDER_CARD, S(1.4f));
            drawText(g, L"#" + g_app.txrxHexEditBuf + (g_app.txrxHexEditing ? L"|" : L""), fBodyBold, rcHex,
                     COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
            registerHit(rcHex, false, []() {
              g_app.hexEditing     = false;
              g_app.txrxHexEditing = true;
              g_app.txrxHexEditBuf = formatHexRgb(g_app.ledDraft.txrx_rgb);
              setStatus(L"Editing TX/RX Flash RGB Hex \u2014 type 6 hex digits (0-9, A-F) and press ENTER to strobe-preview on dongle.", COL_CYAN);
            }, HIT_TXRX_HEX_INPUT);

            drawButton(g, fBodyBold, rcPrev, L"PREVIEW", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY, false, true, []() {
              g_app.txrxHexEditing = false;
              applyHexInputToTxrxRgb(true);
              if (!g_app.isConnected) {
                setStatus(L"Connect Gunk Dongle over USB-C to strobe-preview TX/RX color on hardware.", COL_AMBER);
              }
            });
          }
          cy += rowH + gapY;

          // 4. LED Brightness
          int brightPct = std::clamp<int>(g_app.ledDraft.brightness_pct, 10, 100);
          drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
                       L"LED Brightness", L"10% to 100% quadratic/gamma dimming for BOTH Main RGB & BT LEDs");
          {
            const float btnStepW = S(52.0f);
            const float pctBoxW  = S(80.0f);
            Gdiplus::RectF rcDec(ctrlX, cy + S(4), btnStepW, S(42));
            Gdiplus::RectF rcTrack(ctrlX + btnStepW + S(10), cy + S(17),
                                   ctrlW - btnStepW * 2.0f - pctBoxW - S(28), S(16));
            Gdiplus::RectF rcInc(rcTrack.X + rcTrack.Width + S(10), cy + S(4), btnStepW, S(42));
            Gdiplus::RectF rcPct(ctrlX + ctrlW - pctBoxW, cy + S(4), pctBoxW, S(42));

            drawButton(g, fBodyBold, rcDec, L"\u22125%", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, false, true, []() {
              g_app.ledDraft.brightness_pct = (uint8_t)std::clamp<int>((int)g_app.ledDraft.brightness_pct - 5, 10, 100);
            });

            g_app.sliderTrackRc = rcTrack;
            fillRoundRect(g, rcTrack, S(8.0f), COL_BG_CTRL, COL_BORDER_CARD, S(1.0f));
            const float tNorm = (float)(brightPct - 10) / 90.0f;
            const float fillW = std::max(S(12.0f), rcTrack.Width * tNorm);
            fillRoundRect(g, Gdiplus::RectF(rcTrack.X, rcTrack.Y, fillW, rcTrack.Height), S(8.0f), COL_EMERALD);

            const float knobR = S(11.0f);
            const float knobX = rcTrack.X + rcTrack.Width * tNorm;
            const float knobY = rcTrack.Y + rcTrack.Height * 0.5f;
            Gdiplus::SolidBrush knobBr(argbToColor(COL_TEXT_PRIMARY));
            g.FillEllipse(&knobBr, knobX - knobR, knobY - knobR, knobR * 2.0f, knobR * 2.0f);

            registerHit(Gdiplus::RectF(rcTrack.X - S(6), cy + S(2), rcTrack.Width + S(12), S(46)),
                        false, nullptr, HIT_BRIGHT_SLIDER);

            drawButton(g, fBodyBold, rcInc, L"+5%", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, false, true, []() {
              g_app.ledDraft.brightness_pct = (uint8_t)std::clamp<int>((int)g_app.ledDraft.brightness_pct + 5, 10, 100);
            });

            fillRoundRect(g, rcPct, S(7.0f), COL_EMERALD_BG, COL_EMERALD, S(1.0f));
            wchar_t pbuf[16];
            swprintf(pbuf, 16, L"%d%%", brightPct);
            drawText(g, pbuf, fBodyBold, rcPct, COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
          }
          cy += rowH + gapY;

          // 5. Main LED Idle Color
          drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
                       L"Main LED Idle Color", L"Click color swatch for Windows Color Picker or type #RRGGBB hex");
          {
            Gdiplus::RectF rcSwatch(ctrlX, cy + S(4), S(146), S(42));
            Gdiplus::RectF rcHex(ctrlX + S(156), cy + S(4), S(162), S(42));
            Gdiplus::RectF rcPrev(ctrlX + S(328), cy + S(4), ctrlW - S(328), S(42));

            Gdiplus::GraphicsPath swPath;
            addRoundedRectPath(swPath, rcSwatch, S(7.0f));
            Gdiplus::SolidBrush swBr(rgb24ToColor(g_app.ledDraft.idle_rgb));
            g.FillPath(&swBr, &swPath);
            Gdiplus::Pen swPen(argbToColor(COL_TEXT_PRIMARY), S(1.4f));
            g.DrawPath(&swPen, &swPath);
            drawText(g, L"PICK COLOR", fBodyBold, rcSwatch,
                     (((g_app.ledDraft.idle_rgb >> 8) & 0xFFU) > 155U) ? 0xFF101418 : COL_TEXT_PRIMARY,
                     Gdiplus::StringAlignmentCenter);
            registerHit(rcSwatch, false, []() {
              pickRgbColorDialog(g_app.ledDraft.idle_rgb, L"Main LED Idle Color");
            });

            fillRoundRect(g, rcHex, S(7.0f), g_app.hexEditing ? COL_BG_CTRL_HOVER : COL_BG_CTRL,
                          g_app.hexEditing ? COL_CYAN : COL_BORDER_CARD, S(1.4f));
            drawText(g, L"#" + g_app.hexEditBuf + (g_app.hexEditing ? L"|" : L""), fBodyBold, rcHex,
                     COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
            registerHit(rcHex, false, []() {
              g_app.txrxHexEditing = false;
              g_app.hexEditing     = true;
              g_app.hexEditBuf     = formatHexRgb(g_app.ledDraft.idle_rgb);
              setStatus(L"Editing Idle RGB Hex \u2014 type 6 hex digits (0-9, A-F) and press ENTER to preview on dongle.", COL_CYAN);
            }, HIT_HEX_INPUT);

            drawButton(g, fBodyBold, rcPrev, L"PREVIEW", COL_BG_CTRL_HOVER, COL_TEAL, COL_TEXT_PRIMARY, false, true, []() {
              g_app.hexEditing = false;
              applyHexInputToIdleRgb(true);
              if (!g_app.isConnected) {
                setStatus(L"Connect Gunk Dongle over USB-C to preview RGB color on hardware.", COL_AMBER);
              }
            });
          }
          cy += rowH + gapY;

          // 6. Main LED Idle Mode
          const int idleModeIdx = ((g_app.ledDraft.idle_style & GD_LED_STYLE_STATIC_BIT) != 0U) ? 0 : 1;
          drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
                       L"Main LED Idle Mode", L"Steady solid glow vs smooth 3.2-second sine-wave breathing");
          drawSegmentedSelector(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(300), cy + S(4), S(300), S(42)),
                                {L"STATIC", L"PULSING"}, idleModeIdx, [](int sel) {
                                  if (sel == 0) g_app.ledDraft.idle_style |= GD_LED_STYLE_STATIC_BIT;
                                  else          g_app.ledDraft.idle_style &= (uint8_t)~GD_LED_STYLE_STATIC_BIT;
                                });
          cy += rowH + gapY;

          // 7. Protocol LEDs
          drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
                       L"Protocol LEDs", L"Per-protocol active RGB colors across all 8 modem modes");
          drawButton(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(340), cy + S(4), S(340), S(42)),
                     g_app.protoExpanded ? L"HIDE PROTOCOL COLORS \u25B2" : L"CUSTOMIZE PROTOCOL COLORS... \u25BC",
                     COL_BG_CTRL_HOVER, COL_TEAL, COL_TEXT_PRIMARY, false, true, []() {
                       g_app.protoExpanded = !g_app.protoExpanded;
                     });
          cy += rowH + S(10.0f);

          if (g_app.protoExpanded) {
            fillRoundRect(g, Gdiplus::RectF(cx, cy, cw, S(222.0f)), S(9.0f), COL_BG_ROW_ALT, COL_BORDER_SUBTLE, S(1.0f));
            const float colW  = (cw - S(36.0f)) * 0.5f;
            const float itemH = S(46.0f);
            for (int slot = 0; slot < 8; ++slot) {
              const int col = slot % 2;
              const int row = slot / 2;
              const float ix = cx + S(12.0f) + (float)col * (colW + S(12.0f));
              const float iy = cy + S(10.0f) + (float)row * (itemH + S(6.0f));

              Gdiplus::RectF rcItem(ix, iy, colW, itemH);
              fillRoundRect(g, rcItem, S(7.0f), COL_BG_CTRL, COL_BORDER_CARD, S(1.0f));

              Gdiplus::RectF rcSw(ix + S(8), iy + S(7), S(46), itemH - S(14));
              Gdiplus::GraphicsPath sp;
              addRoundedRectPath(sp, rcSw, S(5.0f));
              Gdiplus::SolidBrush sbr(rgb24ToColor(g_app.ledDraft.proto_rgb[slot]));
              g.FillPath(&sbr, &sp);
              Gdiplus::Pen spen(argbToColor(COL_TEXT_PRIMARY), S(1.0f));
              g.DrawPath(&spen, &sp);

              drawText(g, kProtoSlotNames[slot], fBody, Gdiplus::RectF(ix + S(62), iy, colW - S(156), itemH), COL_TEXT_PRIMARY);
              drawText(g, L"#" + formatHexRgb(g_app.ledDraft.proto_rgb[slot]), fBodyBold,
                       Gdiplus::RectF(ix + colW - S(92), iy, S(84), itemH), COL_TEXT_SECONDARY, Gdiplus::StringAlignmentFar);

              registerHit(rcItem, false, [slot]() {
                pickRgbColorDialog(g_app.ledDraft.proto_rgb[slot], kProtoSlotNames[slot]);
              });
            }
            cy += S(234.0f);
          }

          // 9. SAVE LED SETTINGS + RESET TO DEFAULTS
          drawButton(g, fBodyBold, Gdiplus::RectF(cx, cy + S(4), S(260), S(46)),
                     L"SAVE LED SETTINGS", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, false, true, actionSaveLeds);
          drawButton(g, fBodyBold, Gdiplus::RectF(cx + S(274), cy + S(4), S(260), S(46)),
                     L"RESET TO DEFAULTS", COL_BG_CTRL_HOVER, COL_AMBER, COL_TEXT_PRIMARY, false, true, actionResetLeds);
          cy += S(50.0f);
          return cy;
        });
    y += cardAH + S(18.0f);
  }

  // CARD B: STANDALONE WIRELESS & PAIRING
  {
    const bool bleOn = (g_app.bleDraft.ble_enabled != 0U);
    const std::wstring blePill   = bleOn ? L"BLE ON" : L"BLE OFF";
    const Gdiplus::ARGB bleBg    = bleOn ? COL_EMERALD_BG : COL_AMBER_BG;
    const Gdiplus::ARGB bleBdr   = bleOn ? COL_EMERALD : COL_AMBER;

    const float cardBH = drawDynamicCard(
        gTarget, gMeasure, contentX, y, contentW, COL_BORDER_CARD, S(1.3f),
        g_app.p1BleExpanded ? S(20.0f) : S(14.0f),
        [&](Gdiplus::Graphics &g) -> float {
          float cy = y + S(16.0f);
          renderAccordionHeader(
              g, fHdr, fSub, fSubBold, cx, cy, cw, g_app.p1BleExpanded,
              L"STANDALONE WIRELESS & PAIRING",
              L"Open single-client BLE ELM327: auto-mutes whenever USB-C is active on a PC, and resumes 150 ms after unplug.",
              COL_CYAN, blePill, bleBg, bleBdr, COL_TEXT_PRIMARY,
              false, 0U, []() { g_app.p1BleExpanded = !g_app.p1BleExpanded; });
          if (!g_app.p1BleExpanded) return cy;

          drawRowLabel(g, fBodyBold, fSub, cx, cy, cw - S(210), rowH,
                       L"Dongle Bluetooth (Standalone OBD-II)",
                       L"Master radio toggle when unplugged from USB-C (recoverable via USB-C or 3s BOOT reset)");
          drawPillToggle(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(190), cy + S(4), S(190), S(42)),
                         g_app.bleDraft.ble_enabled != 0U, true, actionToggleDongleBluetooth);
          cy += rowH + gapY;

          drawRowLabel(g, fBodyBold, fSub, cx, cy, cw - S(280), rowH,
                       L"Clear Saved Phone Pairings",
                       L"Wipes bonded mobile BLE peers (clear_bonds = 2) and disconnects active ELM327 phone");
          drawButton(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(260), cy + S(4), S(260), S(42)),
                     L"UNPAIR ALL PHONES", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY, false, true, actionUnpairPhones);
          cy += rowH + S(12.0f);

          const std::wstring warnStr =
              L"v3.0.0 WIRELESS STAGE-TO-FLASH READY: Windows Bluetooth LE & GunkDiag Handheld BLE 5.0 pre-stage "
              L"module updates and firmware OTA images into GunkDong internal flash with full SHA-256 verification before writing.";
          const float warnH = std::max(S(46.0f), measureWrappedTextHeight(g, warnStr, fSubBold, cw - S(28.0f), S(24.0f)) + S(14.0f));
          Gdiplus::RectF rcWarn(cx, cy, cw, warnH);
          fillRoundRect(g, rcWarn, S(8.0f), COL_EMERALD_BG, COL_EMERALD, S(1.3f));
          drawText(g, warnStr, fSubBold,
                   Gdiplus::RectF(rcWarn.X + S(14), rcWarn.Y, rcWarn.Width - S(28), rcWarn.Height),
                   COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter, false);
          cy += warnH;
          return cy;
        });
    y += cardBH + S(18.0f);
  }

  // CARD C: BUILT-IN USB-C CABLE TESTER
  {
    std::wstring cblPill  = L"READY";
    Gdiplus::ARGB cblBg   = COL_BG_CTRL;
    Gdiplus::ARGB cblBdr  = COL_TEAL;
    if (g_app.cableRunning) {
      cblPill = L"TESTING (" + std::to_wstring(g_app.cableDone) + L"/200)";
      cblBg   = COL_CYAN_BG;
      cblBdr  = COL_CYAN;
    } else if (g_app.cableRes.ran) {
      if (g_app.cableRes.passed) {
        cblPill = L"PASS (" + std::to_wstring(g_app.cableRes.frames_passed) + L"/200)";
        cblBg   = COL_EMERALD_BG;
        cblBdr  = COL_EMERALD;
      } else if (g_app.cableRes.warn) {
        cblPill = L"WARN (" + std::to_wstring(g_app.cableRes.frames_passed) + L"/200)";
        cblBg   = COL_AMBER_BG;
        cblBdr  = COL_AMBER;
      } else {
        cblPill = L"FAIL";
        cblBg   = COL_DANGER_BG;
        cblBdr  = COL_DANGER;
      }
    }

    const float cardCH = drawDynamicCard(
        gTarget, gMeasure, contentX, y, contentW, COL_BORDER_CARD, S(1.3f),
        g_app.p1CableExpanded ? S(20.0f) : S(14.0f),
        [&](Gdiplus::Graphics &g) -> float {
          float cy = y + S(16.0f);
          renderAccordionHeader(
              g, fHdr, fSub, fSubBold, cx, cy, cw, g_app.p1CableExpanded,
              L"BUILT-IN USB-C CABLE TESTER",
              L"Streams 200 ascending COBS frames (32 B to 1024 B) with bidirectional CRC-16 & IEEE CRC-32 echo verification.",
              COL_TEAL, cblPill, cblBg, cblBdr, COL_TEXT_PRIMARY,
              false, 0U, []() { g_app.p1CableExpanded = !g_app.p1CableExpanded; });
          if (!g_app.p1CableExpanded) return cy;

          const float btnW = S(280.0f);
          drawButton(g, fBodyBold, Gdiplus::RectF(cx, cy, btnW, S(46)),
                     g_app.cableRunning ? L"TESTING CABLE..." : L"RUN USB-C CABLE TEST",
                     COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, false,
                     !g_app.busyWorker.load() && !g_app.tcm.isWorkerBusy(),
                     actionRunCableTest);

          Gdiplus::RectF rcProg(cx + btnW + S(18), cy + S(9), cw - btnW - S(18), S(28));
          fillRoundRect(g, rcProg, S(8.0f), COL_BG_CTRL, COL_BORDER_CARD, S(1.0f));
          float pct = g_app.cableRunning
                          ? ((float)g_app.cableDone / (float)std::max(1U, g_app.cableTotal))
                          : (g_app.cableRes.ran ? ((float)g_app.cableRes.frames_passed / 200.0f) : 0.0f);
          if (pct > 0.0f) {
            Gdiplus::ARGB pCol = g_app.cableRunning ? COL_CYAN
                                                    : (g_app.cableRes.passed ? COL_EMERALD
                                                                             : (g_app.cableRes.warn ? COL_AMBER : COL_DANGER));
            fillRoundRect(g, Gdiplus::RectF(rcProg.X, rcProg.Y, std::max(S(14.0f), rcProg.Width * pct), rcProg.Height),
                          S(8.0f), pCol);
          }
          wchar_t progTxt[64];
          if (g_app.cableRunning) swprintf(progTxt, 64, L"%u / %u FRAMES", g_app.cableDone, g_app.cableTotal);
          else if (g_app.cableRes.ran) swprintf(progTxt, 64, L"%u / 200 FRAMES COMPLETE", g_app.cableRes.frames_passed);
          else swprintf(progTxt, 64, L"READY (200-FRAME BURST)");
          drawText(g, progTxt, fSub, rcProg, COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
          cy += S(58.0f);

          {
            const float boxW = (cw - S(24.0f)) / 3.0f;
            const float boxH = S(58.0f);
            Gdiplus::RectF b1(cx, cy, boxW, boxH);
            Gdiplus::RectF b2(cx + boxW + S(12), cy, boxW, boxH);
            Gdiplus::RectF b3(cx + (boxW + S(12)) * 2.0f, cy, boxW, boxH);
            fillRoundRect(g, b1, S(8.0f), COL_BG_CTRL, COL_BORDER_SUBTLE);
            fillRoundRect(g, b2, S(8.0f), COL_BG_CTRL, COL_BORDER_SUBTLE);
            fillRoundRect(g, b3, S(8.0f), COL_BG_CTRL, COL_BORDER_SUBTLE);

            wchar_t v1[96] = L"\u2014 / 200  (0 CRC Errors)";
            wchar_t v2[96] = L"Min \u2014 / Avg \u2014 / Max \u2014 ms";
            wchar_t v3[96] = L"\u2014 KB/s";
            if (g_app.cableRes.ran) {
              swprintf(v1, 96, L"%u / %u  (%u CRC Errors)", g_app.cableRes.frames_passed, g_app.cableRes.frames_total, g_app.cableRes.crc_errors);
              swprintf(v2, 96, L"%.2f / %.2f / %.2f ms", g_app.cableRes.min_rtt_ms, g_app.cableRes.avg_rtt_ms, g_app.cableRes.max_rtt_ms);
              swprintf(v3, 96, L"%.1f KB/s", g_app.cableRes.throughput_kbps);
            }

            drawText(g, L"FRAMES PASSED & CRC", fSub, Gdiplus::RectF(b1.X + S(12), b1.Y + S(5), b1.Width - S(20), S(18)), COL_TEXT_SECONDARY);
            drawText(g, v1, fBodyBold, Gdiplus::RectF(b1.X + S(12), b1.Y + S(25), b1.Width - S(20), S(26)), COL_TEXT_PRIMARY);

            drawText(g, L"ROUND-TRIP LATENCY (MIN / AVG / MAX)", fSub, Gdiplus::RectF(b2.X + S(12), b2.Y + S(5), b2.Width - S(20), S(18)), COL_TEXT_SECONDARY);
            drawText(g, v2, fBodyBold, Gdiplus::RectF(b2.X + S(12), b2.Y + S(25), b2.Width - S(20), S(26)), COL_TEXT_PRIMARY);

            drawText(g, L"BIDIRECTIONAL THROUGHPUT", fSub, Gdiplus::RectF(b3.X + S(12), b3.Y + S(5), b3.Width - S(20), S(18)), COL_TEXT_SECONDARY);
            drawText(g, v3, fBodyBold, Gdiplus::RectF(b3.X + S(12), b3.Y + S(25), b3.Width - S(20), S(26)), COL_TEXT_PRIMARY);
          }
          cy += S(68.0f);

          Gdiplus::RectF rcVerd(cx, cy, cw, S(44.0f));
          Gdiplus::ARGB vBg  = COL_BG_CTRL;
          Gdiplus::ARGB vBdr = COL_BORDER_SUBTLE;
          Gdiplus::ARGB vTxt = COL_TEXT_SECONDARY;
          std::wstring vStr  = L"Click RUN USB-C CABLE TEST before ECU flashing to verify data pairs & latency.";
          if (g_app.cableRes.ran) {
            vStr = g_app.cableRes.verdict;
            if (g_app.cableRes.passed)      { vBg = COL_EMERALD_BG; vBdr = COL_EMERALD; vTxt = COL_TEXT_PRIMARY; }
            else if (g_app.cableRes.warn)   { vBg = COL_AMBER_BG;   vBdr = COL_AMBER;   vTxt = COL_TEXT_PRIMARY; }
            else                            { vBg = COL_DANGER_BG;  vBdr = COL_DANGER;  vTxt = COL_TEXT_PRIMARY; }
          }
          fillRoundRect(g, rcVerd, S(8.0f), vBg, vBdr, S(1.3f));
          drawText(g, vStr, fBodyBold, rcVerd, vTxt, Gdiplus::StringAlignmentCenter);
          cy += S(44.0f);
          return cy;
        });
    y += cardCH + S(24.0f);
  }

  return y - startY;
}

// ----------------------------------------------------------------------------
// PAGE 3: COMMERCIAL WINDOWS INSTALLER, NATIVE D-PDU, K-LINE, GPIO0 VBAT & .BIN
// ----------------------------------------------------------------------------
float renderPage3Content(Gdiplus::Graphics &gTarget, float contentX, float startY, float contentW,
                         Gdiplus::Font *fHdr, Gdiplus::Font *fBody, Gdiplus::Font *fBodyBold,
                         Gdiplus::Font *fSub, Gdiplus::Font *fSubBold) {
  Gdiplus::Bitmap measureBmp(1, 1, PixelFormat32bppARGB);
  Gdiplus::Graphics gMeasure(&measureBmp);
  gMeasure.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  gMeasure.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

  float y = startY;
  const float pad = S(22.0f);
  const float cx  = contentX + pad;
  const float cw  = contentW - pad * 2.0f;

  renderPageTopSubBar(
      gTarget, fSubBold, fBodyBold, contentX, y, contentW,
      L"32-Bit SAE J2534-1/2 + ISO 22900-2 ISO 22900-2 D-PDU Drivers, Dual K-Line Routing, GPIO0 VBAT & ESP32-C6 Firmware.",
      COL_CYAN,
      []() { g_app.p5DiagExpanded = g_app.p5KlineExpanded = g_app.p5VbatExpanded = g_app.p5FwExpanded = true; },
      []() {
        g_app.p5DiagExpanded = g_app.p5KlineExpanded = g_app.p5VbatExpanded = g_app.p5FwExpanded = false;
        g_app.fastInitEditing = g_app.r1Editing = g_app.r2Editing = false;
      },
      manual_ui::MAN_CH_USBC_BLE_YIELD);

  const bool allDriversOk = g_app.j2534Status.registered && g_app.j2534Status.dpdu_registered;
  const bool canRunDriver = !g_app.busyWorker.load() && !g_app.tcm.isWorkerBusy();

  // --------------------------------------------------------------------------
  // TOP HERO CARD (ALWAYS VISIBLE): S(62.0f) 1-CLICK WINDOWS DRIVER INSTALLER
  // --------------------------------------------------------------------------
  {
    const float heroH = drawDynamicCard(
        gTarget, gMeasure, contentX, y, contentW,
        allDriversOk ? COL_EMERALD : COL_CYAN, S(1.5f), S(18.0f),
        [&](Gdiplus::Graphics &g) -> float {
          float cy = y + S(16.0f);
          renderCardHeader(
              g, fHdr, fSub, cx, cy, cw,
              L"ONE-CLICK WINDOWS DRIVER & STUDIO SUITE INSTALLER",
              L"Registers 32-bit GunkDongleJ2534.dll (WOW64 PassThruSupport.04.04) + 32-bit GunkDongleDPDU.dll (ISO 22900-2 MVCI D-PDU).",
              allDriversOk ? COL_EMERALD : COL_CYAN,
              allDriversOk ? L"DRIVERS REGISTERED" : L"ACTION RECOMMENDED");

          drawButton(g, fHdr, Gdiplus::RectF(cx, cy, cw, S(62.0f)),
                     L"INSTALL APP & WINDOWS DRIVERS (32-BIT J2534 + ISO 22900-2 D-PDU)",
                     COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
                     false, canRunDriver, []() { actionInstallJ2534(true); });
          cy += S(70.0f);

          Gdiplus::RectF rcReg(cx, cy, cw, S(48.0f));
          fillRoundRect(g, rcReg, S(8.0f), COL_BG_CTRL,
                        allDriversOk ? COL_EMERALD : COL_AMBER, S(1.1f));
          std::wstring regLine1;
          if (allDriversOk) {
            wchar_t rbuf[256];
            swprintf(rbuf, 256,
                     L"J2534: REGISTERED (v%ls)   \u2022   ISO 22900-2 D-PDU: REGISTERED (%ls)   \u2022   K-Line: %ls",
                     g_app.j2534Status.dll_version.c_str(),
                     g_app.j2534Status.dpdu_root_path.c_str(),
                     g_app.j2534Status.kline_reg_enabled ? L"ON (1)" : L"CAN-ONLY (0)");
            regLine1 = rbuf;
          } else {
            regLine1 = L"WINDOWS DRIVERS NOT FULLY REGISTERED  \u2022  Click the large green hero button above to install 32-bit J2534 + ISO 22900-2 D-PDU.";
          }
          drawText(g, regLine1, fSubBold,
                   Gdiplus::RectF(rcReg.X + S(14), rcReg.Y, rcReg.Width - S(28), rcReg.Height),
                   allDriversOk ? COL_EMERALD : COL_AMBER);
          cy += S(48.0f);
          return cy;
        });
    y += heroH + S(16.0f);
  }

  // --------------------------------------------------------------------------
  // ACCORDION 1: DRIVER SELF-TEST PROBE & UNINSTALL (Default collapsed)
  // --------------------------------------------------------------------------
  {
    std::wstring diagPill = g_app.j2534Testing ? L"TESTING..."
                          : (g_app.j2534Res.ran ? (g_app.j2534Res.passed ? L"PROBE PASS" : L"PROBE CHECK")
                          : (allDriversOk ? L"J2534 + D-PDU OK" : L"NEEDS INSTALL"));
    const float cardAH = drawDynamicCard(
        gTarget, gMeasure, contentX, y, contentW, COL_BORDER_CARD, S(1.3f),
        g_app.p5DiagExpanded ? S(20.0f) : S(14.0f),
        [&](Gdiplus::Graphics &g) -> float {
          float cy = y + S(16.0f);
          renderAccordionHeader(
              g, fHdr, fSub, fSubBold, cx, cy, cw, g_app.p5DiagExpanded,
              L"DRIVER VERIFICATION PROBE (32-BIT WOW64) & UNINSTALL",
              L"Runs live 32-bit GunkDongleJ2534Probe32.exe self-test across PassThru + ISO 22900-2 ISO 22900-2 D-PDU.",
              COL_EMERALD, diagPill,
              allDriversOk ? COL_EMERALD_BG : COL_AMBER_BG,
              allDriversOk ? COL_EMERALD    : COL_AMBER,
              COL_TEXT_PRIMARY, false, 0U,
              []() { g_app.p5DiagExpanded = !g_app.p5DiagExpanded; });
          if (!g_app.p5DiagExpanded) return cy;

          {
            const float b1W = cw - S(210.0f);
            const float b2W = S(198.0f);
            drawButton(g, fBodyBold, Gdiplus::RectF(cx, cy, b1W, S(44)),
                       g_app.j2534Testing ? L"TESTING J2534 + D-PDU..." : L"TEST DRIVERS (J2534 + ISO 22900-2 D-PDU)",
                       COL_CYAN_BG, COL_CYAN, COL_TEXT_PRIMARY,
                       false, canRunDriver, actionRunJ2534LiveTest);
            drawButton(g, fBodyBold, Gdiplus::RectF(cx + b1W + S(12), cy, b2W, S(44)),
                       L"UNINSTALL DRIVERS", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_PRIMARY,
                       false, canRunDriver, []() { actionInstallJ2534(false); });
          }
          cy += S(54.0f);

          {
            Gdiplus::RectF rcLog(cx, cy, cw, S(168.0f));
            fillRoundRect(g, rcLog, S(8.0f), COL_BG_CTRL, COL_BORDER_SUBTLE, S(1.0f));
            if (!g_app.j2534Res.ran) {
              drawText(g,
                       L"Ready to verify 32-bit WOW64 J2534 + ISO 22900-2 MVCI D-PDU chain:\n"
                       L"  1. Studio auto-yields COM port (<25 ms via Local\\GunkDongleYieldComPort)\n"
                       L"  2. Tests 32-bit GunkDongleJ2534.dll: Dual Raw CAN (HS 500k + SW 33.3k 0x8008) + MS-CAN 0x030B clean reject + 0x100 DLC-0 HVWU\n"
                       L"  3. Tests 32-bit GunkDongleDPDU.dll: gunk_pdu_root.xml (43 chars) -> 88 ISO ObjectIds -> Gunk_Dongle == 0x8063 AVAIL",
                       fSub, Gdiplus::RectF(rcLog.X + S(14), rcLog.Y + S(12), rcLog.Width - S(28), rcLog.Height - S(24)),
                       COL_TEXT_SECONDARY, Gdiplus::StringAlignmentNear, Gdiplus::StringAlignmentNear, false);
            } else {
              float ly = rcLog.Y + S(7.0f);
              const size_t maxLines = 8U;
              const size_t startIdx = (g_app.j2534Res.lines.size() > maxLines)
                                          ? (g_app.j2534Res.lines.size() - maxLines)
                                          : 0U;
              for (size_t i = startIdx; i < g_app.j2534Res.lines.size(); ++i) {
                const auto &ln = g_app.j2534Res.lines[i];
                Gdiplus::ARGB lCol = COL_TEXT_PRIMARY;
                if (ln.rfind(L"[OK]", 0) == 0)        lCol = COL_EMERALD;
                else if (ln.rfind(L"[WARN]", 0) == 0) lCol = COL_AMBER;
                else if (ln.rfind(L"[FAIL]", 0) == 0) lCol = COL_DANGER;
                drawText(g, ln, fSub, Gdiplus::RectF(rcLog.X + S(12), ly, rcLog.Width - S(24), S(19)), lCol);
                ly += S(19.2f);
              }
            }
          }
          cy += S(176.0f);

          Gdiplus::RectF rcJv(cx, cy, cw, S(42.0f));
          Gdiplus::ARGB vBg  = COL_BG_CTRL;
          Gdiplus::ARGB vBdr = COL_BORDER_SUBTLE;
          std::wstring vStr  = L"Click TEST DRIVERS to verify both 32-bit GunkDongleJ2534.dll and 32-bit Native GunkDongleDPDU.dll.";
          if (g_app.j2534Res.ran) {
            vStr = g_app.j2534Res.verdict;
            if (g_app.j2534Testing)              { vBg = COL_CYAN_BG;    vBdr = COL_CYAN; }
            else if (g_app.j2534Res.vehicle_live){ vBg = COL_EMERALD_BG; vBdr = COL_EMERALD; }
            else if (g_app.j2534Res.passed)      { vBg = COL_AMBER_BG;   vBdr = COL_AMBER; }
            else                                 { vBg = COL_DANGER_BG;  vBdr = COL_DANGER; }
          }
          fillRoundRect(g, rcJv, S(8.0f), vBg, vBdr, S(1.3f));
          drawText(g, vStr, fBodyBold, rcJv, COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
          cy += S(42.0f);
          return cy;
        });
    y += cardAH + S(18.0f);
  }

  // --------------------------------------------------------------------------
  // ACCORDION 2: DUAL K-LINE PIN 7 / PIN 8 ROUTING & D-PDU LOG (Default collapsed)
  // --------------------------------------------------------------------------
  {
    static const wchar_t *kShortProf[4] = {L"AUTO PIN 7 / PIN 8", L"CAN-ONLY", L"FORCE PIN 7", L"CUSTOM PINS"};
    std::wstring klPill = kShortProf[std::clamp(g_app.dpduDraft.profile, 0, 3)];
    const float cardBH = drawDynamicCard(
        gTarget, gMeasure, contentX, y, contentW, COL_BORDER_CARD, S(1.3f),
        g_app.p5KlineExpanded ? S(20.0f) : S(14.0f),
        [&](Gdiplus::Graphics &g) -> float {
          float cy = y + S(16.0f);
          renderAccordionHeader(
              g, fHdr, fSub, fSubBold, cx, cy, cw, g_app.p5KlineExpanded,
              L"DUAL K-LINE PIN 7 / PIN 8 ROUTING & D-PDU LOG",
              L"Out-of-the-box default auto-switches 9400 / 9600 Pin 7 (DICE/Engine) & Pin 8 (0x28 ABS/ESP, 0x70 AHL).",
              COL_CYAN, klPill, COL_BG_CTRL, COL_CYAN, COL_TEXT_PRIMARY, false, 0U,
              []() {
                g_app.p5KlineExpanded = !g_app.p5KlineExpanded;
                if (!g_app.p5KlineExpanded) g_app.fastInitEditing = false;
              });
          if (!g_app.p5KlineExpanded) return cy;

          {
            const float lblW = S(210.0f);
            drawText(g, L"Hardware / Routing Profile", fBodyBold, Gdiplus::RectF(cx, cy, lblW, S(42)), COL_TEXT_PRIMARY);
            Gdiplus::RectF rcProf(cx + lblW + S(12), cy, cw - lblW - S(12), S(42));
            std::wstring profTxt = std::wstring(kKlineProfileLabels[std::clamp(g_app.dpduDraft.profile, 0, 3)]) + L"  \u25BE";
            drawButton(g, fBodyBold, rcProf, profTxt, COL_BG_CTRL, COL_CYAN, COL_TEXT_PRIMARY,
                       false, !g_app.busyWorker.load() && !g_app.tcm.isWorkerBusy(), [rcProf]() {
                         openKlineProfilePopupMenu((int)rcProf.X, (int)(rcProf.Y + rcProf.Height));
                       });
          }
          cy += S(52.0f);

          {
            const float colW = (cw - S(30.0f)) / 4.0f;
            auto drawPinMapBox = [&](int slotIdx, const wchar_t *askLbl, int &pinField) {
              float bx = cx + (float)slotIdx * (colW + S(10.0f));
              drawText(g, askLbl, fSubBold, Gdiplus::RectF(bx, cy, colW, S(18)), COL_TEXT_SECONDARY);
              drawStepperControl(
                  g, fSubBold, Gdiplus::RectF(bx, cy + S(20), colW, S(38)),
                  formatKlinePinChoice(pinField),
                  [&pinField]() {
                    g_app.dpduDraft.profile           = KLINE_PROF_CUSTOM;
                    g_app.dpduDraft.kline_reg_enabled = true;
                    pinField                          = cycleKlinePinChoice(pinField, -1);
                    j2534::saveDpduConfig(g_app.dpduDraft);
                    setStatus(L"Updated custom K-Line pin mapping in C:\\ProgramData\\GunkDongle\\gunkdongle.ini.", COL_TEAL);
                  },
                  [&pinField]() {
                    g_app.dpduDraft.profile           = KLINE_PROF_CUSTOM;
                    g_app.dpduDraft.kline_reg_enabled = true;
                    pinField                          = cycleKlinePinChoice(pinField, +1);
                    j2534::saveDpduConfig(g_app.dpduDraft);
                    setStatus(L"Updated custom K-Line pin mapping in C:\\ProgramData\\GunkDongle\\gunkdongle.ini.", COL_TEAL);
                  },
                  true);
            };

            drawPinMapBox(0, L"D-PDU Request Pin 7 ->",    g_app.dpduDraft.pin7);
            drawPinMapBox(1, L"D-PDU Request Pin 8 ->",    g_app.dpduDraft.pin8);
            drawPinMapBox(2, L"D-PDU Request Pins 7+8 ->", g_app.dpduDraft.pin7and8);

            const float fx = cx + 3.0f * (colW + S(10.0f));
            drawText(g, L"FastInitPins (Addr:Pin)", fSubBold, Gdiplus::RectF(fx, cy, colW, S(18)), COL_TEXT_SECONDARY);
            Gdiplus::RectF rcFi(fx, cy + S(20), colW, S(38));
            fillRoundRect(g, rcFi, S(7.0f), COL_BG_CTRL,
                          g_app.fastInitEditing ? COL_CYAN : COL_BORDER_CARD,
                          g_app.fastInitEditing ? S(1.8f) : S(1.1f));
            std::wstring dispFi = g_app.fastInitEditing
                                      ? (g_app.fastInitEditBuf + L"|")
                                      : (g_app.fastInitEditBuf.empty() ? L"(empty / off)" : g_app.fastInitEditBuf);
            drawText(g, dispFi, fSubBold, Gdiplus::RectF(rcFi.X + S(10), rcFi.Y, rcFi.Width - S(20), rcFi.Height),
                     g_app.fastInitEditBuf.empty() && !g_app.fastInitEditing ? COL_TEXT_MUTED : COL_TEXT_PRIMARY);
            registerHit(rcFi, false, []() {
              g_app.hexEditing                  = false;
              g_app.r1Editing                   = false;
              g_app.r2Editing                   = false;
              g_app.fastInitEditing             = true;
              g_app.dpduDraft.profile           = KLINE_PROF_CUSTOM;
              g_app.dpduDraft.kline_reg_enabled = true;
              setStatus(L"Editing FastInitPins (format: hex:pin, e.g. 24:8 28:8 70:8 \u2014 press Enter to save to gunkdongle.ini).", COL_CYAN);
            }, HIT_FASTINIT_INPUT);
          }
          cy += S(68.0f);

          drawRowLabel(g, fBodyBold, fSub, cx, cy, cw - S(430.0f), S(46.0f),
                       L"Write ISO 22900-2 D-PDU Debug Log (C:\\ProgramData\\GunkDongle\\dpdu_debug.log)",
                       L"Records ISO 22900-2 link setup, K-Line Fast/5-Baud inits, and GMLAN frames for troubleshooting");
          drawPillToggle(g, fBodyBold, Gdiplus::RectF(cx + cw - S(414.0f), cy + S(2), S(176.0f), S(42.0f)),
                         g_app.dpduDraft.write_log, true, [](bool on) {
                           g_app.dpduDraft.write_log = on;
                           j2534::saveDpduConfig(g_app.dpduDraft);
                           setStatus(on ? L"Enabled D-PDU Debug Log -> C:\\ProgramData\\GunkDongle\\dpdu_debug.log"
                                        : L"Disabled D-PDU Debug Log in C:\\ProgramData\\GunkDongle\\gunkdongle.ini",
                                     COL_TEAL);
                         });
          drawButton(g, fBodyBold, Gdiplus::RectF(cx + cw - S(224.0f), cy + S(2), S(224.0f), S(42.0f)),
                     L"OPEN D-PDU LOG", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_PRIMARY,
                     false, true, actionOpenTech2WinLog);
          cy += S(46.0f);
          return cy;
        });
    y += cardBH + S(18.0f);
  }

  // --------------------------------------------------------------------------
  // ACCORDION 3: OFFICIAL GPIO0 220k / 15k VBAT DIVIDER PRESET (Default collapsed)
  // --------------------------------------------------------------------------
  {
    wchar_t vbPill[64];
    if (g_app.isConnected) swprintf(vbPill, 64, L"%.2fV \u2022 %.2fx", (double)g_app.telem.vbat_mv / 1000.0, (double)g_app.vbatCalDraft.ratio_milli / 1000.0);
    else swprintf(vbPill, 64, L"%.2fx (220k/15k)", (double)g_app.vbatCalDraft.ratio_milli / 1000.0);

    const float cardVbH = drawDynamicCard(
        gTarget, gMeasure, contentX, y, contentW, COL_BORDER_CARD, S(1.3f),
        g_app.p5VbatExpanded ? S(20.0f) : S(14.0f),
        [&](Gdiplus::Graphics &g) -> float {
          float cy = y + S(16.0f);
          renderAccordionHeader(
              g, fHdr, fSub, fSubBold, cx, cy, cw, g_app.p5VbatExpanded,
              L"GPIO0 VBAT DIVIDER PRESET (220k / 15k HARDWARE ADC)",
              L"Auto-selects GPIO0 attenuation (>=15x: 2.5dB, 10-14.99x: 6dB, <10x: 11dB). Honest 0 mV on unpowered USB bench.",
              COL_EMERALD, vbPill, COL_BG_CTRL, COL_EMERALD, COL_TEXT_PRIMARY, false, 0U,
              []() {
                g_app.p5VbatExpanded = !g_app.p5VbatExpanded;
                if (!g_app.p5VbatExpanded) g_app.r1Editing = g_app.r2Editing = false;
              });
          if (!g_app.p5VbatExpanded) return cy;

          {
            const float lblW  = S(210.0f);
            const float liveW = S(310.0f);
            drawText(g, L"GPIO0 VBAT Divider Preset", fBodyBold, Gdiplus::RectF(cx, cy, lblW, S(42)), COL_TEXT_PRIMARY);
            Gdiplus::RectF rcVp(cx + lblW + S(12), cy, cw - lblW - liveW - S(24), S(42));
            std::wstring vpTxt = std::wstring(kVbatPresets[std::clamp(g_app.vbatPresetIdx, 0, 7)].label) + L"  \u25BE";
            drawButton(g, fBodyBold, rcVp, vpTxt, COL_BG_CTRL, COL_EMERALD, COL_TEXT_PRIMARY,
                       false, !g_app.busyWorker.load() && !g_app.tcm.isWorkerBusy(), [rcVp]() {
                         openVbatPresetPopupMenu((int)rcVp.X, (int)(rcVp.Y + rcVp.Height));
                       });

            Gdiplus::RectF rcLive(cx + cw - liveW, cy, liveW, S(42));
            fillRoundRect(g, rcLive, S(7.0f), COL_BG_CTRL, COL_BORDER_CARD, S(1.1f));
            const wchar_t *attStr = (g_app.vbatCalDraft.ratio_milli >= 15000UL)
                                        ? L"2.5dB"
                                        : ((g_app.vbatCalDraft.ratio_milli >= 10000UL) ? L"6dB" : L"11dB");
            wchar_t liveBuf[128];
            if (g_app.isConnected) {
              swprintf(liveBuf, 128, L"GPIO0: %u mV (%ls)  ->  %.2f V",
                       (unsigned)g_app.vbatCalDraft.raw_adc_mv, attStr,
                       (double)g_app.telem.vbat_mv / 1000.0);
            } else {
              swprintf(liveBuf, 128, L"Ratio: %.2fx (%ls)  \u2022  USB Offline",
                       (double)g_app.vbatCalDraft.ratio_milli / 1000.0, attStr);
            }
            drawText(g, liveBuf, fSubBold, rcLive, g_app.isConnected ? COL_EMERALD : COL_TEXT_SECONDARY,
                     Gdiplus::StringAlignmentCenter);
          }
          cy += S(52.0f);

          {
            const float boxW = S(148.0f);
            drawText(g, L"Top R1 (+12V->GPIO0)", fSubBold, Gdiplus::RectF(cx, cy, boxW, S(18)), COL_TEXT_SECONDARY);
            Gdiplus::RectF rcR1(cx, cy + S(20), boxW, S(38));
            fillRoundRect(g, rcR1, S(7.0f), COL_BG_CTRL, g_app.r1Editing ? COL_CYAN : COL_BORDER_CARD, S(1.2f));
            drawText(g, g_app.r1EditBuf + (g_app.r1Editing ? L"|" : L" k\u03A9"), fSubBold, rcR1,
                     COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
            registerHit(rcR1, false, []() {
              g_app.hexEditing = g_app.fastInitEditing = g_app.r2Editing = false;
              g_app.r1Editing  = true;
              g_app.vbatPresetIdx = 7;
              setStatus(L"Editing Custom Top Resistor R1 in kOhms (press Enter to compute ratio).", COL_CYAN);
            }, HIT_CUSTOM_R1_INPUT);

            const float r2X = cx + boxW + S(12);
            drawText(g, L"Bottom R2 (GPIO0->GND)", fSubBold, Gdiplus::RectF(r2X, cy, boxW, S(18)), COL_TEXT_SECONDARY);
            Gdiplus::RectF rcR2(r2X, cy + S(20), boxW, S(38));
            fillRoundRect(g, rcR2, S(7.0f), COL_BG_CTRL, g_app.r2Editing ? COL_CYAN : COL_BORDER_CARD, S(1.2f));
            drawText(g, g_app.r2EditBuf + (g_app.r2Editing ? L"|" : L" k\u03A9"), fSubBold, rcR2,
                     COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
            registerHit(rcR2, false, []() {
              g_app.hexEditing = g_app.fastInitEditing = g_app.r1Editing = false;
              g_app.r2Editing  = true;
              g_app.vbatPresetIdx = 7;
              setStatus(L"Editing Custom Bottom Resistor R2 in kOhms (press Enter to compute ratio).", COL_CYAN);
            }, HIT_CUSTOM_R2_INPUT);

            const float dX = r2X + boxW + S(12);
            const float dW = S(224.0f);
            drawText(g, L"Diode Drop Offset (0..600 mV)", fSubBold, Gdiplus::RectF(dX, cy, dW, S(18)), COL_TEXT_SECONDARY);
            wchar_t dLbl[32];
            swprintf(dLbl, 32, L"+%u mV", (unsigned)g_app.vbatCalDraft.diode_offset_mv);
            drawStepperControl(
                g, fSubBold, Gdiplus::RectF(dX, cy + S(20), dW, S(38)), dLbl,
                []() {
                  int v = (int)g_app.vbatCalDraft.diode_offset_mv - 25;
                  g_app.vbatCalDraft.diode_offset_mv = (uint16_t)std::clamp(v, 0, 600);
                },
                []() {
                  int v = (int)g_app.vbatCalDraft.diode_offset_mv + 25;
                  g_app.vbatCalDraft.diode_offset_mv = (uint16_t)std::clamp(v, 0, 600);
                },
                true);

            const float actX = dX + dW + S(14);
            const float actW = (cw - (actX - cx) - S(10)) * 0.5f;
            drawButton(g, fSubBold, Gdiplus::RectF(actX, cy + S(20), actW, S(38)),
                       L"SAVE VBAT PRESET", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
                       false, !g_app.busyWorker.load() && !g_app.tcm.isWorkerBusy(), []() { actionSaveVbatCal(false); });
            drawButton(g, fSubBold, Gdiplus::RectF(actX + actW + S(10), cy + S(20), actW, S(38)),
                       L"RESET 220k/15k", COL_BG_CTRL_HOVER, COL_AMBER, COL_TEXT_PRIMARY,
                       false, !g_app.busyWorker.load() && !g_app.tcm.isWorkerBusy(), []() { actionSaveVbatCal(true); });
          }
          cy += S(68.0f);

          const std::wstring bwarnStr =
              L"WARNING: Wire divider strictly to left-edge pad 0 (GPIO0). NEVER wire +12V to the round underside B+/B- LiPo charger pads!";
          const float bwarnH = std::max(S(38.0f), measureWrappedTextHeight(g, bwarnStr, fSubBold, cw - S(24.0f), S(20.0f)) + S(12.0f));
          Gdiplus::RectF rcBwarn(cx, cy, cw, bwarnH);
          fillRoundRect(g, rcBwarn, S(7.0f), COL_AMBER_BG, COL_AMBER, S(1.2f));
          drawText(g, bwarnStr, fSubBold,
                   Gdiplus::RectF(rcBwarn.X + S(12), rcBwarn.Y, rcBwarn.Width - S(24), rcBwarn.Height),
                   COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter, false);
          cy += bwarnH;
          return cy;
        });
    y += cardVbH + S(18.0f);
  }

  // --------------------------------------------------------------------------
  // ACCORDION 4: ESP32-C6 FIRMWARE UPDATER (.BIN) & BOOT FACTORY RESET (Default collapsed)
  // --------------------------------------------------------------------------
  {
    std::wstring fwPill = g_app.flashRunning ? (L"FLASHING " + std::to_wstring(g_app.flashPct) + L"%")
                        : (!g_app.stagedFirmwareBinPath.empty() ? L"STAGED .BIN READY" : L"ROM SLIP READY");
    const float cardCH = drawDynamicCard(
        gTarget, gMeasure, contentX, y, contentW, COL_BORDER_CARD, S(1.3f),
        g_app.p5FwExpanded ? S(20.0f) : S(14.0f),
        [&](Gdiplus::Graphics &g) -> float {
          float cy = y + S(16.0f);
          renderAccordionHeader(
              g, fHdr, fSub, fSubBold, cx, cy, cw, g_app.p5FwExpanded,
              L"WIRELESS / USB FIRMWARE UPDATES & SD-FREE ONBOARD PACKS",
              L"Brick-proof Dual-OTA for GunkDong (USB / Bluetooth) & GunkDiag Handheld (USB / Wi-Fi 6), plus SD-card-free .gpack vault sync.",
              COL_AMBER, fwPill,
              !g_app.stagedFirmwareBinPath.empty() ? COL_EMERALD_BG : COL_BG_CTRL,
              !g_app.stagedFirmwareBinPath.empty() ? COL_EMERALD    : COL_AMBER,
              COL_TEXT_PRIMARY, false, 0U,
              []() { g_app.p5FwExpanded = !g_app.p5FwExpanded; });
          if (!g_app.p5FwExpanded) return cy;

          const bool hasStaged = !g_app.stagedFirmwareBinPath.empty();
          const float btnW = hasStaged ? S(280.0f) : S(356.0f);
          drawButton(g, fBodyBold, Gdiplus::RectF(cx, cy, btnW, S(46)),
                     g_app.flashRunning ? L"UPDATING FIRMWARE..." : L"UPDATE DONGLE FW (USB / BT)...",
                     COL_BG_CTRL_HOVER, COL_AMBER, COL_TEXT_PRIMARY, false,
                     !g_app.busyWorker.load() && !g_app.tcm.isWorkerBusy(),
                     actionUpdateFirmwareBin);

          float progX = cx + btnW + S(12);
          if (hasStaged) {
            const float stgW = S(220.0f);
            drawButton(g, fBodyBold, Gdiplus::RectF(progX, cy, stgW, S(46)),
                       L"INSTALL STAGED .BIN", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, false,
                       !g_app.busyWorker.load() && !g_app.tcm.isWorkerBusy(),
                       []() { startEsp32FirmwareFlash(g_app.stagedFirmwareBinPath); });
            progX += stgW + S(12);
          }

          Gdiplus::RectF rcFProg(progX, cy + S(4), (cx + cw) - progX, S(38));
          fillRoundRect(g, rcFProg, S(8.0f), COL_BG_CTRL, COL_BORDER_CARD, S(1.0f));
          if (g_app.flashPct > 0) {
            float fp = std::clamp((float)g_app.flashPct / 100.0f, 0.0f, 1.0f);
            fillRoundRect(g, Gdiplus::RectF(rcFProg.X, rcFProg.Y, std::max(S(16.0f), rcFProg.Width * fp), rcFProg.Height),
                          S(8.0f), COL_EMERALD_DARK);
          }
          drawText(g, g_app.flashStatus, fSub,
                   Gdiplus::RectF(rcFProg.X + S(12), rcFProg.Y, rcFProg.Width - S(24), rcFProg.Height),
                   COL_TEXT_PRIMARY, Gdiplus::StringAlignmentNear);
          cy += S(56.0f);

          const float halfW = (cw - S(14.0f)) * 0.5f;
          drawButton(g, fBodyBold, Gdiplus::RectF(cx, cy, halfW, S(46)),
                     L"UPDATE HANDHELD FW (USB / WI-FI)...",
                     COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY, false,
                     !g_app.busyWorker.load() && !g_app.tcm.isWorkerBusy(),
                     actionUpdateHandheldFirmware);
          drawButton(g, fBodyBold, Gdiplus::RectF(cx + halfW + S(14.0f), cy, halfW, S(46)),
                     L"BUILD & PUSH SD-FREE .GPACK TO HANDHELD",
                     COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, false,
                     !g_app.busyWorker.load() && !g_app.tcm.isWorkerBusy(),
                     actionBuildAndPushGpack);
          cy += S(56.0f);

          const std::wstring bootTxt =
              L"\u2022 3-SECOND BOOT BUTTON FACTORY RESET: Hold internal BOOT (GPIO9) for 3.0s (Amber blink -> bright Green) to restore "
              L"default LEDs, 220k/15k GPIO0 VBAT & Bluetooth ON without erasing firmware.";
          const float bootH = measureWrappedTextHeight(g, bootTxt, fSub, cw, S(36.0f));
          drawText(g, bootTxt, fSub, Gdiplus::RectF(cx, cy, cw, bootH), COL_TEXT_SECONDARY,
                   Gdiplus::StringAlignmentNear, Gdiplus::StringAlignmentNear, false);
          cy += bootH;
          return cy;
        });
    y += cardCH + S(24.0f);
  }

  (void)fBody;
  return y - startY;
}

void renderStudioCanvas(Gdiplus::Graphics &g, int clientW, int clientH) {
  g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

  g_app.hits.clear();
  g_app.nextAutoHitId = 100;

  // Oversized Saab ICM2 typography hierarchy (16pt = 21.33px Bold 6-Tab Top Bar!)
  auto fTitle    = makeFont(28.5f, Gdiplus::FontStyleBold);    // 28.5 px Banner
  auto fTabHdr   = makeFont(22.5f, Gdiplus::FontStyleBold);    // 22.5 px Section Headers
  auto fTabNav   = makeFont(21.3f, Gdiplus::FontStyleBold);    // 16pt Bold 6-Tab Top Navigation Bar
  auto fBody     = makeFont(18.5f, Gdiplus::FontStyleRegular); // 18.5 px Controls & Labels
  auto fBodyBold = makeFont(18.5f, Gdiplus::FontStyleBold);    // 18.5 px Bold Buttons & Values
  auto fSub      = makeFont(15.5f, Gdiplus::FontStyleRegular); // 15.5 px Helpers & Transcript
  auto fSubBold  = makeFont(15.5f, Gdiplus::FontStyleBold);

  {
    Gdiplus::SolidBrush bgBr(argbToColor(COL_BG_MAIN));
    g.FillRectangle(&bgBr, 0, 0, clientW, clientH);
  }

  const float marginX  = S(22.0f);
  const float footerH  = S(36.0f);
  const float headerH  = S(188.0f);
  g_app.headerHeightPx = headerH;

  // ==========================================================================
  // 1. SCROLLABLE CONTENT AREA
  // ==========================================================================
  const float viewTop = headerH;
  const float viewH   = std::max(S(100.0f), (float)clientH - headerH - footerH);
  const float scrollBarReserve = S(14.0f);
  const float contentW = std::max(S(640.0f), (float)clientW - marginX * 2.0f - scrollBarReserve);

  const bool inSetupHandheld =
      (g_app.activePage == PAGE_LOCAL_VAULT || g_app.activePage == PAGE_DONGLE_SETUP ||
       g_app.activePage == PAGE_DRIVERS_FW  || g_app.activePage == PAGE_MANUAL_GUIDE ||
       g_app.activePage == PAGE_SID_CUSTOM);

  g.SetClip(Gdiplus::RectF(0.0f, viewTop, (float)clientW, viewH));
  float startY = viewTop + S(16.0f) - g_app.scrollY;
  float setupBarH = 0.0f;

  // Setup & Handheld Sub-Navigation + Interface Theme & Display Settings Bar
  if (inSetupHandheld) {
    const float barH = S(138.0f);
    fillRoundRect(g, Gdiplus::RectF(marginX, startY, contentW, barH), S(9.0f), COL_BG_CARD, COL_BORDER_CARD, S(1.2f));
    const float gap = S(6.0f);

    struct SubViewItem { const wchar_t *lbl; int pg; };
    const SubViewItem kSubs[4] = {
      {L"Handheld & Local Vault",   PAGE_LOCAL_VAULT},
      {L"Dongle LEDs & Bluetooth",  PAGE_DONGLE_SETUP},
      {L"Drivers & Firmware OTA",   PAGE_DRIVERS_FW},
      {L"User Manual",              PAGE_MANUAL_GUIDE},
    };
    const float sw = (contentW - S(16) - gap * 3.0f) / 4.0f;
    for (int s = 0; s < 4; ++s) {
      const bool sel = (g_app.activePage == kSubs[s].pg);
      drawButton(g, fSubBold.get(), Gdiplus::RectF(marginX + S(8) + (float)s * (sw + gap), startY + S(6), sw, S(36)),
                 kSubs[s].lbl,
                 sel ? COL_EMERALD_DARK : COL_BG_CTRL_HOVER,
                 sel ? COL_EMERALD      : COL_BORDER_CARD,
                 COL_TEXT_PRIMARY, false, true, [pg = kSubs[s].pg]() {
                   g_app.activePage = pg;
                   g_app.scrollY    = 0.0f;
                   InvalidateRect(g_app.hwnd, nullptr, FALSE);
                 });
    }

    // Row 2 inside Settings: Interface Theme (True Black AMOLED default) + Technical Hex View + Minimize to Tray + Vault Status
    const float r2Y = startY + S(50.0f);
    const float cW  = (contentW - S(16) - gap * 3.0f) / 4.0f;
    Gdiplus::RectF rcThemeSet(marginX + S(8), r2Y, cW, S(36));
    const std::wstring thLbl = std::wstring(L"Interface Theme: ") + theme_v246::activeStudioThemeShortName() + L"  \u25BE";
    drawButton(g, fSubBold.get(), rcThemeSet, thLbl, COL_BG_CTRL, COL_CYAN, COL_TEXT_PRIMARY, false, true,
               [rcThemeSet]() { openThemePopupMenu((int)rcThemeSet.X, (int)(rcThemeSet.Y + rcThemeSet.Height)); });

    const bool hexOn = isStudioTechHexView();
    drawButton(g, fSubBold.get(), Gdiplus::RectF(marginX + S(8) + (cW + gap), r2Y, cW, S(36)),
               hexOn ? L"Technical Hex View: ON" : L"Technical Hex View: OFF",
               hexOn ? COL_CYAN_BG : COL_BG_CTRL,
               hexOn ? COL_CYAN    : COL_BORDER_CARD,
               COL_TEXT_PRIMARY, false, true, []() {
                 const bool nowOn = toggleStudioTechHexView();
                 setStatus(nowOn ? L"Technical Hex View: ON (appends developer CAN IDs & protocol details)."
                                 : L"Technical Hex View: OFF (clean shop-mechanic language).",
                           COL_CYAN);
               });

    drawButton(g, fSubBold.get(), Gdiplus::RectF(marginX + S(8) + 2.0f * (cW + gap), r2Y, cW, S(36)),
               g_app.minToTray ? L"[\u2713] Minimize to Tray: ON" : L"[  ] Minimize to Tray: OFF",
               g_app.minToTray ? COL_EMERALD_BG : COL_BG_CTRL,
               g_app.minToTray ? COL_EMERALD    : COL_BORDER_CARD,
               COL_TEXT_PRIMARY, false, true, []() {
                 g_app.minToTray = !g_app.minToTray;
                 setStatus(g_app.minToTray
                               ? L"Minimize-to-Tray: ON (minimizing hides Suite cleanly to the Windows tray)."
                               : L"Minimize-to-Tray: OFF (standard taskbar minimize).",
                           COL_TEAL);
               });

    const auto wsRep = workspace_prep::getCachedGunk68kWorkspaceAudit(false);
    const wchar_t *vaultBtnLbl = wsRep.ready
        ? L"Internal Backup Vault: READY [\u2713]"
        : (wsRep.boot_ready ? L"Backup Vault: CARD-ONLY [\u2713]" : L"Import Original Backup Vault...");
    drawButton(g, fSubBold.get(), Gdiplus::RectF(marginX + S(8) + 3.0f * (cW + gap), r2Y, cW, S(36)),
               vaultBtnLbl,
               wsRep.ready ? COL_DIAG_BLUE_BG : (wsRep.boot_ready ? COL_CYAN_BG : COL_AMBER_BG),
               wsRep.ready ? COL_DIAG_BLUE    : (wsRep.boot_ready ? COL_TEAL    : COL_AMBER),
               COL_TEXT_PRIMARY, false, true, []() {
                 g_app.inModalDialog = true;
                 std::wstring banner;
                 const bool ok = workspace_prep::runSmartFirstLaunchVaultFlow(g_app.hwnd, g_app.scale, true, true, &banner, nullptr);
                 g_app.inModalDialog = false;
                 workspace_prep::invalidateGunk68kWorkspaceCache();
                 if (ok) setStatus(banner, COL_EMERALD);
                 InvalidateRect(g_app.hwnd, nullptr, FALSE);
               });

    // Row 3 inside Settings: [Restore Virtual Card From Internal Original Backup] & [Re-Import / Manage Backup Vault]
    const float r3Y = startY + S(94.0f);
    const float halfW = (contentW - S(16) - gap) * 0.5f;
    drawButton(g, fSubBold.get(), Gdiplus::RectF(marginX + S(8), r3Y, halfW, S(36)),
               L"Restore Virtual Card From Internal Original Backup",
               COL_EMERALD_BG, COL_EMERALD, COL_TEXT_PRIMARY, false, (wsRep.ready || wsRep.boot_ready), []() {
                 std::wstring msg;
                 const bool ok = gunk68k_vm::isVmBootedAndRunning()
                                     ? gunk68k_vm::restoreVirtualCardAndReboot(&msg)
                                     : workspace_prep::restoreWorkingCardFromOriginalVault(&msg);
                 workspace_prep::invalidateGunk68kWorkspaceCache();
                 setStatus(msg, ok ? COL_EMERALD : COL_DANGER);
                 InvalidateRect(g_app.hwnd, nullptr, FALSE);
               });
    drawButton(g, fSubBold.get(), Gdiplus::RectF(marginX + S(8) + halfW + gap, r3Y, halfW, S(36)),
               L"Re-Import / Manage Backup Vault",
               COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY, false, true, []() {
                 g_app.inModalDialog = true;
                 std::wstring banner;
                 const bool ok = workspace_prep::runSmartFirstLaunchVaultFlow(g_app.hwnd, g_app.scale, true, true, &banner, nullptr);
                 g_app.inModalDialog = false;
                 workspace_prep::invalidateGunk68kWorkspaceCache();
                 if (!banner.empty()) setStatus(banner, ok ? COL_EMERALD : COL_AMBER);
                 InvalidateRect(g_app.hwnd, nullptr, FALSE);
               });

    setupBarH = barH + S(12.0f);
    startY += setupBarH;
  }

  float totalContentH = 0.0f;
  if (g_app.activePage == PAGE_GUNK_FW) {
    gunk_fw::GunkFwUiFonts gfwFonts{fTabHdr.get(), fBody.get(), fBodyBold.get(), fSub.get(), fSubBold.get()};
    totalContentH = g_app.gunkFw.renderTab(
        g, marginX, startY, contentW, g_app.scale, gfwFonts,
        g_app.hello, g_app.telem, g_app.isConnected,
        [](const Gdiplus::RectF &rc, std::function<void()> onClick) {
          return registerHit(rc, false, std::move(onClick));
        });
  } else if (g_app.activePage == PAGE_EXTRA_FACTORY) {
    extra_factory::ExtraOptFonts eFonts{fTabHdr.get(), fBody.get(), fBodyBold.get(), fSub.get(), fSubBold.get()};
    totalContentH = g_app.extraFactory.renderTab(
        g, marginX, startY, contentW, g_app.scale, eFonts, g_app.isConnected,
        [](const Gdiplus::RectF &rc, std::function<void()> onClick) {
          return registerHit(rc, false, std::move(onClick));
        });
  } else if (g_app.activePage == PAGE_TCM_SUITE) {
    tcm_suite::TcmUiFonts tcmFonts{fTabHdr.get(), fBody.get(), fBodyBold.get(), fSub.get(), fSubBold.get()};
    totalContentH = g_app.tcm.renderTab(
        g, marginX, startY, contentW, g_app.scale, tcmFonts,
        g_app.hello, g_app.telem, g_app.isConnected,
        [](const Gdiplus::RectF &rc, std::function<void()> onClick) {
          return registerHit(rc, false, std::move(onClick));
        });
  } else if (g_app.activePage == PAGE_CIM_SUITE) {
    cim_suite::CimUiFonts cimFonts{fTabHdr.get(), fBody.get(), fBodyBold.get(), fSub.get(), fSubBold.get()};
    totalContentH = g_app.cim.renderTab(
        g, marginX, startY, contentW, g_app.scale, cimFonts,
        g_app.hello, g_app.telem, g_app.isConnected,
        [](const Gdiplus::RectF &rc, std::function<void()> onClick) {
          return registerHit(rc, false, std::move(onClick));
        });
  } else if (g_app.activePage == PAGE_DIAG_SPS) {
    diag_sps::DiagSpsUiFonts dspsFonts{fTabHdr.get(), fBody.get(), fBodyBold.get(), fSub.get(), fSubBold.get()};
    totalContentH = g_app.diagSps.renderTab(
        g, marginX, startY, contentW, g_app.scale, dspsFonts,
        g_app.hello, g_app.telem, g_app.isConnected,
        [](const Gdiplus::RectF &rc, std::function<void()> onClick) {
          return registerHit(rc, false, std::move(onClick));
        });
  } else if (g_app.activePage == PAGE_LOCAL_VAULT) {
    local_vault_ui::VaultUiFonts vFonts{fTabHdr.get(), fBody.get(), fBodyBold.get(), fSub.get(), fSubBold.get()};
    totalContentH = setupBarH + g_app.vaultUi.renderTab(
        g, marginX, startY, contentW, g_app.scale, vFonts,
        [](const Gdiplus::RectF &rc, std::function<void()> onClick) {
          return registerHit(rc, false, std::move(onClick));
        });
  } else if (g_app.activePage == PAGE_DONGLE_SETUP) {
    totalContentH = setupBarH + renderPage1Content(g, marginX, startY, contentW, fTabHdr.get(), fBody.get(), fBodyBold.get(), fSub.get(), fSubBold.get());
  } else if (g_app.activePage == PAGE_DRIVERS_FW) {
    totalContentH = setupBarH + renderPage3Content(g, marginX, startY, contentW, fTabHdr.get(), fBody.get(), fBodyBold.get(), fSub.get(), fSubBold.get());
  } else if (g_app.activePage == PAGE_SID_CUSTOM) {
    sid_custom::SidCustomFonts sFonts{fTabHdr.get(), fBody.get(), fBodyBold.get(), fSub.get(), fSubBold.get()};
    totalContentH = setupBarH + g_app.sidCustom.renderTab(
        g, marginX, startY, contentW, g_app.scale, sFonts, g_app.isConnected,
        [](const Gdiplus::RectF &rc, std::function<void()> onClick) {
          return registerHit(rc, false, std::move(onClick));
        });
  } else if (g_app.activePage == PAGE_GUNK68K_LIVE) {
    Gdiplus::RectF panelRc(marginX, viewTop + S(6.0f), contentW, std::max(S(360.0f), viewH - S(12.0f)));
    std::vector<gunk68k_vm::PanelHitBox> panelHits;
    gunk68k_vm::renderInteractivePanel(
        g, panelRc, g_app.scale, g_app.mouseCanvasX, g_app.mouseCanvasY,
        /*embeddedInSuite=*/true,
        []() { leaveEmbeddedGunk68kView(); },
        []() {
          if (g_app.isConnected) disconnectPort();
          else connectSelectedPort(false);
        },
        panelHits);
    for (auto &ph : panelHits) {
      registerHit(ph.rc, false, std::move(ph.onClick));
    }
    totalContentH = panelRc.Height;
  } else {
    manual_ui::ManualUiFonts mFonts{fTabHdr.get(), fBody.get(), fBodyBold.get(), fSub.get(), fSubBold.get()};
    totalContentH = setupBarH + g_app.manualUi.renderTab(
        g, marginX, startY, contentW, g_app.scale, mFonts,
        [](const Gdiplus::RectF &rc, std::function<void()> onClick) {
          return registerHit(rc, false, std::move(onClick));
        });
  }
  g_app.maxScrollY = std::max(0.0f, totalContentH + S(20.0f) - viewH);
  if (g_app.scrollY > g_app.maxScrollY) {
    g_app.scrollY = g_app.maxScrollY;
  }

  if (g_app.maxScrollY > 1.0f) {
    const float sbX = (float)clientW - S(14.0f);
    Gdiplus::RectF rcTrack(sbX, viewTop + S(8), S(8.0f), viewH - S(16));
    fillRoundRect(g, rcTrack, S(4.0f), COL_SCROLL_TRACK);
    const float ratio  = std::clamp(viewH / (totalContentH + S(20.0f)), 0.10f, 1.0f);
    const float thumbH = std::max(S(36.0f), rcTrack.Height * ratio);
    const float thumbY = rcTrack.Y + (rcTrack.Height - thumbH) * (g_app.scrollY / g_app.maxScrollY);
    Gdiplus::RectF rcThumb(sbX, thumbY, S(8.0f), thumbH);
    fillRoundRect(g, rcThumb, S(4.0f), COL_SCROLL_THUMB);
    g_app.scrollTrackRc = rcTrack;
    g_app.scrollThumbRc = rcThumb;
  } else {
    g_app.scrollTrackRc = Gdiplus::RectF();
    g_app.scrollThumbRc = Gdiplus::RectF();
  }
  g.ResetClip();

  // ==========================================================================
  // 2. PERSISTENT TOP CONNECTION, AUTO-VIN READ CAR, TELEMETRY & 6-TAB HEADER
  // ==========================================================================
  {
    Gdiplus::SolidBrush hdrBr(argbToColor(COL_BG_HEADER));
    g.FillRectangle(&hdrBr, 0.0f, 0.0f, (float)clientW, headerH);
    Gdiplus::Pen hdrBorder(argbToColor(COL_BORDER_CARD), S(1.5f));
    g.DrawLine(&hdrBorder, 0.0f, headerH, (float)clientW, headerH);
  }

  const float hdrW = (float)clientW - marginX * 2.0f;
  float hy = S(12.0f);
  const bool headerActionsEnabled = !g_app.busyWorker.load() && !isAnySuiteWorkerBusy();
  const bool carLoaded            = g_app.session.hasActiveCarProfile();
  const bool onBleLink            = g_app.isConnected && g_app.session.isBleLinkMode();

  // Row 1: App Title + Vehicle Identity Banner / [READ CAR] | Endpoint Dropdown (USB-C / WinRT BLE) + Refresh + Connect
  {
    std::wstring banner = SUITE_EDITION_BANNER_W;
    if (g_app.isConnected) {
      std::wstring bName = utf8ToWide(g_app.bleDraft.ble_name, sizeof(g_app.bleDraft.ble_name));
      if (bName.empty()) bName = L"Gunk Dongle";
      wchar_t ver[64];
      swprintf(ver, 64, L" \u2022 %ls (v%u.%u.%u)", bName.c_str(),
               g_app.hello.fw_major, g_app.hello.fw_minor, g_app.hello.fw_patch);
      banner += ver;
    } else {
      banner += L" \u2022 v3.0.0";
    }

    Gdiplus::ARGB dotCol = g_app.isConnected ? (onBleLink ? COL_CYAN : COL_EMERALD)
                                             : ((isAnySuiteJobOrPauseActive() || g_app.yieldState != YIELD_NONE)
                                                    ? COL_AMBER
                                                    : COL_TEXT_MUTED);
    Gdiplus::SolidBrush dotBr(argbToColor(dotCol));
    g.FillEllipse(&dotBr, marginX, hy + S(12), S(14), S(14));

    const float rightControlsW = S(496.0f);
    const float vehPillW       = std::min(S(310.0f), std::max(S(196.0f), (hdrW - rightControlsW) * 0.44f));
    const float titleAvailW    = std::max(S(180.0f), hdrW - rightControlsW - vehPillW - S(30.0f));
    drawText(g, banner, fTitle.get(),
             Gdiplus::RectF(marginX + S(20), hy, titleAvailW, S(40)),
             COL_TEXT_PRIMARY);

    // Prominent Top Vehicle Banner ("2006 9440 2.0T · VIN ...XXXX") or Prominent [ READ CAR ] Button
    Gdiplus::RectF rcVehPill(marginX + S(24) + titleAvailW, hy + S(1), vehPillW, S(40));
    if (carLoaded) {
      const std::wstring vTxt = L"\u2713 " + formatActiveVehicleBanner(g_app.session.getActiveCarManifest());
      drawButton(g, fSubBold.get(), rcVehPill, vTxt,
                 COL_EMERALD_DARK, COL_EMERALD, 0xFFFFFFFFUL, true, headerActionsEnabled, []() {
                   g_app.gunkFw.actionCheckCarAndModuleStatus();
                 });
    } else {
      drawButton(g, fBodyBold.get(), rcVehPill, L"[ READ CAR ]",
                 g_app.isConnected ? COL_EMERALD_DARK : COL_AMBER_BG,
                 g_app.isConnected ? COL_EMERALD      : COL_AMBER,
                 g_app.isConnected ? 0xFFFFFFFFUL     : COL_AMBER,
                 true, headerActionsEnabled, []() {
                   if (!g_app.isConnected) {
                     setStatus(L"Connect Dongle to Vehicle, Turn Key to ON, and Click READ CAR to Unlock Vehicle Tools", COL_AMBER);
                     return;
                   }
                   g_app.gunkFw.actionCheckCarAndModuleStatus();
                 });
    }

    const float rx = marginX + hdrW - rightControlsW;
    Gdiplus::RectF rcCom(rx, hy + S(1), S(246), S(40));
    Gdiplus::RectF rcRef(rx + S(252), hy + S(1), S(102), S(40));
    Gdiplus::RectF rcCon(rx + S(360), hy + S(1), S(136), S(40));

    auto drawDropdownChevron = [&](const Gdiplus::RectF &btnRc, Gdiplus::ARGB col) {
      const float cxv = btnRc.X + btnRc.Width - S(13.0f);
      const float cyv = btnRc.Y + btnRc.Height * 0.50f + S(0.5f);
      const float hw  = S(4.2f);
      const float hh  = S(2.5f);
      Gdiplus::Pen chPen(argbToColor(col), S(1.7f));
      chPen.SetStartCap(Gdiplus::LineCapRound);
      chPen.SetEndCap(Gdiplus::LineCapRound);
      chPen.SetLineJoin(Gdiplus::LineJoinRound);
      Gdiplus::PointF pts[3] = {
        Gdiplus::PointF(cxv - hw, cyv - hh),
        Gdiplus::PointF(cxv,      cyv + hh),
        Gdiplus::PointF(cxv + hw, cyv - hh)
      };
      g.DrawLines(&chPen, pts, 3);
    };

    std::wstring portText = L"USB-C / Bluetooth LE   ";
    if (g_app.isConnected) {
      if (onBleLink) {
        wchar_t btxt[96];
        swprintf(btxt, 96, L"Bluetooth LE (%d dBm)   ", (int)g_app.session.liveBleRssiDbm());
        portText = btxt;
      } else {
        portText = L"USB-C \u2022 " + g_app.session.connectedPort() + L"   ";
      }
    } else if (g_app.selectedPortIdx >= 0 && g_app.selectedPortIdx < (int)g_app.ports.size()) {
      const auto &pe = g_app.ports[(size_t)g_app.selectedPortIdx];
      portText = pe.is_ble ? (L"BLE \u2022 " + pe.ble_name + L"   ")
                           : (L"USB-C \u2022 " + pe.port + L"   ");
    }
    drawButton(g, fSubBold.get(), rcCom, portText, COL_BG_CTRL,
               onBleLink ? COL_CYAN : COL_BORDER_CARD, COL_TEXT_PRIMARY,
               true, headerActionsEnabled, [rcCom]() {
                 openComPortPopupMenu((int)rcCom.X, (int)(rcCom.Y + rcCom.Height));
               });
    drawDropdownChevron(rcCom, onBleLink ? COL_CYAN : COL_TEXT_SECONDARY);

    drawButton(g, fBodyBold.get(), rcRef, L"SCAN", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_PRIMARY,
               true, headerActionsEnabled, []() {
                 refreshPortsList(true, 450U);
                 setStatus(L"Scanned USB-C COM ports and nearby Bluetooth LE Gunk Dongles.", COL_CYAN);
               });

    drawButton(g, fBodyBold.get(), rcCon,
               g_app.isConnected ? L"DISCONNECT" : L"CONNECT",
               g_app.isConnected ? COL_DANGER_BG : COL_EMERALD_DARK,
               g_app.isConnected ? COL_DANGER : COL_EMERALD,
               g_app.isConnected ? COL_TEXT_PRIMARY : 0xFFFFFFFFUL,
               true, headerActionsEnabled, []() {
                 if (g_app.isConnected) disconnectPort();
                 else connectSelectedPort(false);
               });
  }
  hy += S(49.0f);

  // Row 2: Live Telemetry Strip, [READ CAR], [START ENGINE], Blue Square [GUNK 68K] Launcher & USB/BLE RSSI HUD
  {
    float bx = marginX;
    const float bh = S(36.0f);
    auto drawBadge = [&](const std::wstring &txt, float w, Gdiplus::ARGB bg, Gdiplus::ARGB bdr,
                         Gdiplus::ARGB fg = COL_TEXT_PRIMARY, bool en = true, std::function<void()> onClick = nullptr) {
      Gdiplus::RectF r(bx, hy, w, bh);
      if (onClick) {
        drawButton(g, fSubBold.get(), r, txt, bg, bdr, fg, true, en, std::move(onClick));
      } else {
        fillRoundRect(g, r, S(7.0f), bg, bdr, S(1.1f));
        drawText(g, txt, fSubBold.get(), r, fg, Gdiplus::StringAlignmentCenter);
      }
      bx += w + S(8.0f);
    };

    wchar_t vbatTxt[48] = L"VBAT: \u2014 V";
    if (g_app.isConnected) {
      uint16_t mv = g_app.telem.vbat_mv;
      swprintf(vbatTxt, 48, L"VBAT: %.2f V", (double)mv / 1000.0);
    }
    drawBadge(vbatTxt, S(124), COL_BG_CTRL, COL_BORDER_CARD, g_app.isConnected ? COL_TEXT_PRIMARY : COL_TEXT_MUTED);

    wchar_t tempTxt[48];
    if (g_app.isConnected) {
      double degC = (double)g_app.telem.mcu_temp_c10 / 10.0;
      if (g_app.showTempF) swprintf(tempTxt, 48, L"Dongle: %.1f \u00B0F", degC * 9.0 / 5.0 + 32.0);
      else                 swprintf(tempTxt, 48, L"Dongle: %.1f \u00B0C", degC);
    } else {
      swprintf(tempTxt, 48, g_app.showTempF ? L"Dongle: \u2014 \u00B0F" : L"Dongle: \u2014 \u00B0C");
    }
    drawBadge(tempTxt, S(136), COL_BG_CTRL_HOVER, COL_TEAL, COL_TEXT_PRIMARY, true, []() {
      g_app.showTempF = !g_app.showTempF;
    });

    const bool hasPbus = g_app.isConnected && ((g_app.hello.cap_flags & GD_CAP_TWAI0_PBUS) != 0U);
    const bool hasIbus = g_app.isConnected && ((g_app.hello.cap_flags & GD_CAP_TWAI1_IBUS) != 0U);
    drawBadge(g_app.telem.pbus_active ? L"P-BUS LIVE" : L"P-BUS", S(94),
              hasPbus ? COL_EMERALD_BG : COL_BG_CTRL, hasPbus ? COL_EMERALD : COL_BORDER_SUBTLE,
              hasPbus ? COL_TEXT_PRIMARY : COL_TEXT_MUTED);
    drawBadge(g_app.telem.ibus_active ? L"I-BUS LIVE" : L"I-BUS", S(94),
              hasIbus ? COL_EMERALD_BG : COL_BG_CTRL, hasIbus ? COL_EMERALD : COL_BORDER_SUBTLE,
              hasIbus ? COL_TEXT_PRIMARY : COL_TEXT_MUTED);

    // [START ENGINE] — strictly locked until READ CAR succeeds!
    drawBadge(L"START ENGINE", S(124),
              COL_EMERALD_DARK, COL_EMERALD, 0xFFFFFFFFUL,
              headerActionsEnabled && g_app.isConnected && carLoaded,
              []() { g_app.cim.actionStartEngineViaCim(); });

    // Diagnostic Blue (#0A58CA -> #06357A) Rounded Square "GUNK / 68K" Embedded Live Launcher Tile!
    // NEVER gated by READ CAR or VBAT!
    {
      const bool g68Active = (g_app.activePage == PAGE_GUNK68K_LIVE);
      Gdiplus::RectF rG68(bx, hy, S(196), bh);
      const bool g68Hov = headerActionsEnabled && theme_v246::isCanvasRectHovered(rG68, true);
      const Gdiplus::ARGB g68Bg = !headerActionsEnabled
          ? COL_BG_DISABLED
          : (g68Active ? COL_EMERALD_DARK
                       : (g68Hov ? theme_v246::computeHoveredFill(COL_DIAG_BLUE_BG, theme_v246::isStudioThemeLight())
                                 : COL_DIAG_BLUE_BG));
      fillRoundRect(g, rG68, S(7.0f), g68Bg,
                    !headerActionsEnabled ? COL_BORDER_DISABLED : (g68Active ? COL_EMERALD : COL_DIAG_BLUE), S(1.3f));
      ownerdraw_ui::drawGunk68kBlueTileBadge(g, Gdiplus::RectF(rG68.X + S(5), rG68.Y + S(3), S(30), S(30)));
      drawText(g, g68Active ? L"Gunk68K Live [\u2713]" : L"Gunk68K Live", fSubBold.get(),
               Gdiplus::RectF(rG68.X + S(40), rG68.Y, rG68.Width - S(46), rG68.Height),
               headerActionsEnabled ? COL_TEXT_PRIMARY : COL_TEXT_DISABLED, Gdiplus::StringAlignmentCenter);
      if (headerActionsEnabled) {
        registerHit(rG68, true, actionLaunchGunk68KTech2);
      }
      bx += S(196.0f + 8.0f);
    }

    // Link Status Pill (USB-C or Bluetooth LE + 4-Bar Live Signal Strength)
    const float remW = std::max(S(210.0f), marginX + hdrW - bx);
    Gdiplus::RectF rcLink(bx, hy, remW, bh);
    if (g_app.activePage == PAGE_GUNK68K_LIVE && !g_app.isConnected) {
      fillRoundRect(g, rcLink, S(7.0f), COL_AMBER_BG, COL_AMBER, S(1.3f));
      drawText(g, L"WAITING FOR GUNKDONG (BLE / USB)...", fSubBold.get(), rcLink,
               COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
      registerHit(rcLink, true, []() { connectSelectedPort(false); });
    } else if (!g_app.isConnected && isAnySuiteJobOrPauseActive()) {
      fillRoundRect(g, rcLink, S(7.0f), COL_AMBER_BG, COL_AMBER, S(1.3f));
      drawText(g, L"LINK PAUSED \u2014 DONGLE COMPLETING FLASH AUTONOMOUSLY", fSubBold.get(), rcLink,
               COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
    } else if (g_app.isConnected && isAnySuiteJobOrPauseActive()) {
      fillRoundRect(g, rcLink, S(7.0f), COL_CYAN_BG, COL_CYAN, S(1.3f));
      drawText(g, L"VEHICLE WRITE LOCK ACTIVE \u2022 BACKGROUND POLLING PAUSED", fSubBold.get(), rcLink,
               COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
    } else if (onBleLink) {
      fillRoundRect(g, rcLink, S(7.0f), COL_CYAN_BG, COL_CYAN, S(1.2f));
      const int bars = g_app.session.liveBleSignalBars();
      ownerdraw_ui::drawBleSignalBars(g, Gdiplus::RectF(rcLink.X + S(12), rcLink.Y + S(9), S(22), S(18)),
                                      bars, COL_CYAN, COL_BORDER_CARD);
      wchar_t btTxt[120];
      swprintf(btTxt, 120, L"BLUETOOTH LE ACTIVE \u2022 %d dBm \u2022 %ls",
               (int)g_app.session.liveBleRssiDbm(),
               carLoaded ? L"VEHICLE UNLOCKED" : L"CLICK READ CAR");
      drawText(g, btTxt, fSubBold.get(),
               Gdiplus::RectF(rcLink.X + S(40), rcLink.Y, rcLink.Width - S(48), rcLink.Height),
               COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
    } else if (g_app.isConnected) {
      fillRoundRect(g, rcLink, S(7.0f), COL_EMERALD_BG, COL_EMERALD, S(1.2f));
      drawText(g, carLoaded ? L"USB-C ACTIVE \u2022 VEHICLE UNLOCKED" : L"USB-C ACTIVE \u2022 CLICK READ CAR TO UNLOCK",
               fSubBold.get(), rcLink, COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
    } else if (g_app.yieldState == YIELD_TO_J2534) {
      fillRoundRect(g, rcLink, S(7.0f), COL_AMBER_BG, COL_AMBER, S(1.2f));
      drawText(g, L"YIELDED TO J2534 DRIVER \u2014 CLICK CONNECT TO RESUME", fSubBold.get(), rcLink,
               COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
      registerHit(rcLink, true, []() { connectSelectedPort(false); });
    } else if (g_app.yieldState == YIELD_PORT_BUSY_OTHER) {
      std::wstring p = g_app.lastAutoYieldPort.empty() ? L"COM PORT" : g_app.lastAutoYieldPort;
      fillRoundRect(g, rcLink, S(7.0f), COL_AMBER_BG, COL_AMBER, S(1.2f));
      drawText(g, p + L" IN USE BY ANOTHER APP", fSubBold.get(), rcLink,
               COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
    } else {
      fillRoundRect(g, rcLink, S(7.0f), COL_BG_CTRL, COL_BORDER_SUBTLE, S(1.1f));
      drawText(g, L"OFFLINE \u2022 CONNECT USB-C OR BLUETOOTH LE", fSubBold.get(), rcLink,
               COL_TEXT_SECONDARY, Gdiplus::StringAlignmentCenter);
    }
  }
  hy += S(46.0f);

  // Row 3: Clean 16pt Bold 6-Tab Top Navigation Bar
  {
    static constexpr int kNavSlotCount = 6;
    const float tabH   = S(46.0f);
    const float tabGap = S(6.0f);
    const float tabW   = (hdrW - tabGap * (float)(kNavSlotCount - 1)) / (float)kNavSlotCount;

    const auto switchToPage = [](int pageIdx) {
      if (g_app.activePage == PAGE_GUNK68K_LIVE && pageIdx != PAGE_GUNK68K_LIVE) {
        if (g_app.hwnd) KillTimer(g_app.hwnd, TIMER_GUNK68K_VFD);
        gunk68k_vm::attachLiveDongleSession(nullptr);
        g_app.gunk68kRunning.store(false);
      }
      g_app.hexEditing     = false;
      g_app.txrxHexEditing = false;
      g_app.r1Editing      = false;
      g_app.r2Editing      = false;
      g_app.tcm.cancelInlineEdits();
      g_app.manualUi.clearSearchFocus();
      if (g_app.fastInitEditing) {
        g_app.fastInitEditing = false;
        commitFastInitPinsEdit(false);
      }
      g_app.activePage = pageIdx;
      g_app.scrollY    = 0.0f;
      InvalidateRect(g_app.hwnd, nullptr, FALSE);
    };

    auto renderNavSlot = [&](int slotIdx, const std::wstring &title, bool active,
                             Gdiplus::ARGB tabAccent, std::function<void()> onSlotClick) {
      Gdiplus::RectF rc(marginX + (float)slotIdx * (tabW + tabGap), hy, tabW, tabH);
      const bool hov = !active && theme_v246::isCanvasRectHovered(rc, true);
      const Gdiplus::ARGB fill = active
          ? COL_BG_TAB_ACTIVE
          : (hov ? theme_v246::computeHoveredFill(COL_BG_CTRL, theme_v246::isStudioThemeLight()) : COL_BG_CTRL);
      fillRoundRect(g, rc, S(9.0f), fill,
                    active ? tabAccent : COL_BORDER_CARD,
                    active ? S(1.8f) : S(1.1f));
      if (active) {
        Gdiplus::RectF bar(rc.X + S(12), rc.Y + rc.Height - S(4.5f), rc.Width - S(24), S(3.5f));
        fillRoundRect(g, bar, S(2.0f), tabAccent);
      }
      drawText(g, title, fTabNav.get(), rc, active ? COL_TEXT_PRIMARY : COL_TEXT_SECONDARY,
               Gdiplus::StringAlignmentCenter);
      registerHit(rc, true, std::move(onSlotClick));
    };

    renderNavSlot(0, L"Module Upgrades",      g_app.activePage == PAGE_GUNK_FW,       COL_EMERALD, [&]() { switchToPage(PAGE_GUNK_FW); });
    renderNavSlot(1, L"Module Settings",      g_app.activePage == PAGE_EXTRA_FACTORY, COL_EMERALD, [&]() { switchToPage(PAGE_EXTRA_FACTORY); });
    renderNavSlot(2, L"Transmission (TCM)",   g_app.activePage == PAGE_TCM_SUITE,     COL_CYAN,    [&]() { switchToPage(PAGE_TCM_SUITE); });
    renderNavSlot(3, L"Steering Lock & Keys", g_app.activePage == PAGE_CIM_SUITE,     COL_EMERALD, [&]() { switchToPage(PAGE_CIM_SUITE); });
    renderNavSlot(4, L"Faults & Airbag SRS",  g_app.activePage == PAGE_DIAG_SPS,      COL_CYAN,    [&]() { switchToPage(PAGE_DIAG_SPS); });
    renderNavSlot(5, L"Settings & Handheld",  inSetupHandheld,                        COL_EMERALD, [&]() {
      if (!inSetupHandheld) switchToPage(PAGE_LOCAL_VAULT);
    });
  }

  // ==========================================================================
  // 3. PERSISTENT FOOTER STATUS STRIP
  // ==========================================================================
  {
    const float fy = (float)clientH - footerH;
    Gdiplus::SolidBrush fBr(argbToColor(COL_BG_HEADER));
    g.FillRectangle(&fBr, 0.0f, fy, (float)clientW, footerH);
    Gdiplus::Pen fPen(argbToColor(COL_BORDER_CARD), S(1.0f));
    g.DrawLine(&fPen, 0.0f, fy, (float)clientW, fy);

    drawText(g, g_app.statusMsg, fSub.get(),
             Gdiplus::RectF(marginX, fy, hdrW - S(365), footerH), g_app.statusColor);
    drawText(g, std::wstring(L"Theme: ") + theme_v246::activeStudioThemeName(), fSub.get(),
             Gdiplus::RectF(marginX + hdrW - S(358), fy, S(266), footerH),
             COL_TEXT_MUTED, Gdiplus::StringAlignmentFar);
    Gdiplus::RectF rcAbout(marginX + hdrW - S(84), fy + S(4), S(84), footerH - S(8));
    drawButton(g, fSubBold.get(), rcAbout, L"ABOUT", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_SECONDARY,
               true, headerActionsEnabled, []() {
                 if (g_app.inModalDialog || !g_app.hwnd) return;
                 g_app.inModalDialog = true;
                 (void)ownerdraw_ui::showThemedModalDialog(
                     g_app.hwnd,
                     L"About Gunk Dongle Suite v3.0.0",
                     L"Gunk Dongle Suite (9440 & 9460 Platform Edition) & Gunk68K \u2014 v3.0.0\n"
                     L"Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.\n\n"
                     L"Independent Aftermarket Compatibility & Non-Affiliation Notice:\n"
                     L"Gunk Dongle Suite, Gunk68K, GunkDiag, and GunkDong are independent clean-room "
                     L"aftermarket diagnostic and hardware research tools by Sanderson Tech LLC and are "
                     L"not affiliated with, sponsored by, or endorsed by any vehicle or diagnostic tool "
                     L"manufacturer. Platform codes (9440, 9460, 9600, 9400) and brand or protocol names "
                     L"are referenced strictly for factual nominative compatibility identification.\n\n"
                     L"Open-Source Notices: THIRD_PARTY_NOTICES.md (Musashi MIT, NimBLE / ESP-IDF Apache-2.0).",
                     {{IDOK, L"OK", ownerdraw_ui::OBTN_EMERALD}},
                     g_app.scale);
                 g_app.inModalDialog = false;
               });
  }
}

void updateBrightnessFromMouseX(float mouseX) {
  if (g_app.sliderTrackRc.Width <= 1.0f) return;
  float norm = std::clamp((mouseX - g_app.sliderTrackRc.X) / g_app.sliderTrackRc.Width, 0.0f, 1.0f);
  int pct = 10 + (int)std::lround(norm * 90.0f);
  g_app.ledDraft.brightness_pct = (uint8_t)std::clamp(pct, 10, 100);
  InvalidateRect(g_app.hwnd, nullptr, FALSE);
}

int getEncoderClsid(const WCHAR *format, CLSID *pClsid) {
  UINT num = 0, size = 0;
  Gdiplus::GetImageEncodersSize(&num, &size);
  if (size == 0) return -1;
  std::vector<BYTE> buf(size);
  auto *pInfo = reinterpret_cast<Gdiplus::ImageCodecInfo *>(buf.data());
  Gdiplus::GetImageEncoders(num, size, pInfo);
  for (UINT j = 0; j < num; ++j) {
    if (wcscmp(pInfo[j].MimeType, format) == 0) {
      *pClsid = pInfo[j].Clsid;
      return (int)j;
    }
  }
  return -1;
}

bool saveCanvasPng(const std::wstring &outPath, int w, int h) {
  Gdiplus::Bitmap bmp(w, h, PixelFormat32bppARGB);
  Gdiplus::Graphics g(&bmp);
  renderStudioCanvas(g, w, h);
  CLSID pngClsid = {};
  if (getEncoderClsid(L"image/png", &pngClsid) < 0) return false;
  return bmp.Save(outPath.c_str(), &pngClsid, nullptr) == Gdiplus::Ok;
}

void applyDarkWindowTitlebar(HWND hwnd) {
  ownerdraw_ui::applyImmersiveDarkWindowChrome(hwnd);
}

void ensureTrayIcon(HWND hwnd, bool add) {
  if (!g_app.screenshotPath.empty()) return;
  NOTIFYICONDATAW nid = {};
  nid.cbSize           = sizeof(nid);
  nid.hWnd             = hwnd;
  nid.uID              = 1;
  nid.uFlags           = NIF_MESSAGE | NIF_ICON | NIF_TIP;
  nid.uCallbackMessage = WM_APP_TRAY_ICON;
  nid.hIcon            = g_app.hAppIconSmall ? g_app.hAppIconSmall : LoadIconW(nullptr, IDI_APPLICATION);
  wcscpy_s(nid.szTip, L"Gunk Dongle Studio v2.2.0 \u2014 Sanderson Tech LLC");

  if (add && !g_app.trayIconAdded) {
    if (Shell_NotifyIconW(NIM_ADD, &nid)) {
      g_app.trayIconAdded = true;
    }
  } else if (!add && g_app.trayIconAdded) {
    Shell_NotifyIconW(NIM_DELETE, &nid);
    g_app.trayIconAdded = false;
  }
}

void handleGlobalDropFiles(HWND hwnd, HDROP hDrop) {
  if (!hDrop) return;
  const UINT count = DragQueryFileW(hDrop, 0xFFFFFFFFU, nullptr, 0);

  auto folderHasSpsModules = [](const std::wstring &dir) -> bool {
    WIN32_FIND_DATAW ffd = {};
    HANDLE hf = FindFirstFileW((dir + L"\\*").c_str(), &ffd);
    if (hf == INVALID_HANDLE_VALUE) return false;
    bool found = false;
    do {
      if (wcscmp(ffd.cFileName, L".") == 0 || wcscmp(ffd.cFileName, L"..") == 0) continue;
      if (wcsstr(ffd.cFileName, L"ghidra") != nullptr || wcsstr(ffd.cFileName, L"Ghidra") != nullptr) continue;
      const size_t n = wcslen(ffd.cFileName);
      if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        if (n >= 4U && (_wcsicmp(ffd.cFileName + n - 4U, L".gbf") == 0 ||
                        _wcsicmp(ffd.cFileName + n - 4U, L".utl") == 0)) {
          found = true;
          break;
        }
      } else {
        WIN32_FIND_DATAW subFfd = {};
        HANDLE hs = FindFirstFileW((dir + L"\\" + ffd.cFileName + L"\\*.gbf").c_str(), &subFfd);
        if (hs != INVALID_HANDLE_VALUE) {
          FindClose(hs);
          found = true;
          break;
        }
      }
    } while (FindNextFileW(hf, &ffd));
    FindClose(hf);
    return found;
  };

  for (UINT i = 0; i < count; ++i) {
    wchar_t pathBuf[MAX_PATH] = {};
    if (DragQueryFileW(hDrop, i, pathBuf, MAX_PATH) == 0) continue;
    std::wstring path(pathBuf);

    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) continue;

    // 1. Dropped Directory -> SPS Dump Folder (.gbf/.utl, skipping *ghidra*/*.rep) or TIS/GlobalTIS Folder
    if ((fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
      g_app.activePage = PAGE_LOCAL_VAULT;
      g_app.scrollY    = 0.0f;
      if (folderHasSpsModules(path)) {
        g_app.vaultUi.ingestSpsFolder(path, nullptr);
      } else {
        g_app.vaultUi.ingestTisFolder(path, nullptr);
      }
      continue;
    }

    const uint64_t fsz = ((uint64_t)fad.nFileSizeHigh << 32) | (uint64_t)fad.nFileSizeLow;
    const size_t sl    = path.find_last_of(L"\\/");
    std::wstring bn    = (sl != std::wstring::npos) ? path.substr(sl + 1U) : path;
    std::wstring bnLow = bn;
    for (wchar_t &c : bnLow) c = (wchar_t)towlower((wint_t)c);

    uint8_t head[32]{};
    DWORD rd = 0;
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
      (void)ReadFile(hf, head, sizeof(head), &rd, nullptr);
      CloseHandle(hf);
    }

    const bool isMagic64k = (fsz == TCM_AW55_CAL_SIZE && rd >= 4U && tcmGetBe32(head) == TCM_AW55_MAGIC_BE);
    const bool isMod03Gbf = (fsz == TCM_AW55_GBF_TOTAL_SIZE && rd >= 24U &&
                             tcmValidateGbfHeader20(head) && tcmGetBe32(head + 20U) == TCM_AW55_MAGIC_BE);

    // 2. 65,536 B (0x12345678) or 65,556 B Module-03 .gbf -> TCM Suite!
    if (isMagic64k || isMod03Gbf) {
      g_app.activePage = PAGE_TCM_SUITE;
      g_app.scrollY    = 0.0f;
      g_app.tcm.loadCalibrationFile(path);
      continue;
    }

    // 2b. 512 B or 544 B CIM 93LC66A EEPROM backup (.bin) -> CIM & Body Suite!
    if ((fsz == 512ULL || fsz == 544ULL) &&
        bnLow.size() >= 4U && bnLow.substr(bnLow.size() - 4U) == L".bin") {
      g_app.activePage = PAGE_CIM_SUITE;
      g_app.scrollY    = 0.0f;
      g_app.cim.loadEepromFile(path);
      continue;
    }

    // 2b2. 524,288 B (512 KB) Trionic 7 .bin -> Custom SID (Trionic 7 OpenSID Customizer)!
    if (fsz == 524288ULL &&
        bnLow.size() >= 4U && bnLow.substr(bnLow.size() - 4U) == L".bin") {
      if (g_app.sidCustom.loadT7BinFromPath(path)) {
        g_app.activePage = PAGE_SID_CUSTOM;
        g_app.scrollY    = 0.0f;
        continue;
      }
    }

    // 2b3. 01_ECM Trionic 8 / MCP binary files are read-only in v2.4.5
    if ((fsz == 1048576ULL || fsz == 262400ULL) &&
        bnLow.size() >= 4U && bnLow.substr(bnLow.size() - 4U) == L".bin") {
      setStatus(L"Engine Computer (ECM) flashing is disabled in v3.0.0 \u2014 ECM is read-only (Part Number & Fault Codes).", COL_AMBER);
      continue;
    }

    // 2c. SPS .zip archive -> Diagnostics & Flashing All-Module Flasher!
    if (bnLow.size() >= 4U && bnLow.substr(bnLow.size() - 4U) == L".zip") {
      g_app.activePage = PAGE_DIAG_SPS;
      g_app.scrollY    = 0.0f;
      g_app.diagSps.loadSpsZipPackage(path);
      continue;
    }

    // 3. dllsecurity.dll / *security*.dll / .jar / .ssa -> Offline Security Vault!
    const bool isJar = (bnLow.size() >= 4U && bnLow.substr(bnLow.size() - 4U) == L".jar");
    const bool isDll = (bnLow.size() >= 4U && bnLow.substr(bnLow.size() - 4U) == L".dll");
    const bool isSsa = (bnLow.size() >= 4U && bnLow.substr(bnLow.size() - 4U) == L".ssa");
    if (isJar || isDll || isSsa) {
      g_app.activePage = PAGE_LOCAL_VAULT;
      g_app.scrollY    = 0.0f;
      g_app.vaultUi.ingestSecurityLibraryPath(path, nullptr);
      continue;
    }

    // 4. 33,554,432 B .bin -> Tech 2 32 MB Card + SAS scan
    if (fsz == 33554432ULL) {
      g_app.activePage = PAGE_LOCAL_VAULT;
      g_app.scrollY    = 0.0f;
      g_app.vaultUi.ingestTech2Card32mPath(path, nullptr);
      continue;
    }

    // 5. 262,144 B .bin (non-0xE9 ESP32 header) -> 256 KB 68K Boot ROM (eprom.bin)
    if (fsz == 262144ULL && (rd == 0U || head[0] != 0xE9U)) {
      g_app.activePage = PAGE_LOCAL_VAULT;
      g_app.scrollY    = 0.0f;
      g_app.vaultUi.ingestEprom256kPath(path, nullptr);
      continue;
    }

    // 6. ESP32-C6 Firmware .bin (0xE9 magic) -> Drivers & Firmware
    const bool isBin = (bnLow.size() >= 4U && bnLow.substr(bnLow.size() - 4U) == L".bin");
    if (isBin && rd >= 1U && head[0] == 0xE9U) {
      g_app.activePage            = PAGE_DRIVERS_FW;
      g_app.p5FwExpanded          = true;
      g_app.scrollY               = 0.0f;
      g_app.stagedFirmwareBinPath = path;
      g_app.flashStatus           = L"Staged ESP32-C6 image: " + bn + L" \u2014 click [FLASH STAGED .BIN] to flash.";
      setStatus(L"Routed ESP32-C6 firmware (" + bn + L", 0xE9 magic) -> Drivers & Firmware.", COL_EMERALD);
      continue;
    }

    // 7. Other .gbf / .utl -> index parent SPS directory into Packages\*.zip
    if (bnLow.size() >= 4U &&
        (bnLow.substr(bnLow.size() - 4U) == L".gbf" || bnLow.substr(bnLow.size() - 4U) == L".utl")) {
      if (sl != std::wstring::npos) {
        g_app.activePage = PAGE_LOCAL_VAULT;
        g_app.scrollY    = 0.0f;
        g_app.vaultUi.ingestSpsFolder(path.substr(0, sl), nullptr);
      }
      continue;
    }

    setStatus(L"Unrecognized dropped item: " + bn + L" (expected 64 KB TCM .bin/.gbf, security .dll/.jar, 32 MB card .bin, 256 KB boot .bin, calibration folder, or 0xE9 ESP32-C6 .bin).", COL_AMBER);
  }

  DragFinish(hDrop);
  InvalidateRect(hwnd, nullptr, FALSE);
}

void runStartupDriverPromptIfNeeded(HWND hwnd) {
  if (!g_app.screenshotPath.empty()) return;
  g_app.j2534Status = j2534::queryStatus();
  if (g_app.j2534Status.registered && g_app.j2534Status.dpdu_registered) return;

  std::wstring iniPath = local_vault_ui::getStudioPrefsIniPath(false);
  if (!iniPath.empty() && GetPrivateProfileIntW(L"Drivers", L"DismissStartupPrompt", 0, iniPath.c_str()) != 0) {
    return;
  }

  g_app.inModalDialog = true;
  int pressedBtn = IDNO;
  BOOL dontAskAgain = FALSE;

  TASKDIALOGCONFIG tdc = {};
  tdc.cbSize              = sizeof(tdc);
  tdc.hwndParent          = hwnd;
  tdc.dwFlags             = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
  tdc.dwCommonButtons     = TDCBF_YES_BUTTON | TDCBF_NO_BUTTON;
  tdc.pszWindowTitle      = L"Gunk Dongle Studio v2.2 \u2014 Windows Driver Setup";
  tdc.pszMainIcon         = TD_INFORMATION_ICON;
  tdc.pszMainInstruction  = L"Install 32-Bit SAE J2534 & ISO 22900-2 D-PDU Drivers Now?";
  tdc.pszContent          = L"Windows 32-bit SAE J2534-1/2 (GunkDongleJ2534.dll) or Native ISO 22900-2 MVCI D-PDU "
                            L"(GunkDongleDPDU.dll) is not registered yet.\n\n"
                            L"Would you like to install and register the Windows drivers now?";
  tdc.pszVerificationText = L"Don't ask again";
  tdc.nDefaultButton      = IDYES;

  HRESULT hr = TaskDialogIndirect(&tdc, &pressedBtn, nullptr, &dontAskAgain);
  if (FAILED(hr)) {
    const int mb = ownerdraw_ui::showThemedModalDialog(
        hwnd,
        L"Gunk Dongle 9-3NG & BLS Suite v3.0.0 \u2014 Windows Driver Setup",
        L"Windows 32-bit SAE J2534 or ISO 22900-2 D-PDU drivers are not registered yet.\n\n"
        L"Would you like to install and register the Windows drivers now?",
        {
          {IDYES,    L"INSTALL DRIVERS NOW", ownerdraw_ui::OBTN_EMERALD},
          {IDNO,     L"SKIP FOR NOW",        ownerdraw_ui::OBTN_NEUTRAL},
          {IDCANCEL, L"DON'T ASK AGAIN",     ownerdraw_ui::OBTN_AMBER},
        },
        g_app.scale);
    pressedBtn   = (mb == IDYES) ? IDYES : IDNO;
    dontAskAgain = (mb == IDCANCEL) ? TRUE : FALSE;
  }
  g_app.inModalDialog = false;

  if (dontAskAgain) {
    std::wstring saveIni = local_vault_ui::getStudioPrefsIniPath(true);
    if (!saveIni.empty()) {
      WritePrivateProfileStringW(L"Drivers", L"DismissStartupPrompt", L"1", saveIni.c_str());
    }
  }
  if (pressedBtn == IDYES) {
    actionInstallJ2534(true);
    InvalidateRect(hwnd, nullptr, FALSE);
  }
}

void restoreStudioWindow(HWND hwnd) {
  if (!IsWindowVisible(hwnd)) {
    ShowWindow(hwnd, SW_SHOW);
  }
  if (IsIconic(hwnd)) {
    ShowWindow(hwnd, SW_RESTORE);
  }
  BringWindowToTop(hwnd);
  SetForegroundWindow(hwnd);
  handleWindowFocusResume();
  InvalidateRect(hwnd, nullptr, FALSE);
}

UINT queryWindowDpi(HWND hwnd) {
  using PFN_GetDpiForWindow = UINT(WINAPI *)(HWND);
  static PFN_GetDpiForWindow pfn = reinterpret_cast<PFN_GetDpiForWindow>(
      GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
  if (pfn && hwnd) {
    UINT d = pfn(hwnd);
    if (d >= 72) return d;
  }
  HDC hdc = GetDC(hwnd);
  UINT d = hdc ? (UINT)GetDeviceCaps(hdc, LOGPIXELSX) : 96U;
  if (hdc) ReleaseDC(hwnd, hdc);
  return (d >= 72) ? d : 96U;
}


std::wstring updaterUtf8ToWide(const std::string &s) {
  if (s.empty()) return L"";
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  if (n <= 0) return L"";
  std::wstring w((size_t)n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
  return w;
}

std::string updaterWideToUtf8(const std::wstring &w) {
  if (w.empty()) return "";
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  if (n <= 0) return "";
  std::string s((size_t)n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
  return s;
}

bool winHttpFetchUrlBytes(const std::wstring &url,
                          bool jsonApiHeaders,
                          std::vector<uint8_t> &outBytes,
                          DWORD &outHttpStatus) {
  outBytes.clear();
  outHttpStatus = 0;

  URL_COMPONENTSW uc;
  memset(&uc, 0, sizeof(uc));
  uc.dwStructSize      = sizeof(uc);
  uc.dwHostNameLength  = (DWORD)-1;
  uc.dwUrlPathLength   = (DWORD)-1;
  uc.dwExtraInfoLength = (DWORD)-1;
  if (!WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &uc) || !uc.lpszHostName || uc.dwHostNameLength == 0) {
    return false;
  }

  const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
  std::wstring pathAndQuery(uc.lpszUrlPath ? uc.lpszUrlPath : L"/", uc.dwUrlPathLength);
  if (uc.lpszExtraInfo && uc.dwExtraInfoLength > 0) {
    pathAndQuery.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
  }

  HINTERNET hSess = WinHttpOpen(L"DongleSuite93BLS-Updater/3.0.0",
                                WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                WINHTTP_NO_PROXY_NAME,
                                WINHTTP_NO_PROXY_BYPASS, 0);
  if (!hSess) return false;
  WinHttpSetTimeouts(hSess, 6000, 6000, 12000, 30000);

  const INTERNET_PORT port = (uc.nPort != 0)
                                 ? uc.nPort
                                 : ((uc.nScheme == INTERNET_SCHEME_HTTPS) ? INTERNET_DEFAULT_HTTPS_PORT
                                                                          : INTERNET_DEFAULT_HTTP_PORT);
  HINTERNET hConn = WinHttpConnect(hSess, host.c_str(), port, 0);
  if (!hConn) {
    WinHttpCloseHandle(hSess);
    return false;
  }

  const DWORD reqFlags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
  HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", pathAndQuery.c_str(),
                                      nullptr, WINHTTP_NO_REFERER,
                                      WINHTTP_DEFAULT_ACCEPT_TYPES, reqFlags);
  if (!hReq) {
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSess);
    return false;
  }

  const wchar_t *hdrs = jsonApiHeaders
                            ? L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n"
                            : L"Accept: application/octet-stream, */*\r\n";
  bool ok = false;
  if (WinHttpSendRequest(hReq, hdrs, (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
      WinHttpReceiveResponse(hReq, nullptr)) {
    DWORD stCode = 0, stSize = sizeof(stCode);
    if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &stCode, &stSize, WINHTTP_NO_HEADER_INDEX)) {
      outHttpStatus = stCode;
    }
    static constexpr size_t kMaxDownloadBytes = 80ULL * 1024ULL * 1024ULL;
    uint8_t buf[16384];
    ok = true;
    while (true) {
      DWORD avail = 0;
      if (!WinHttpQueryDataAvailable(hReq, &avail)) { ok = false; break; }
      if (avail == 0) break;
      while (avail > 0) {
        const DWORD want = (avail > sizeof(buf)) ? (DWORD)sizeof(buf) : avail;
        DWORD got = 0;
        if (!WinHttpReadData(hReq, buf, want, &got)) { ok = false; break; }
        if (got == 0) break;
        if (outBytes.size() + got > kMaxDownloadBytes) { ok = false; break; }
        outBytes.insert(outBytes.end(), buf, buf + got);
        avail -= got;
      }
      if (!ok) break;
    }
  }

  WinHttpCloseHandle(hReq);
  WinHttpCloseHandle(hConn);
  WinHttpCloseHandle(hSess);
  return ok && (outHttpStatus == 200);
}

bool extractJsonStringFieldAfter(const std::string &s, size_t startPos, size_t limitPos,
                                 const char *quotedKey, std::string &outVal, size_t *outEndPos = nullptr) {
  outVal.clear();
  const size_t bound = std::min(limitPos, s.size());
  const size_t kPos  = s.find(quotedKey, startPos);
  if (kPos == std::string::npos || kPos >= bound) return false;
  size_t p = kPos + strlen(quotedKey);
  while (p < bound && (s[p] == ' ' || s[p] == '\t' || s[p] == '\r' || s[p] == '\n')) ++p;
  if (p >= bound || s[p] != ':') return false;
  ++p;
  while (p < bound && (s[p] == ' ' || s[p] == '\t' || s[p] == '\r' || s[p] == '\n')) ++p;
  if (p >= bound || s[p] != '"') return false;
  ++p;
  std::string res;
  while (p < bound) {
    const char c = s[p++];
    if (c == '\\' && p < bound) {
      const char esc = s[p++];
      if (esc == '"' || esc == '\\' || esc == '/') res.push_back(esc);
      else { res.push_back('\\'); res.push_back(esc); }
    } else if (c == '"') {
      outVal = std::move(res);
      if (outEndPos) *outEndPos = p;
      return true;
    } else {
      res.push_back(c);
    }
  }
  return false;
}

bool parseVersionTriplet(const std::string &tag, int &outMaj, int &outMin, int &outPat) {
  outMaj = outMin = outPat = 0;
  size_t i = 0;
  while (i < tag.size() && (tag[i] < '0' || tag[i] > '9')) ++i;
  if (i >= tag.size()) return false;
  auto readInt = [&](int &dst) -> bool {
    if (i >= tag.size() || tag[i] < '0' || tag[i] > '9') return false;
    int v = 0;
    while (i < tag.size() && tag[i] >= '0' && tag[i] <= '9') { v = v * 10 + (tag[i++] - '0'); }
    dst = v;
    return true;
  };
  if (!readInt(outMaj)) return false;
  if (i < tag.size() && tag[i] == '.') { ++i; (void)readInt(outMin); }
  if (i < tag.size() && tag[i] == '.') { ++i; (void)readInt(outPat); }
  return true;
}

bool queryGithubLatestReleaseSync(GithubReleaseUpdateInfo &outInfo,
                                  int curMaj = kStudioVerMajor,
                                  int curMin = kStudioVerMinor,
                                  int curPat = kStudioVerPatch,
                                  bool *outIsNewer = nullptr) {
  outInfo = GithubReleaseUpdateInfo{};
  if (outIsNewer) *outIsNewer = false;

  std::vector<uint8_t> body;
  DWORD httpSt = 0;
  bool fetched = winHttpFetchUrlBytes(
      L"https://api.github.com/repos/jbsanderson92/GunkDongleStudio/releases/latest",
      true, body, httpSt);
  if (!fetched && (httpSt == 404 || body.empty())) {
    fetched = winHttpFetchUrlBytes(
        L"https://api.github.com/repos/jbsanderson92/GunkDongleStudio/releases?per_page=5",
        true, body, httpSt);
  }
  if (!fetched || body.empty()) return false;

  const std::string json(reinterpret_cast<const char *>(body.data()), body.size());
  std::string tagStr;
  size_t afterTag = 0;
  if (!extractJsonStringFieldAfter(json, 0, json.size(), "\"tag_name\"", tagStr, &afterTag)) return false;

  const size_t nextTagPos = json.find("\"tag_name\"", afterTag);
  const size_t relLimit   = (nextTagPos == std::string::npos) ? json.size() : nextTagPos;

  int rMaj = 0, rMin = 0, rPat = 0;
  if (!parseVersionTriplet(tagStr, rMaj, rMin, rPat)) return false;

  std::string bestUrl, bestName;
  bool bestIsSetup = false;
  size_t cur = afterTag;
  while (cur < relLimit) {
    std::string dlUrl;
    size_t nextPos = cur;
    if (!extractJsonStringFieldAfter(json, cur, relLimit, "\"browser_download_url\"", dlUrl, &nextPos)) break;
    cur = nextPos;
    const size_t slash = dlUrl.find_last_of('/');
    const std::string fn = (slash != std::string::npos) ? dlUrl.substr(slash + 1U) : dlUrl;
    std::string fnLow = fn;
    for (char &ch : fnLow) { if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a'); }
    if (fnLow.size() > 4U && fnLow.substr(fnLow.size() - 4U) == ".exe") {
      if (fnLow.rfind("gunkdonglesetup", 0) == 0) {
        bestUrl = dlUrl; bestName = fn; bestIsSetup = true;
        break;
      }
      if (fnLow == "gunkdonglestudio.exe" && bestUrl.empty()) {
        bestUrl = dlUrl; bestName = fn; bestIsSetup = false;
      }
    }
  }
  if (bestUrl.empty()) return false;

  outInfo.tag                = updaterUtf8ToWide(tagStr);
  outInfo.asset_name         = updaterUtf8ToWide(bestName);
  outInfo.download_url       = updaterUtf8ToWide(bestUrl);
  outInfo.is_setup_installer = bestIsSetup;
  outInfo.ver_major          = rMaj;
  outInfo.ver_minor          = rMin;
  outInfo.ver_patch          = rPat;

  bool newer = false;
  if (rMaj != curMaj)      newer = (rMaj > curMaj);
  else if (rMin != curMin) newer = (rMin > curMin);
  else                     newer = (rPat > curPat);
  if (outIsNewer) *outIsNewer = newer;
  return true;
}

void startAsyncGithubUpdateCheck(HWND hwnd) {
  if (g_app.updateCheckInFlight.exchange(true)) return;
  std::thread([hwnd]() {
    GithubReleaseUpdateInfo info{};
    bool isNewer = false;
    const bool ok = queryGithubLatestReleaseSync(info, kStudioVerMajor, kStudioVerMinor, kStudioVerPatch, &isNewer);
    g_app.updateCheckInFlight.store(false);
    if (ok && isNewer && IsWindow(hwnd)) {
      auto *heapInfo = new GithubReleaseUpdateInfo(std::move(info));
      if (!PostMessageW(hwnd, WM_APP_GITHUB_UPDATE_FOUND, 0, (LPARAM)heapInfo)) delete heapInfo;
    }
  }).detach();
}

void startAsyncGithubUpdateDownload(HWND hwnd, const GithubReleaseUpdateInfo &info) {
  if (g_app.updateDownloadInFlight.exchange(true)) return;
  setStatus(L"Downloading update " + info.asset_name + L" (" + info.tag + L") from GitHub...", COL_CYAN);

  std::thread([hwnd, info]() {
    auto *res = new GithubDownloadedUpdate();
    res->tag                = info.tag;
    res->is_setup_installer = info.is_setup_installer;

    std::vector<uint8_t> peBytes;
    DWORD httpSt = 0;
    if (!winHttpFetchUrlBytes(info.download_url, false, peBytes, httpSt)) {
      wchar_t ebuf[160];
      swprintf(ebuf, 160, L"GitHub update download failed (HTTP %lu). Check internet connection.", (unsigned long)httpSt);
      res->error_msg = ebuf;
    } else if (peBytes.size() < 65536U || peBytes[0] != 'M' || peBytes[1] != 'Z') {
      res->error_msg = L"Downloaded update package did not pass Windows PE executable verification.";
    } else {
      wchar_t tmpDir[MAX_PATH]{};
      const DWORD tLen = GetTempPathW(MAX_PATH, tmpDir);
      std::wstring safeName = info.asset_name;
      for (wchar_t &wc : safeName) {
        if (wc == L'\\' || wc == L'/' || wc == L':' || wc == L'*' || wc == L'?' || wc == L'"' || wc == L'<' || wc == L'>' || wc == L'|') wc = L'_';
      }
      if (safeName.empty()) safeName = L"GunkDongleSetup_Update.exe";
      const std::wstring outPath = std::wstring(tmpDir, tLen ? tLen : 0U) + safeName;
      HANDLE hf = CreateFileW(outPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
      if (hf == INVALID_HANDLE_VALUE) {
        res->error_msg = L"Could not write update package to Windows %TEMP% folder.";
      } else {
        DWORD wr = 0;
        const BOOL wOk = WriteFile(hf, peBytes.data(), (DWORD)peBytes.size(), &wr, nullptr);
        FlushFileBuffers(hf);
        CloseHandle(hf);
        if (wOk && wr == (DWORD)peBytes.size()) {
          res->ok = true; res->local_path = outPath;
        } else {
          res->error_msg = L"Incomplete disk write while saving downloaded GitHub update.";
        }
      }
    }
    g_app.updateDownloadInFlight.store(false);
    if (!IsWindow(hwnd) || !PostMessageW(hwnd, WM_APP_GITHUB_UPDATE_DOWNLOADED, 0, (LPARAM)res)) delete res;
  }).detach();
}

LRESULT CALLBACK StudioWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (g_wmActivateInstance != 0 && msg == g_wmActivateInstance) {
    restoreStudioWindow(hwnd);
    setStatus(L"Focused existing Gunk Dongle Studio v2.2.0 window.", COL_TEAL);
    return 1;
  }

  switch (msg) {
    case WM_CREATE: {
      g_app.hwnd  = hwnd;
      g_app.dpi   = queryWindowDpi(hwnd);
      g_app.scale = (float)g_app.dpi / 96.0f;
      applyDarkWindowTitlebar(hwnd);
      if (g_app.hAppIconBig)   SendMessageW(hwnd, WM_SETICON, ICON_BIG,   (LPARAM)g_app.hAppIconBig);
      if (g_app.hAppIconSmall) SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)g_app.hAppIconSmall);
      ensureTrayIcon(hwnd, true);
      DragAcceptFiles(hwnd, TRUE);

      if (g_app.screenshotPath.empty()) {
        startJ2534YieldWatcher(hwnd);
        winrt_ble::startBackgroundBleWatcher();
      }

      syncDraftsFromSession();

      g_app.manualUi.init(hwnd, [](const std::wstring &m, Gdiplus::ARGB col) { setStatus(m, col); });
      g_app.vaultUi.init(
          hwnd,
          [](const std::wstring &m, Gdiplus::ARGB col) { setStatus(m, col); },
          [](bool enteringModal) { g_app.inModalDialog = enteringModal; },
          []() { jumpToManualChapter(manual_ui::MAN_CH_OFFLINE_VAULT); });
      g_app.tcm.init(
          hwnd, &g_app.session,
          [](const std::wstring &m, Gdiplus::ARGB col) { setStatus(m, col); },
          [](bool enteringModal) { g_app.inModalDialog = enteringModal; },
          []() {
            g_app.activePage = PAGE_LOCAL_VAULT;
            g_app.scrollY    = 0.0f;
            g_app.vaultUi.refreshConnectedHandheldAndDrives();
            if (g_app.hwnd) InvalidateRect(g_app.hwnd, nullptr, FALSE);
          },
          []() { jumpToManualChapter(manual_ui::MAN_CH_AW55_TCM_SUITE); });
      g_app.cim.init(
          hwnd, &g_app.session,
          [](const std::wstring &m, Gdiplus::ARGB col) { setStatus(m, col); },
          [](bool enteringModal) { g_app.inModalDialog = enteringModal; },
          []() {
            g_app.activePage = PAGE_LOCAL_VAULT;
            g_app.scrollY    = 0.0f;
            g_app.vaultUi.refreshConnectedHandheldAndDrives();
            if (g_app.hwnd) InvalidateRect(g_app.hwnd, nullptr, FALSE);
          },
          []() { jumpToManualChapter(manual_ui::MAN_CH_CIM_BODY_SUITE); });
      g_app.gunkFw.init(
          hwnd, &g_app.session, &g_app.cim,
          [](const std::wstring &m, Gdiplus::ARGB col) { setStatus(m, col); },
          [](bool enteringModal) { g_app.inModalDialog = enteringModal; },
          [](int settingsModIdx) {
            g_app.extraFactory.setSelectedModule(settingsModIdx);
            g_app.activePage = PAGE_EXTRA_FACTORY;
            g_app.scrollY    = 0.0f;
            if (g_app.hwnd) InvalidateRect(g_app.hwnd, nullptr, FALSE);
          });
      g_app.diagSps.init(
          hwnd, &g_app.session,
          [](const std::wstring &m, Gdiplus::ARGB col) { setStatus(m, col); },
          [](bool enteringModal) { g_app.inModalDialog = enteringModal; });
      g_app.extraFactory.init(
          hwnd, &g_app.session, &g_app.gunkFw,
          [](const std::wstring &m, Gdiplus::ARGB col) { setStatus(m, col); },
          [](bool enteringModal) { g_app.inModalDialog = enteringModal; });
      g_app.sidCustom.init(
          hwnd, &g_app.session,
          [](const std::wstring &m, Gdiplus::ARGB col) { setStatus(m, col); },
          [](bool enteringModal) { g_app.inModalDialog = enteringModal; });
      if (!g_app.initCalPath.empty()) {
        g_app.tcm.loadCalibrationFile(g_app.initCalPath, g_app.initTcmView, g_app.initTcmPreset);
      }

      g_app.j2534Status     = j2534::queryStatus();
      g_app.dpduDraft       = j2534::loadDpduConfig();
      g_app.fastInitEditBuf = utf8ToWide(g_app.dpduDraft.fast_init_pins.c_str());
      SetTimer(hwnd, TIMER_TELEM_POLL, 600, nullptr);

      if (g_app.initScrollLogical > 0.0f) {
        g_app.scrollY = S(g_app.initScrollLogical);
      }
      if (!g_app.screenshotPath.empty()) {
        refreshPortsList(true);
        if (g_app.selectedPortIdx >= 0 && g_app.ports[(size_t)g_app.selectedPortIdx].is_vid_303a) {
          connectSelectedPort(false);
        }
        if (g_app.autoCableForShot && g_app.isConnected) {
          g_app.cableRes = g_app.session.runCableTest200();
          setStatus(g_app.cableRes.verdict, COL_EMERALD);
        }
        if (g_app.autoJ2534ForShot) {
          std::wstring p = g_app.isConnected ? g_app.session.connectedPort() : L"AUTO";
          if (g_app.isConnected) {
            g_app.session.disconnect();
            g_app.isConnected = false;
          }
          g_app.j2534Res = j2534::runLiveProbe32(p);
          connectSelectedPort(false);
          setStatus(g_app.j2534Res.verdict, g_app.j2534Res.passed ? COL_EMERALD : COL_DANGER);
        }
        SetTimer(hwnd, TIMER_SCREENSHOT, 350, nullptr);
      } else {
        PostMessageW(hwnd, WM_APP_FIRST_LAUNCH_VAULT, 0, 0);
        PostMessageW(hwnd, WM_APP_DEFERRED_AUTOCONNECT, 0, 0);
        PostMessageW(hwnd, WM_APP_STARTUP_DRIVER_PROMPT, 0, 0);
        PostMessageW(hwnd, WM_APP_CHECK_GITHUB_UPDATE, 0, 0);
      }
      return 0;
    }

    case WM_APP_FIRST_LAUNCH_VAULT: {
      std::wstring vaultBanner;
      bool freshImport = false;
      g_app.inModalDialog = true;
      const bool ok = workspace_prep::runSmartFirstLaunchVaultFlow(
          hwnd, g_app.scale, true, false, &vaultBanner, &freshImport);
      g_app.inModalDialog = false;
      if (!vaultBanner.empty()) {
        setStatus(vaultBanner, ok ? (freshImport ? COL_CYAN : COL_EMERALD) : COL_AMBER);
      }
      if (ok) {
        triggerAsyncHandheldVaultProvision(hwnd, true);
      }
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }

    case WM_APP_AUTO_PROV_P4_DONE: {
      auto *pSum = reinterpret_cast<std::wstring *>(lp);
      if (pSum) {
        if (!pSum->empty() && !g_app.busyWorker.load() && !g_app.flashRunning) {
          setStatus(*pSum, (wp != 0) ? COL_EMERALD : COL_AMBER);
        }
        delete pSum;
      }
      g_app.vaultUi.refreshConnectedHandheldAndDrives();
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }

    case WM_ACTIVATEAPP: {
      return 0;
    }

    case WM_SIZE: {
      if (wp == SIZE_MINIMIZED && g_app.screenshotPath.empty()) {
        if (g_app.minToTray) {
          ensureTrayIcon(hwnd, true);
          ShowWindow(hwnd, SW_HIDE);
        }
      }
      return 0;
    }

    case WM_DEVICECHANGE: {
      if (wp == DBT_DEVNODES_CHANGED || wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEREMOVECOMPLETE) {
        g_app.vaultUi.refreshConnectedHandheldAndDrives();
        if (wp == DBT_DEVICEARRIVAL) {
          triggerAsyncHandheldVaultProvision(hwnd, true);
        }
        if (isAnySuiteJobOrPauseActive()) {
          refreshPortsList(true);
          pollAllSuiteHotplugWatchers();
          const bool nowConn = g_app.session.isConnected();
          if (g_app.isConnected != nowConn) {
            g_app.isConnected = nowConn;
            if (nowConn) syncDraftsFromSession();
          }
          InvalidateRect(hwnd, nullptr, FALSE);
          return TRUE;
        }
        if (!g_app.busyWorker.load() && !g_app.flashRunning && !g_app.j2534Testing) {
          const size_t prevCount = g_app.ports.size();
          refreshPortsList(true);
          if (!g_app.isConnected && g_app.ports.size() > prevCount &&
              g_app.selectedPortIdx >= 0 && IsWindowVisible(hwnd) && !IsIconic(hwnd) &&
              GetForegroundWindow() == hwnd) {
            connectSelectedPort(false);
          } else if (g_app.ports.size() != prevCount) {
            setStatus(g_app.ports.empty()
                          ? L"USB hotplug: No Gunk Dongle (VID_303A) COM ports attached."
                          : (L"USB hotplug: Detected " + g_app.ports[0].port + L" (VID_303A)."),
                      g_app.ports.empty() ? COL_AMBER : COL_TEAL);
          }
          InvalidateRect(hwnd, nullptr, FALSE);
        }
      }
      return TRUE;
    }

    case WM_DROPFILES: {
      handleGlobalDropFiles(hwnd, reinterpret_cast<HDROP>(wp));
      return 0;
    }

    case WM_APP_DEFERRED_AUTOCONNECT: {
      refreshPortsList(true, 180U);
      if (g_app.selectedPortIdx >= 0 &&
          (g_app.ports[(size_t)g_app.selectedPortIdx].is_vid_303a ||
           g_app.ports[(size_t)g_app.selectedPortIdx].is_ble)) {
        connectSelectedPort(false);
      }
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }

    case WM_APP_STARTUP_DRIVER_PROMPT: {
      runStartupDriverPromptIfNeeded(hwnd);
      return 0;
    }

    case WM_APP_TRAY_ICON: {
      if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) {
        restoreStudioWindow(hwnd);
      } else if (lp == WM_RBUTTONUP) {
        POINT pt = {};
        GetCursorPos(&pt);
        ScreenToClient(hwnd, &pt);
        const int cmd = ownerdraw_ui::showThemedPopupMenu(
            hwnd, pt.x, pt.y,
            {
              {4001, L"Open Gunk Dongle 9-3NG & BLS Suite v3.0.0", false, true},
              {4002, L"Exit", false, true},
            },
            g_app.scale);
        if (cmd == 4001) {
          restoreStudioWindow(hwnd);
        } else if (cmd == 4002) {
          DestroyWindow(hwnd);
        }
      }
      return 0;
    }

    case WM_DPICHANGED: {
      g_app.dpi   = HIWORD(wp);
      g_app.scale = (float)g_app.dpi / 96.0f;
      const RECT *prcNew = reinterpret_cast<const RECT *>(lp);
      if (prcNew) {
        SetWindowPos(hwnd, nullptr, prcNew->left, prcNew->top,
                     prcNew->right - prcNew->left, prcNew->bottom - prcNew->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
      }
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }

    case WM_GETMINMAXINFO: {
      auto *mmi = reinterpret_cast<MINMAXINFO *>(lp);
      const float sc = (g_app.scale > 0.5f) ? g_app.scale : 1.0f;
      mmi->ptMinTrackSize.x = (LONG)(1040.0f * sc);
      mmi->ptMinTrackSize.y = (LONG)(680.0f * sc);
      return 0;
    }

    case WM_ERASEBKGND:
      return 1;

    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC hdc = BeginPaint(hwnd, &ps);
      RECT rc;
      GetClientRect(hwnd, &rc);
      const int w = std::max<int>(1, rc.right - rc.left);
      const int h = std::max<int>(1, rc.bottom - rc.top);

      HDC memDC = CreateCompatibleDC(hdc);
      HBITMAP memBmp = CreateCompatibleBitmap(hdc, w, h);
      HGDIOBJ oldBmp = SelectObject(memDC, memBmp);

      {
        Gdiplus::Graphics g(memDC);
        renderStudioCanvas(g, w, h);
      }

      BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
      SelectObject(memDC, oldBmp);
      DeleteObject(memBmp);
      DeleteDC(memDC);
      EndPaint(hwnd, &ps);
      return 0;
    }

    case WM_MOUSELEAVE:
      theme_v246::updateGlobalHoverCursor(-1000.0f, -1000.0f, 0.0f);
      if (g_app.hoverId != 0) {
        g_app.hoverId = 0;
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;

    case WM_MOUSEMOVE: {
      const float mx = (float)GET_X_LPARAM(lp);
      const float my = (float)GET_Y_LPARAM(lp);
      g_app.mouseCanvasX = mx;
      g_app.mouseCanvasY = my;
      theme_v246::updateGlobalHoverCursor(mx, my, g_app.headerHeightPx);
      {
        TRACKMOUSEEVENT tme{};
        tme.cbSize    = sizeof(tme);
        tme.dwFlags   = TME_LEAVE;
        tme.hwndTrack = hwnd;
        TrackMouseEvent(&tme);
      }

      if (g_app.activePage == PAGE_TCM_SUITE && g_app.tcm.onMouseMove(mx, my, g_app.headerHeightPx)) {
        SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
        return 0;
      }

      if (g_app.draggingSlider) {
        updateBrightnessFromMouseX(mx);
        return 0;
      }
      if (g_app.draggingScroll && g_app.scrollTrackRc.Height > g_app.scrollThumbRc.Height) {
        const float avail = g_app.scrollTrackRc.Height - g_app.scrollThumbRc.Height;
        const float dy    = my - g_app.dragScrollGrabY;
        g_app.scrollY     = std::clamp(g_app.dragScrollInit + (dy / avail) * g_app.maxScrollY,
                                       0.0f, g_app.maxScrollY);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
      }

      int newHover = 0;
      for (auto it = g_app.hits.rbegin(); it != g_app.hits.rend(); ++it) {
        if (!it->in_header && my < g_app.headerHeightPx) continue;
        if (it->rc.Contains(mx, my)) {
          newHover = it->id;
          break;
        }
      }
      if (newHover != g_app.hoverId) {
        g_app.hoverId = newHover;
      }
      InvalidateRect(hwnd, nullptr, FALSE);
      SetCursor(LoadCursorW(nullptr, (newHover != 0) ? IDC_HAND : IDC_ARROW));
      return 0;
    }

    case WM_LBUTTONDOWN: {
      SetFocus(hwnd);
      const float mx = (float)GET_X_LPARAM(lp);
      const float my = (float)GET_Y_LPARAM(lp);

      if (g_app.maxScrollY > 1.0f && my >= g_app.headerHeightPx) {
        if (g_app.scrollThumbRc.Contains(mx, my)) {
          g_app.draggingScroll  = true;
          g_app.dragScrollGrabY = my;
          g_app.dragScrollInit  = g_app.scrollY;
          SetCapture(hwnd);
          return 0;
        }
        if (g_app.scrollTrackRc.Contains(mx, my)) {
          float ratio = std::clamp((my - g_app.scrollTrackRc.Y) / std::max(1.0f, g_app.scrollTrackRc.Height), 0.0f, 1.0f);
          g_app.scrollY = ratio * g_app.maxScrollY;
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        }
      }

      bool hitHex      = false;
      bool hitFastInit = false;
      bool hitR1       = false;
      bool hitR2       = false;
      for (auto it = g_app.hits.rbegin(); it != g_app.hits.rend(); ++it) {
        if (!it->in_header && my < g_app.headerHeightPx) continue;
        if (it->rc.Contains(mx, my)) {
          if (it->id == HIT_BRIGHT_SLIDER) {
            g_app.hexEditing      = false;
            g_app.fastInitEditing = false;
            g_app.r1Editing       = false;
            g_app.r2Editing       = false;
            g_app.tcm.cancelInlineEdits();
            g_app.draggingSlider  = true;
            SetCapture(hwnd);
            updateBrightnessFromMouseX(mx);
            return 0;
          }
          if (it->id == HIT_HEX_INPUT) {
            hitHex = true;
          } else if (g_app.hexEditing) {
            g_app.hexEditing = false;
            applyHexInputToIdleRgb(false);
          }
          if (it->id == HIT_FASTINIT_INPUT) {
            hitFastInit = true;
          } else if (g_app.fastInitEditing) {
            g_app.fastInitEditing = false;
            commitFastInitPinsEdit(false);
          }
          if (it->id == HIT_CUSTOM_R1_INPUT) hitR1 = true;
          if (it->id == HIT_CUSTOM_R2_INPUT) hitR2 = true;
          if (!hitR1 && g_app.r1Editing) { g_app.r1Editing = false; commitCustomVbatEdit(); }
          if (!hitR2 && g_app.r2Editing) { g_app.r2Editing = false; commitCustomVbatEdit(); }
          if (g_app.activePage == PAGE_TCM_SUITE && g_app.tcm.isEditingCell()) {
            g_app.tcm.cancelInlineEdits();
          }
          if (g_app.activePage == PAGE_MANUAL_GUIDE && g_app.manualUi.isSearchFocused()) {
            g_app.manualUi.clearSearchFocus();
          }
          auto cb = it->onClick;
          if (cb) cb();
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        }
      }

      if (g_app.activePage == PAGE_MANUAL_GUIDE && g_app.manualUi.isSearchFocused()) {
        g_app.manualUi.clearSearchFocus();
        InvalidateRect(hwnd, nullptr, FALSE);
      }

      if (g_app.activePage == PAGE_TCM_SUITE && g_app.tcm.onMouseDown(mx, my, g_app.headerHeightPx)) {
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
      }

      if (!hitHex && g_app.hexEditing) {
        g_app.hexEditing = false;
        applyHexInputToIdleRgb(true);
      }
      if (!hitFastInit && g_app.fastInitEditing) {
        g_app.fastInitEditing = false;
        commitFastInitPinsEdit(true);
      }
      if (!hitR1 && g_app.r1Editing) { g_app.r1Editing = false; commitCustomVbatEdit(); InvalidateRect(hwnd, nullptr, FALSE); }
      if (!hitR2 && g_app.r2Editing) { g_app.r2Editing = false; commitCustomVbatEdit(); InvalidateRect(hwnd, nullptr, FALSE); }
      return 0;
    }

    case WM_LBUTTONUP: {
      const float mx = (float)GET_X_LPARAM(lp);
      const float my = (float)GET_Y_LPARAM(lp);
      if (g_app.activePage == PAGE_TCM_SUITE && g_app.tcm.onMouseUp(mx, my)) {
        return 0;
      }
      if (g_app.draggingSlider || g_app.draggingScroll) {
        g_app.draggingSlider = false;
        g_app.draggingScroll = false;
        ReleaseCapture();
      }
      return 0;
    }

    case WM_RBUTTONDOWN: {
      SetFocus(hwnd);
      const float mx = (float)GET_X_LPARAM(lp);
      const float my = (float)GET_Y_LPARAM(lp);
      if (g_app.activePage == PAGE_TCM_SUITE && g_app.tcm.onRightMouseDown(mx, my, g_app.headerHeightPx)) {
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
      }
      return 0;
    }

    case WM_RBUTTONUP: {
      const float mx = (float)GET_X_LPARAM(lp);
      const float my = (float)GET_Y_LPARAM(lp);
      if (g_app.activePage == PAGE_TCM_SUITE && g_app.tcm.onRightMouseUp(mx, my)) {
        return 0;
      }
      return 0;
    }

    case WM_MOUSEWHEEL: {
      int delta = GET_WHEEL_DELTA_WPARAM(wp);
      POINT ptWheel = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      ScreenToClient(hwnd, &ptWheel);
      if (g_app.activePage == PAGE_TCM_SUITE &&
          g_app.tcm.onMouseWheel((float)ptWheel.x, (float)ptWheel.y, g_app.headerHeightPx, delta)) {
        return 0;
      }
      g_app.scrollY = std::clamp(g_app.scrollY - ((float)delta / 120.0f) * S(72.0f),
                                 0.0f, g_app.maxScrollY);
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }

    case WM_KEYDOWN: {
      if (g_app.activePage == PAGE_GUNK68K_LIVE && gunk68k_vm::handleWin32KeyDown(wp)) {
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
      }
      if (g_app.activePage == PAGE_TCM_SUITE && g_app.tcm.onKeyDown(wp)) {
        return 0;
      }
      if (g_app.activePage == PAGE_MANUAL_GUIDE && g_app.manualUi.onKeyDown(wp)) {
        return 0;
      }

      if (g_app.r1Editing || g_app.r2Editing) {
        std::wstring &buf = g_app.r1Editing ? g_app.r1EditBuf : g_app.r2EditBuf;
        if (wp == VK_RETURN || wp == VK_ESCAPE) {
          g_app.r1Editing = g_app.r2Editing = false;
          commitCustomVbatEdit();
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        }
        if (wp == VK_BACK) {
          if (!buf.empty()) buf.pop_back();
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        }
        return 0;
      }

      if (g_app.fastInitEditing) {
        if (wp == VK_RETURN) {
          g_app.fastInitEditing = false;
          commitFastInitPinsEdit(true);
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        }
        if (wp == VK_ESCAPE) {
          g_app.fastInitEditing = false;
          g_app.fastInitEditBuf = utf8ToWide(g_app.dpduDraft.fast_init_pins.c_str());
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        }
        if (wp == VK_BACK) {
          if (!g_app.fastInitEditBuf.empty()) g_app.fastInitEditBuf.pop_back();
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        }
        if (wp == 'V' && (GetKeyState(VK_CONTROL) & 0x8000)) {
          if (OpenClipboard(hwnd)) {
            HANDLE hData = GetClipboardData(CF_UNICODETEXT);
            if (hData) {
              const wchar_t *pTxt = static_cast<const wchar_t *>(GlobalLock(hData));
              if (pTxt) {
                std::wstring clean;
                for (size_t i = 0; pTxt[i] != L'\0' && clean.size() < 96U; ++i) {
                  wchar_t c = (wchar_t)towupper(pTxt[i]);
                  if ((c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'F') || c == L':' || c == L' ' || c == L',') {
                    clean.push_back(c);
                  }
                }
                g_app.fastInitEditBuf = clean;
                GlobalUnlock(hData);
              }
            }
            CloseClipboard();
          }
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        }
        return 0;
      }

      if (g_app.hexEditing || g_app.txrxHexEditing) {
        const bool isTxrx = g_app.txrxHexEditing;
        std::wstring &hbuf = isTxrx ? g_app.txrxHexEditBuf : g_app.hexEditBuf;
        if (wp == VK_RETURN) {
          g_app.hexEditing = g_app.txrxHexEditing = false;
          if (isTxrx) applyHexInputToTxrxRgb(true);
          else        applyHexInputToIdleRgb(true);
          return 0;
        }
        if (wp == VK_ESCAPE) {
          g_app.hexEditing = g_app.txrxHexEditing = false;
          hbuf = formatHexRgb(isTxrx ? g_app.ledDraft.txrx_rgb : g_app.ledDraft.idle_rgb);
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        }
        if (wp == VK_BACK) {
          if (!hbuf.empty()) hbuf.pop_back();
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        }
        if (wp == 'V' && (GetKeyState(VK_CONTROL) & 0x8000)) {
          if (OpenClipboard(hwnd)) {
            HANDLE hData = GetClipboardData(CF_UNICODETEXT);
            if (hData) {
              const wchar_t *pTxt = static_cast<const wchar_t *>(GlobalLock(hData));
              if (pTxt) {
                std::wstring hex;
                for (size_t i = 0; pTxt[i] != L'\0' && hex.size() < 6U; ++i) {
                  wchar_t c = (wchar_t)towupper(pTxt[i]);
                  if ((c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'F')) hex.push_back(c);
                }
                if (!hex.empty()) hbuf = hex;
                GlobalUnlock(hData);
              }
            }
            CloseClipboard();
          }
          if (hbuf.size() == 6U) {
            if (isTxrx) applyHexInputToTxrxRgb(true);
            else        applyHexInputToIdleRgb(true);
          }
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        }
        return 0;
      }

      if (wp == VK_NEXT) {
        g_app.scrollY = std::clamp(g_app.scrollY + S(260.0f), 0.0f, g_app.maxScrollY);
        InvalidateRect(hwnd, nullptr, FALSE);
      } else if (wp == VK_PRIOR) {
        g_app.scrollY = std::clamp(g_app.scrollY - S(260.0f), 0.0f, g_app.maxScrollY);
        InvalidateRect(hwnd, nullptr, FALSE);
      } else if (wp == VK_HOME) {
        g_app.scrollY = 0.0f;
        InvalidateRect(hwnd, nullptr, FALSE);
      } else if (wp == VK_END) {
        g_app.scrollY = g_app.maxScrollY;
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    }

    case WM_CHAR: {
      if (g_app.activePage == PAGE_TCM_SUITE && g_app.tcm.onChar(wp)) {
        return 0;
      }
      if (g_app.activePage == PAGE_MANUAL_GUIDE && g_app.manualUi.onChar(wp)) {
        return 0;
      }
      if (g_app.r1Editing || g_app.r2Editing) {
        std::wstring &buf = g_app.r1Editing ? g_app.r1EditBuf : g_app.r2EditBuf;
        wchar_t c = (wchar_t)wp;
        if ((c >= L'0' && c <= L'9') || (c == L'.' && buf.find(L'.') == std::wstring::npos)) {
          if (buf.size() < 8U) {
            buf.push_back(c);
            InvalidateRect(hwnd, nullptr, FALSE);
          }
        }
        return 0;
      }
      if (g_app.fastInitEditing) {
        wchar_t c = (wchar_t)towupper((wint_t)wp);
        if ((c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'F') || c == L':' || c == L' ' || c == L',') {
          if (g_app.fastInitEditBuf.size() < 96U) {
            g_app.fastInitEditBuf.push_back(c);
            InvalidateRect(hwnd, nullptr, FALSE);
          }
        }
        return 0;
      }
      if (g_app.hexEditing || g_app.txrxHexEditing) {
        const bool isTxrx = g_app.txrxHexEditing;
        std::wstring &hbuf = isTxrx ? g_app.txrxHexEditBuf : g_app.hexEditBuf;
        wchar_t c = (wchar_t)towupper((wint_t)wp);
        if ((c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'F')) {
          if (hbuf.size() >= 6U) hbuf.clear();
          hbuf.push_back(c);
          if (hbuf.size() == 6U) {
            if (isTxrx) applyHexInputToTxrxRgb(true);
            else        applyHexInputToIdleRgb(true);
          }
          InvalidateRect(hwnd, nullptr, FALSE);
        }
      }
      return 0;
    }

    case WM_TIMER: {
      if (wp == TIMER_TELEM_POLL) {
        if (isAnySuiteJobOrPauseActive()) {
          pollAllSuiteHotplugWatchers();
          const bool nowConn = g_app.session.isConnected();
          if (g_app.isConnected != nowConn) {
            g_app.isConnected = nowConn;
            if (nowConn) {
              refreshPortsList(true);
              syncDraftsFromSession();
            }
            InvalidateRect(hwnd, nullptr, FALSE);
          }
          return 0;
        }
        if (g_app.session.isExclusiveWriteBusy()) {
          return 0; // Suspend background telemetry & gauge polling during active flash / EEPROM / key wizards
        }
        if (g_app.isConnected && !g_app.busyWorker.load()) {
          GunkHelloInfoRsp h = {};
          GunkDongTelemetryRsp t = {};
          if (g_app.session.pollTelemetry(&h, &t)) {
            g_app.hello = h;
            g_app.telem = t;
            // Automatic READ CAR trigger when vehicle battery >= 11.0 V and ignition wakes up!
            if (t.vbat_mv < 6000U && g_app.session.hasActiveCarProfile()) {
              g_app.session.clearActiveCarProfile();
            } else if (t.vbat_mv >= 11000U && !g_app.session.hasActiveCarProfile() &&
                       !isAnySuiteWorkerBusy() && !g_app.session.hasActiveDongleJob() &&
                       (qpcNowMs() - g_app.lastAutoReadCarTryMs) >= 6500.0) {
              g_app.lastAutoReadCarTryMs = qpcNowMs();
              g_app.gunkFw.actionCheckCarAndModuleStatus();
            }
            InvalidateRect(hwnd, nullptr, FALSE);
          } else {
            g_app.isConnected = false;
            g_app.session.clearActiveCarProfile();
            setStatus(L"Dongle link lost \u2014 USB-C unplugged or out of Bluetooth LE range.", COL_AMBER);
          }
        }
        return 0;
      }
      if (wp == TIMER_GUNK68K_VFD) {
        if (g_app.activePage == PAGE_GUNK68K_LIVE) {
          InvalidateRect(hwnd, nullptr, FALSE);
        } else {
          KillTimer(hwnd, TIMER_GUNK68K_VFD);
        }
        return 0;
      }
      if (wp == TIMER_SCREENSHOT) {
        KillTimer(hwnd, TIMER_SCREENSHOT);
        RECT rc;
        GetClientRect(hwnd, &rc);
        const int shotW = std::max<int>((int)(1360.0f * g_app.scale), rc.right - rc.left);
        const int shotH = std::max<int>((int)(1014.0f * g_app.scale), rc.bottom - rc.top);
        saveCanvasPng(g_app.screenshotPath, shotW, shotH);
        g_app.session.disconnect();
        DestroyWindow(hwnd);
        return 0;
      }
      return 0;
    }

    case tcm_suite::WM_APP_TCM_REFRESH:
    case cim_suite::WM_APP_CIM_REFRESH:
    case gunk_fw::WM_APP_GUNK_FW_REFRESH:
    case diag_sps::WM_APP_DIAG_SPS_REFRESH: {
      const bool nowConn = g_app.session.isConnected();
      if (g_app.isConnected != nowConn) {
        g_app.isConnected = nowConn;
        if (nowConn) {
          refreshPortsList(true);
          syncDraftsFromSession();
        }
      }
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }

    case WM_APP_YIELDED_J2534: {
      g_app.isConnected = false;
      g_app.yieldState  = YIELD_TO_J2534;
      setStatus(L"YIELDED TO J2534 DRIVER \u2014 Released COM port in <25 ms for external J2534 Pass-Thru tool. Click CONNECT to resume.", COL_AMBER);
      return 0;
    }

    case WM_APP_J2534_FINISHED: {
      const bool shouldReconnect = (wp != 0);
      auto *pRes = reinterpret_cast<J2534ProbeResult *>(lp);
      if (pRes) {
        g_app.j2534Res = *pRes;
        delete pRes;
      }
      g_app.j2534Testing = false;
      g_app.busyWorker   = false;
      g_app.j2534Status  = j2534::queryStatus();
      if (shouldReconnect) {
        connectSelectedPort(false);
      }
      setStatus(g_app.j2534Res.verdict, g_app.j2534Res.passed ? COL_EMERALD : COL_DANGER);
      return 0;
    }

    case WM_APP_CABLE_PROGRESS: {
      g_app.cableDone  = (uint32_t)wp;
      g_app.cableTotal = (uint32_t)lp;
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }

    case WM_APP_CABLE_FINISHED: {
      auto *pRes = reinterpret_cast<CableTestResult *>(lp);
      if (pRes) {
        g_app.cableRes = *pRes;
        delete pRes;
      }
      g_app.cableRunning = false;
      g_app.busyWorker   = false;
      setStatus(g_app.cableRes.verdict,
                g_app.cableRes.passed ? COL_EMERALD : (g_app.cableRes.warn ? COL_AMBER : COL_DANGER));
      return 0;
    }

    case WM_APP_FLASH_PROGRESS: {
      g_app.flashPct = (int)wp;
      auto *pStr = reinterpret_cast<std::wstring *>(lp);
      if (pStr) {
        g_app.flashStatus = *pStr;
        delete pStr;
      }
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }

    case WM_APP_FLASH_FINISHED: {
      const bool ok = (wp != 0);
      auto *pMsg = reinterpret_cast<std::wstring *>(lp);
      std::wstring msg = pMsg ? *pMsg : L"";
      delete pMsg;

      g_app.flashRunning = false;
      g_app.busyWorker   = false;
      g_app.flashPct     = ok ? 100 : 0;
      g_app.flashStatus  = msg;

      if (ok) {
        refreshPortsList(true);
        connectSelectedPort(false);
        setStatus(msg, COL_EMERALD);
      } else {
        setStatus(msg, COL_DANGER);
      }
      return 0;
    }

    case WM_APP_CHECK_GITHUB_UPDATE: {
      if (g_app.screenshotPath.empty() && !g_app.busyWorker.load() &&
          !g_app.flashRunning && !isAnySuiteJobOrPauseActive()) {
        startAsyncGithubUpdateCheck(hwnd);
      }
      return 0;
    }

    case WM_APP_GITHUB_UPDATE_FOUND: {
      std::unique_ptr<GithubReleaseUpdateInfo> pInfo(reinterpret_cast<GithubReleaseUpdateInfo *>(lp));
      if (!pInfo || !g_app.screenshotPath.empty() || g_app.busyWorker.load() ||
          g_app.flashRunning || g_app.j2534Testing || g_app.inModalDialog ||
          isAnySuiteJobOrPauseActive()) {
        return 0;
      }
      std::wstring prompt =
          L"A new Gunk Dongle 9-3NG & BLS Suite update is available on GitHub!\n\n"
          L"Installed Version:   v3.0.0\n"
          L"Latest Release:      " + pInfo->tag + L"\n"
          L"Update Package:      " + pInfo->asset_name + L"\n\n"
          L"Click OK to automatically download and launch the update now.";
      g_app.inModalDialog = true;
      const int ans = ownerdraw_ui::showThemedModalDialog(
          hwnd,
          L"Gunk Dongle 9-3NG & BLS Suite \u2014 Update Available",
          prompt,
          {
            {IDOK,     L"DOWNLOAD & INSTALL", ownerdraw_ui::OBTN_EMERALD},
            {IDCANCEL, L"LATER",              ownerdraw_ui::OBTN_NEUTRAL},
          },
          g_app.scale);
      g_app.inModalDialog = false;
      if (ans == IDOK) {
        startAsyncGithubUpdateDownload(hwnd, *pInfo);
      } else {
        setStatus(L"Update " + pInfo->tag + L" available on GitHub (skipped for this session).", COL_TEXT_SECONDARY);
      }
      return 0;
    }

    case WM_APP_GITHUB_UPDATE_DOWNLOADED: {
      std::unique_ptr<GithubDownloadedUpdate> pDl(reinterpret_cast<GithubDownloadedUpdate *>(lp));
      if (!pDl) return 0;
      if (!pDl->ok) {
        setStatus(pDl->error_msg, COL_DANGER);
        if (!g_app.inModalDialog && !isAnySuiteJobOrPauseActive()) {
          g_app.inModalDialog = true;
          (void)ownerdraw_ui::showThemedModalDialog(
              hwnd, L"Update Download Error", pDl->error_msg,
              {{IDOK, L"OK", ownerdraw_ui::OBTN_NEUTRAL}}, g_app.scale);
          g_app.inModalDialog = false;
        }
        return 0;
      }
      if (g_app.busyWorker.load() || g_app.flashRunning || isAnySuiteJobOrPauseActive()) {
        setStatus(L"Update downloaded to " + pDl->local_path + L" (finish active job before running installer).", COL_AMBER);
        return 0;
      }
      if (g_app.isConnected) {
        g_app.session.disconnect();
        g_app.isConnected = false;
      }
      HINSTANCE hLaunch = ShellExecuteW(hwnd, L"open", pDl->local_path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      if ((INT_PTR)hLaunch > 32) {
        DestroyWindow(hwnd);
      } else {
        setStatus(L"Downloaded update to " + pDl->local_path + L" (launch cancelled or blocked by UAC).", COL_AMBER);
      }
      return 0;
    }

    case WM_APP_GUNK68K_FINISHED: {
      if (wp != 0) {
        connectSelectedPort(true);
      } else {
        setStatus(L"Gunk68K Card Emulator closed \u2014 Studio ready.", COL_TEAL);
      }
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }

    case WM_DESTROY: {
      KillTimer(hwnd, TIMER_TELEM_POLL);
      KillTimer(hwnd, TIMER_GUNK68K_VFD);
      gunk68k_vm::attachLiveDongleSession(nullptr);
      gunk68k_vm::stopInteractiveWorkerThread();
      ensureTrayIcon(hwnd, false);
      stopJ2534YieldWatcher();
      winrt_ble::stopBackgroundBleWatcher();
      if (g_app.gunk68kWaitThread.joinable()) g_app.gunk68kWaitThread.detach();
      g_app.tcm.shutdown();
      g_app.cim.shutdown();
      g_app.gunkFw.shutdown();
      g_app.diagSps.shutdown();
      g_app.extraFactory.shutdown();
      g_app.session.disconnect();
      PostQuitMessage(0);
      return 0;
    }
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

void enablePerMonitorDpiV2() {
  using PFN_SetDpiCtx = BOOL(WINAPI *)(HANDLE);
  HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
  if (hUser32) {
    auto pfn = reinterpret_cast<PFN_SetDpiCtx>(
        GetProcAddress(hUser32, "SetProcessDpiAwarenessContext"));
    if (pfn) {
      if (pfn(reinterpret_cast<HANDLE>((LONG_PTR)-4))) return;
    }
  }
  SetProcessDPIAware();
}

LRESULT CALLBACK SplashWndProc(HWND hSplash, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_PAINT) {
    PAINTSTRUCT ps = {};
    HDC hdc = BeginPaint(hSplash, &ps);
    RECT rc = {};
    GetClientRect(hSplash, &rc);
    Gdiplus::Graphics g(hdc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
    Gdiplus::SolidBrush bg(Gdiplus::Color(0xFF, 0x0D, 0x13, 0x18));
    g.FillRectangle(&bg, 0, 0, rc.right, rc.bottom);
    Gdiplus::Pen bdr(Gdiplus::Color(0xFF, 0x14, 0xB8, 0x66), 2.0f);
    g.DrawRectangle(&bdr, 1, 1, rc.right - 3, rc.bottom - 3);
    if (g_app.fontFamily) {
      Gdiplus::Font fBig(g_app.fontFamily.get(), 24.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
      Gdiplus::Font fSub(g_app.fontFamily.get(), 15.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
      Gdiplus::StringFormat fmt;
      fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
      fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
      Gdiplus::SolidBrush fg1(Gdiplus::Color(0xFF, 0xEC, 0xF2, 0xF6));
      Gdiplus::SolidBrush fg2(Gdiplus::Color(0xFF, 0x00, 0xC8, 0xFF));
      g.DrawString(L"GUNK DONGLE 9-3NG & BLS SUITE  v3.0.0", -1, &fBig,
                   Gdiplus::RectF(12.0f, 24.0f, (float)rc.right - 24.0f, 44.0f), &fmt, &fg1);
      g.DrawString(L"2003\u20132014 9440 & 9460 Platforms  \u2022  Loading Calibration Catalog...",
                   -1, &fSub, Gdiplus::RectF(12.0f, 76.0f, (float)rc.right - 24.0f, 34.0f), &fmt, &fg2);
    }
    EndPaint(hSplash, &ps);
    return 0;
  }
  return DefWindowProcW(hSplash, msg, wp, lp);
}

HWND createImmediateSplashWindow(HINSTANCE hInst, float sc) {
  WNDCLASSEXW swc = {};
  swc.cbSize        = sizeof(swc);
  swc.lpfnWndProc   = SplashWndProc;
  swc.hInstance     = hInst;
  swc.hCursor       = LoadCursorW(nullptr, IDC_WAIT);
  swc.lpszClassName = L"GunkDongleStudioSplashWnd";
  RegisterClassExW(&swc);

  const int sw = (int)(540.0f * sc);
  const int sh = (int)(138.0f * sc);
  const int sx = (GetSystemMetrics(SM_CXSCREEN) - sw) / 2;
  const int sy = (GetSystemMetrics(SM_CYSCREEN) - sh) / 2;
  HWND hSplash = CreateWindowExW(
      WS_EX_TOPMOST | WS_EX_TOOLWINDOW, swc.lpszClassName, L"Gunk Dongle 9-3NG & BLS Suite v3.0.0",
      WS_POPUP | WS_VISIBLE, sx, sy, sw, sh, nullptr, nullptr, hInst, nullptr);
  if (hSplash) {
    UpdateWindow(hSplash);
  }
  return hSplash;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nCmdShow) {
  gd_studio::theme_v246::loadPersistedStudioTheme();
  int argc = 0;
  LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  bool silentSetupFlag = false;

  if (argv && argc >= 2) {
    for (int i = 1; i < argc; ++i) {
      if (_wcsicmp(argv[i], L"/S") == 0 || _wcsicmp(argv[i], L"/silent") == 0 || _wcsicmp(argv[i], L"/quiet") == 0) {
        silentSetupFlag = true;
      }
      if (_wcsicmp(argv[i], L"--check-update-dryrun") == 0) {
        const bool simOld = (i + 1 < argc && _wcsicmp(argv[i + 1], L"--simulate-older") == 0);
        GithubReleaseUpdateInfo uInfo{};
        bool newer = false;
        const bool ok = queryGithubLatestReleaseSync(uInfo, simOld ? 2 : kStudioVerMajor,
                                                     simOld ? 4 : kStudioVerMinor,
                                                     simOld ? 0 : kStudioVerPatch, &newer);
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
          FILE *fpOut = nullptr;
          freopen_s(&fpOut, "CONOUT$", "w", stdout);
        }
        if (ok) {
          printf("[UPDATER_OK] tag=%s asset=%s setup=%d newer=%d\n",
                 updaterWideToUtf8(uInfo.tag).c_str(),
                 updaterWideToUtf8(uInfo.asset_name).c_str(),
                 uInfo.is_setup_installer ? 1 : 0,
                 newer ? 1 : 0);
        } else {
          printf("[UPDATER_ERR] Failed querying GitHub releases API\n");
        }
        LocalFree(argv);
        return ok ? 0 : 1;
      }
      if (_wcsicmp(argv[i], L"--j2534-install") == 0) {
        std::wstring comArg = (i + 1 < argc) ? argv[i + 1] : L"AUTO";
        bool ok = j2534::installElevatedNow(comArg);
        LocalFree(argv);
        return ok ? 0 : 1;
      }
      if (_wcsicmp(argv[i], L"/install") == 0 || _wcsicmp(argv[i], L"--install") == 0 ||
          _wcsicmp(argv[i], L"/install-drivers") == 0 || _wcsicmp(argv[i], L"--install-drivers") == 0) {
        std::wstring comArg = (i + 1 < argc && argv[i + 1][0] != L'/' && argv[i + 1][0] != L'-') ? argv[i + 1] : L"AUTO";
        std::wstring msg;
        bool ok = j2534::runWithUacIfNeeded(nullptr, true, comArg, msg);
        LocalFree(argv);
        return ok ? 0 : 1;
      }
      if (_wcsicmp(argv[i], L"--j2534-uninstall") == 0) {
        bool ok = j2534::uninstallElevatedNow();
        LocalFree(argv);
        return ok ? 0 : 1;
      }
      if (_wcsicmp(argv[i], L"/uninstall") == 0 || _wcsicmp(argv[i], L"--uninstall") == 0 ||
          _wcsicmp(argv[i], L"/uninstall-drivers") == 0 || _wcsicmp(argv[i], L"--uninstall-drivers") == 0) {
        std::wstring msg;
        bool ok = j2534::runWithUacIfNeeded(nullptr, false, L"AUTO", msg);
        LocalFree(argv);
        return ok ? 0 : 1;
      }
      if (_wcsicmp(argv[i], L"--hil-ble-test") == 0) {
        auto cliPrint = [](const std::string &s) {
          HANDLE hStd = GetStdHandle(STD_OUTPUT_HANDLE);
          if (hStd && hStd != INVALID_HANDLE_VALUE) {
            DWORD wr = 0;
            WriteFile(hStd, s.data(), static_cast<DWORD>(s.size()), &wr, nullptr);
          }
        };
        uint64_t targetAddr = 0ULL;
        if (i + 1 < argc && argv[i + 1][0] != L'-') {
          (void)winrt_ble::parseBleMacAddressW(argv[i + 1], targetAddr);
        }
        const auto found = winrt_ble::scanBleDongles(3000U);
        if (targetAddr == 0ULL && !found.empty()) {
          targetAddr = found.front().bluetooth_address;
        }
        DongleSession sess;
        std::wstring cErr;
        if (targetAddr == 0ULL || !sess.connectBle(targetAddr, &cErr)) {
          cliPrint("[HIL_PC_WINRT_BLE] ok=0 scanned=" + std::to_string(found.size()) +
                   " err=" + wideToUtf8(cErr.empty() ? L"no_ble_dongle" : cErr) + "\n");
          LocalFree(argv);
          return 1;
        }
        GunkHelloInfoRsp hi{};
        GunkDongTelemetryRsp tl{};
        (void)sess.pollTelemetry(&hi, &tl);
        GdBlkxHelloRsp bh{};
        const bool blkxOk = sess.queryBlkxStageHello(bh);

        std::vector<uint8_t> img(sizeof(GdBlkxJobImgHdrV2) + 3U + 16384U, 0U);
        GdBlkxJobImgHdrV2 jh{};
        jh.magic           = GD_BLKX_JOB_MAGIC_V2;
        jh.bus             = 0U;
        jh.flags           = GDJ_HF_BENCH_OVERRIDE;
        jh.tx_id           = 0x245U;
        jh.rx_id           = 0x645U;
        jh.func_id         = 0x101U;
        jh.tp_interval_ms  = 2000U;
        jh.abort_settle_ms = 80U;
        jh.min_vbat_mv     = 10700U;
        jh.script_len      = 3U;
        jh.blob_len        = 16384U;
        memcpy(img.data(), &jh, sizeof(jh));
        img[sizeof(jh)] = GDJ_OP_END;
        for (size_t k = 0; k < 16384U; ++k) img[sizeof(jh) + 3U + k] = static_cast<uint8_t>((k * 73U + 19U) & 0xFFU);
        uint32_t stgMs = 0U;
        std::string stgErr;
        const bool stgOk = sess.stageVerifyAndAbortV2(GD_BLKX_JOB_CIM_FLASH_179K, img.data(), (uint32_t)img.size(), stgMs, stgErr);

        char fwStr[24]{};
        snprintf(fwStr, sizeof(fwStr), "%u.%u.%u", hi.fw_major, hi.fw_minor, hi.fw_patch);
        const std::string macUtf8 = wideToUtf8(winrt_ble::formatBleMacAddressW(targetAddr));
        const int rssiDbm = (int)sess.liveBleRssiDbm();
        const unsigned pdu = (unsigned)sess.negotiatedBleMaxPdu();
        sess.disconnect();

        const bool allOk = blkxOk && stgOk && (strcmp(fwStr, "3.0.0") == 0);
        char outLine[384]{};
        snprintf(outLine, sizeof(outLine),
                 "[HIL_PC_WINRT_BLE] ok=%d fw=%s addr=%s rssi=%d max_pdu=%u stage_max=%lu stage16k_ok=%d stage_ms=%u err=%s\n",
                 allOk ? 1 : 0, fwStr, macUtf8.c_str(), rssiDbm, pdu,
                 (unsigned long)bh.stage_max_bytes, stgOk ? 1 : 0, (unsigned)stgMs,
                 stgErr.empty() ? "none" : stgErr.c_str());
        cliPrint(outLine);
        LocalFree(argv);
        return allOk ? 0 : 1;
      }
      if (_wcsicmp(argv[i], L"--build-gpack") == 0 && (i + 2 < argc)) {
        auto cliPrint = [](const std::string &s) {
          HANDLE hStd = GetStdHandle(STD_OUTPUT_HANDLE);
          if (hStd && hStd != INVALID_HANDLE_VALUE) {
            DWORD wr = 0;
            WriteFile(hStd, s.data(), (DWORD)s.size(), &wr, nullptr);
          }
        };
        std::vector<uint8_t> gpack;
        std::string sum, err;
        const bool ok = gunk_gpack::compileGpackFromLocalTisDirectory(
            wideToUtf8(argv[i + 1]), gpack, &sum, &err);
        if (ok) {
          FILE *fp = _wfopen(argv[i + 2], L"wb");
          if (!fp || std::fwrite(gpack.data(), 1U, gpack.size(), fp) != gpack.size()) {
            if (fp) std::fclose(fp);
            cliPrint("[GPACK_ERR] Failed writing output file\n");
            LocalFree(argv);
            return 1;
          }
          std::fclose(fp);
          cliPrint("[GPACK_OK] " + sum + "\n");
        } else {
          cliPrint("[GPACK_ERR] " + err + "\n");
        }
        LocalFree(argv);
        return ok ? 0 : 1;
      }
      if (_wcsicmp(argv[i], L"--ota-dongle") == 0 && (i + 2 < argc)) {
        auto cliPrint = [](const std::string &s) {
          HANDLE hStd = GetStdHandle(STD_OUTPUT_HANDLE);
          if (hStd && hStd != INVALID_HANDLE_VALUE) {
            DWORD wr = 0;
            WriteFile(hStd, s.data(), (DWORD)s.size(), &wr, nullptr);
          }
        };
        uint8_t cFlags = 0U;
        for (int k = 1; k < argc; ++k) {
          if (_wcsicmp(argv[k], L"--dry-run") == 0)   cFlags |= GD_OTA_COMMIT_FLG_DRY_RUN;
          if (_wcsicmp(argv[k], L"--no-reboot") == 0) cFlags |= GD_OTA_COMMIT_FLG_NO_REBOOT;
        }
        std::vector<uint8_t> fw;
        FILE *fp = _wfopen(argv[i + 2], L"rb");
        if (fp) {
          std::fseek(fp, 0, SEEK_END);
          const long sz = std::ftell(fp);
          std::fseek(fp, 0, SEEK_SET);
          if (sz > 0) {
            fw.resize((size_t)sz);
            if (std::fread(fw.data(), 1U, (size_t)sz, fp) != (size_t)sz) fw.clear();
          }
          std::fclose(fp);
        }
        DongleSession sess;
        std::wstring cErr;
        if (!sess.connect(argv[i + 1], &cErr)) {
          cliPrint("[OTA_DONGLE_ERR] connect failed: " + wideToUtf8(cErr) + "\n");
          LocalFree(argv);
          return 1;
        }
        gunk_vtis::HostFwOtaStats stats{};
        const double t0 = qpcNowMs();
        const bool ok = sess.executeDongleDualOtaUpdate(fw.data(), (uint32_t)fw.size(), cFlags, nullptr, stats);
        const uint32_t dtMs = (uint32_t)(qpcNowMs() - t0);
        sess.disconnect();
        if (ok) {
          char buf[192];
          std::snprintf(buf, sizeof(buf),
                        "[OTA_DONGLE_OK] prevSlot=%u targetSlot=%u bytes=%lu chunks=%lu elapsed_ms=%lu\n",
                        (unsigned)stats.prev_slot, (unsigned)stats.target_slot,
                        (unsigned long)stats.bytes_staged, (unsigned long)stats.chunks_sent,
                        (unsigned long)dtMs);
          cliPrint(buf);
        } else {
          cliPrint("[OTA_DONGLE_ERR] " + stats.error + "\n");
        }
        LocalFree(argv);
        return ok ? 0 : 1;
      }
      if ((_wcsicmp(argv[i], L"--ota-handheld-usb") == 0 ||
           _wcsicmp(argv[i], L"--ota-handheld-wifi") == 0 ||
           _wcsicmp(argv[i], L"--push-gpack-usb") == 0 ||
           _wcsicmp(argv[i], L"--push-gpack-wifi") == 0 ||
           _wcsicmp(argv[i], L"--push-c6fw-usb") == 0) && (i + 2 < argc)) {
        auto cliPrint = [](const std::string &s) {
          HANDLE hStd = GetStdHandle(STD_OUTPUT_HANDLE);
          if (hStd && hStd != INVALID_HANDLE_VALUE) {
            DWORD wr = 0;
            WriteFile(hStd, s.data(), (DWORD)s.size(), &wr, nullptr);
          }
        };
        const bool useWifi = (_wcsicmp(argv[i], L"--ota-handheld-wifi") == 0 ||
                              _wcsicmp(argv[i], L"--push-gpack-wifi") == 0);
        const char *kind   = (_wcsicmp(argv[i], L"--push-gpack-usb") == 0 ||
                              _wcsicmp(argv[i], L"--push-gpack-wifi") == 0)
                               ? "gpack"
                               : ((_wcsicmp(argv[i], L"--push-c6fw-usb") == 0) ? "c6fw" : "fw");
        bool dryRun = false, noReboot = false;
        for (int k = 1; k < argc; ++k) {
          if (_wcsicmp(argv[k], L"--dry-run") == 0)   dryRun = true;
          if (_wcsicmp(argv[k], L"--no-reboot") == 0) noReboot = true;
        }
        std::vector<uint8_t> data;
        FILE *fp = _wfopen(argv[i + 2], L"rb");
        if (fp) {
          std::fseek(fp, 0, SEEK_END);
          const long sz = std::ftell(fp);
          std::fseek(fp, 0, SEEK_SET);
          if (sz > 0) {
            data.resize((size_t)sz);
            if (std::fread(data.data(), 1U, (size_t)sz, fp) != (size_t)sz) data.clear();
          }
          std::fclose(fp);
        }
        std::wstring msgW;
        const bool ok = useWifi
            ? p4_remote::pushPayloadToHandheldWifiHttp(argv[i + 1], kind, data.data(), (uint32_t)data.size(), noReboot, dryRun, nullptr, msgW)
            : p4_remote::pushPayloadToHandheldUsb(argv[i + 1], kind, data.data(), (uint32_t)data.size(), noReboot, dryRun, nullptr, msgW);
        cliPrint((ok ? "[P4_PUSH_OK] " : "[P4_PUSH_ERR] ") + wideToUtf8(msgW) + "\n");
        LocalFree(argv);
        return ok ? 0 : 1;
      }
      if (_wcsicmp(argv[i], L"--selftest") == 0) {
        std::wstring comArg = (i + 1 < argc) ? argv[i + 1] : L"AUTO";
        int rc = selftest_v24::runCoexistenceAndAntiBrickAudit(true, comArg);
        LocalFree(argv);
        return rc;
      }
      if (_wcsicmp(argv[i], L"--hil-stage-test") == 0 && (i + 1 < argc)) {
        std::wstring comArg = argv[i + 1];
        DongleSession sess;
        std::wstring cErr;
        auto pOut = [](const std::string &s) {
          HANDLE hStd = GetStdHandle(STD_OUTPUT_HANDLE);
          if (hStd && hStd != INVALID_HANDLE_VALUE) {
            DWORD wr = 0;
            WriteFile(hStd, s.data(), (DWORD)s.size(), &wr, nullptr);
          }
        };
        if (!sess.connect(comArg, &cErr)) {
          pOut("[HIL_PC_STAGE] ok=0 err=" + wideToUtf8(cErr) + "\n");
          LocalFree(argv);
          return 1;
        }
        GunkHelloInfoRsp hi{};
        GunkDongTelemetryRsp tl{};
        (void)sess.pollTelemetry(&hi, &tl);
        char fwStr[24]{};
        snprintf(fwStr, sizeof(fwStr), "%u.%u.%u", hi.fw_major, hi.fw_minor, hi.fw_patch);

        auto buildSyntheticGdj2 = [](uint8_t bus, uint16_t txId, uint32_t blobBytes, uint32_t seed) {
          std::vector<uint8_t> img;
          const uint32_t scriptLen = 3U;
          const uint32_t totalLen  = (uint32_t)sizeof(GdBlkxJobImgHdrV2) + scriptLen + blobBytes;
          img.resize(totalLen, 0U);
          GdBlkxJobImgHdrV2 h{};
          h.magic           = GD_BLKX_JOB_MAGIC_V2;
          h.bus             = bus;
          h.flags           = GDJ_HF_BENCH_OVERRIDE;
          h.pad_byte        = 0x00U;
          h.rsv             = 0U;
          h.tx_id           = txId;
          h.rx_id           = (uint16_t)(txId + 0x400U);
          h.func_id         = 0x101U;
          h.tp_interval_ms  = 2000U;
          h.abort_settle_ms = 80U;
          h.min_vbat_mv     = 10700U;
          h.script_len      = scriptLen;
          h.blob_len        = blobBytes;
          memcpy(img.data(), &h, sizeof(h));
          uint8_t *sc = img.data() + sizeof(GdBlkxJobImgHdrV2);
          sc[0] = GDJ_OP_END; sc[1] = 0U; sc[2] = 0U;
          uint8_t *bl = sc + scriptLen;
          uint32_t x = seed;
          for (uint32_t k = 0U; k < blobBytes; ++k) {
            x ^= (x << 13U); x ^= (x >> 17U); x ^= (x << 5U);
            bl[k] = (uint8_t)(x & 0xFFU);
          }
          return img;
        };

        const auto cimImg = buildSyntheticGdj2(0U, 0x245U, 185344UL, 0x9EDE969FUL);
        const auto accImg = buildSyntheticGdj2(1U, 0x245U, 250880UL, 0x2127B1B6UL);
        uint32_t cimMs = 0U, accMs = 0U;
        std::string e1, e2;
        const bool ok1 = sess.stageVerifyAndAbortV2(GD_BLKX_JOB_CIM_FLASH_179K, cimImg.data(), (uint32_t)cimImg.size(), cimMs, e1);
        const bool ok2 = sess.stageVerifyAndAbortV2(GD_BLKX_JOB_IBUS_GBF_FLASH, accImg.data(), (uint32_t)accImg.size(), accMs, e2);
        sess.disconnect();

        char outLine[320]{};
        snprintf(outLine, sizeof(outLine),
                 "[HIL_PC_STAGE] ok=%d fw=%s cim181k_ok=%d cim_bytes=%u cim_ms=%u acc245k_ok=%d acc_bytes=%u acc_ms=%u err=%s\n",
                 (ok1 && ok2 && strcmp(fwStr, "3.0.0") == 0) ? 1 : 0,
                 fwStr,
                 ok1 ? 1 : 0, (unsigned)cimImg.size(), (unsigned)cimMs,
                 ok2 ? 1 : 0, (unsigned)accImg.size(), (unsigned)accMs,
                 (!e1.empty() ? e1.c_str() : (!e2.empty() ? e2.c_str() : "none")));
        pOut(outLine);
        LocalFree(argv);
        return (ok1 && ok2 && strcmp(fwStr, "3.0.0") == 0) ? 0 : 1;
      }
      if (_wcsicmp(argv[i], L"--provision-p4-from-vault") == 0) {
        std::wstring comArg = (i + 1 < argc && argv[i + 1][0] != L'-') ? argv[++i] : L"";
        if (comArg == L"AUTO") comArg.clear();
        bool forceSec = false;
        for (int k = 1; k < argc; ++k) {
          if (_wcsicmp(argv[k], L"--force-sec") == 0) forceSec = true;
        }
        std::wstring vBanner;
        (void)workspace_prep::runSmartFirstLaunchVaultFlow(nullptr, 1.0f, false, false, &vBanner, nullptr);
        const auto pr = workspace_prep::autoProvisionConnectedHandheldFromVault(comArg, true, nullptr, forceSec);
        HANDLE hStd = GetStdHandle(STD_OUTPUT_HANDLE);
        if (hStd && hStd != INVALID_HANDLE_VALUE) {
          char line[512];
          snprintf(line, sizeof(line),
                   "[P4_VAULT_PROV] detected=%d port=%s sec_verified=%d sec_pushed=%d gpack_verified=%d gpack_pushed=%d "
                   "k0365=%04X k034f=%04X kff00=%04X k0342=%04X k0339=%04X summary=%s\n",
                   pr.handheld_detected ? 1 : 0,
                   wideToUtf8(pr.com_port).c_str(),
                   pr.sec_nvs_verified ? 1 : 0,
                   pr.sec_nvs_pushed ? 1 : 0,
                   pr.gpack_verified ? 1 : 0,
                   pr.gpack_pushed ? 1 : 0,
                   (unsigned)pr.key_0365_1234,
                   (unsigned)pr.key_034f_1234,
                   (unsigned)pr.key_ff00_1234,
                   (unsigned)pr.key_0342_1234,
                   (unsigned)pr.key_0339_1234,
                   wideToUtf8(pr.summary).c_str());
          DWORD wr = 0;
          WriteFile(hStd, line, (DWORD)strlen(line), &wr, nullptr);
        }
        LocalFree(argv);
        return (pr.handheld_detected && pr.sec_nvs_verified && pr.gpack_verified && pr.key_0365_1234 == 0xDB24U) ? 0 : 1;
      }
      if (_wcsicmp(argv[i], L"--quicksync-2006") == 0) {
        std::wstring comArg = (i + 1 < argc) ? argv[i + 1] : L"AUTO";
        gd_studio::local_vault_ui::LocalVaultUiController cliVault;
        int rc = cliVault.runCliQuickSync2006(comArg);
        LocalFree(argv);
        return rc;
      }
      if (_wcsicmp(argv[i], L"--extract-globaltis") == 0) {
        globaltis_import::CatalogSummary cat{};
        std::wstring msg;
        const bool ok = globaltis_import::extractAllSaab1998To2011FromGlobalTis(L"", nullptr, cat, msg);
        HANDLE hStd = GetStdHandle(STD_OUTPUT_HANDLE);
        if (hStd && hStd != INVALID_HANDLE_VALUE) {
          std::string out = (ok ? "[OK] " : "[ERR] ") + wideToUtf8(msg) + "\n";
          DWORD wr = 0;
          WriteFile(hStd, out.data(), (DWORD)out.size(), &wr, nullptr);
        }
        LocalFree(argv);
        return ok ? 0 : 1;
      }
      if (_wcsicmp(argv[i], L"--flash-bin") == 0 && (i + 2 < argc)) {
        std::wstring comArg = argv[i + 1];
        std::wstring binArg = argv[i + 2];
        std::wstring msg;
        HANDLE hStd = GetStdHandle(STD_OUTPUT_HANDLE);
        auto pOut = [&](const std::string &s) {
          if (hStd && hStd != INVALID_HANDLE_VALUE) {
            DWORD wr = 0;
            WriteFile(hStd, s.data(), (DWORD)s.size(), &wr, nullptr);
          }
        };
        bool ok = c6_flasher::flashEsp32C6Bin(
            comArg, binArg,
            [&](int pct, const std::wstring &st) {
              char buf[256];
              snprintf(buf, sizeof(buf), "[%3d%%] %s\n", pct, wideToUtf8(st).c_str());
              pOut(buf);
            },
            msg);
        pOut((ok ? "[OK] " : "[FAIL] ") + wideToUtf8(msg) + "\n");
        LocalFree(argv);
        return ok ? 0 : 1;
      }
      if (_wcsicmp(argv[i], L"--screenshot") == 0 && (i + 1 < argc)) {
        g_app.screenshotPath = argv[++i];
      } else if (_wcsicmp(argv[i], L"--page") == 0 && (i + 1 < argc)) {
        int pg = _wtoi(argv[++i]);
        g_app.activePage = std::clamp(pg - 1, 0, PAGE_COUNT - 1);
      } else if (_wcsicmp(argv[i], L"--expand-led") == 0) {
        g_app.p1LedExpanded = true;
      } else if (_wcsicmp(argv[i], L"--expand-proto") == 0) {
        g_app.p1LedExpanded = true;
        g_app.protoExpanded = true;
      } else if (_wcsicmp(argv[i], L"--scroll") == 0 && (i + 1 < argc)) {
        g_app.initScrollLogical = (float)_wtof(argv[++i]);
      } else if (_wcsicmp(argv[i], L"--load-cal") == 0 && (i + 1 < argc)) {
        g_app.initCalPath = argv[++i];
      } else if (_wcsicmp(argv[i], L"--tcm-view") == 0 && (i + 1 < argc)) {
        const wchar_t *v = argv[++i];
        if (_wcsicmp(v, L"heatmap") == 0) g_app.initTcmView = 1;
        else if (_wcsicmp(v, L"2d") == 0) g_app.initTcmView = 2;
        else g_app.initTcmView = 0;
      } else if (_wcsicmp(argv[i], L"--tcm-preset") == 0 && (i + 1 < argc)) {
        const wchar_t *p = argv[++i];
        if (_wcsicmp(p, L"oem") == 0) g_app.initTcmPreset = 1;
        else if (_wcsicmp(p, L"sport1") == 0) g_app.initTcmPreset = 2;
        else g_app.initTcmPreset = 0;
      } else if (_wcsicmp(argv[i], L"--run-cable") == 0) {
        g_app.autoCableForShot = true;
      } else if (_wcsicmp(argv[i], L"--run-j2534") == 0) {
        g_app.autoJ2534ForShot = true;
      }
    }
  }
  if (argv) LocalFree(argv);

#ifdef GUNKDONGLE_SETUP_BUILD
  {
    enablePerMonitorDpiV2();
    std::wstring msg;
    bool ok = j2534::runWithUacIfNeeded(nullptr, true, L"AUTO", msg);
    if (!silentSetupFlag) {
      if (ok) {
        int ans = ownerdraw_ui::showThemedModalDialog(
            nullptr,
            L"Gunk Dongle 9-3NG & BLS Suite v3.0.0 Setup",
            L"Gunk Dongle 9-3NG & BLS Suite v3.0.0 installed successfully!\n\n"
            L"\u2022 App: C:\\Program Files (x86)\\Sanderson Tech\\Gunk Dongle Studio\\GunkDongleStudio.exe\n"
            L"\u2022 Drivers: C:\\ProgramData\\GunkDongle\\ (GunkDongleJ2534.dll + GunkDongleDPDU.dll)\n"
            L"\u2022 Shortcuts: Start Menu & Desktop\n\n"
            L"Launch Gunk Dongle 9-3NG & BLS Suite v3.0.0 now?",
            {
              {IDYES, L"LAUNCH SUITE NOW", ownerdraw_ui::OBTN_EMERALD},
              {IDNO,  L"CLOSE",            ownerdraw_ui::OBTN_NEUTRAL},
            });
        if (ans == IDYES) {
          ShellExecuteW(nullptr, L"open", j2534::kAppExePathW, nullptr, j2534::kAppInstallDirW, SW_SHOWNORMAL);
        }
      } else {
        (void)ownerdraw_ui::showThemedModalDialog(
            nullptr,
            L"Gunk Dongle 9-3NG & BLS Suite v3.0.0 Setup",
            msg,
            {{IDOK, L"OK", ownerdraw_ui::OBTN_DANGER}});
      }
    }
    return ok ? 0 : 1;
  }
#else
  (void)silentSetupFlag;
#endif

  // Single-Instance Guard: wake/focus existing window (including from minimized/tray) and exit 0 without touching COM ports!
  g_wmActivateInstance = RegisterWindowMessageW(kActivateMsgNameW);
  HANDLE hSingleInstanceMutex = nullptr;
  if (g_app.screenshotPath.empty()) {
    hSingleInstanceMutex = CreateMutexW(nullptr, TRUE, kSingleInstanceMutexW);
    if (hSingleInstanceMutex != nullptr && GetLastError() == ERROR_ALREADY_EXISTS) {
      HWND hExisting = FindWindowW(L"GunkDongleStudioV2Wnd", nullptr);
      if (hExisting != nullptr) {
        DWORD pid = 0;
        GetWindowThreadProcessId(hExisting, &pid);
        if (pid != 0) AllowSetForegroundWindow(pid);
        DWORD_PTR res = 0;
        SendMessageTimeoutW(hExisting, g_wmActivateInstance, 0, 0, SMTO_ABORTIFHUNG, 750, &res);
      } else if (g_wmActivateInstance != 0) {
        PostMessageW(HWND_BROADCAST, g_wmActivateInstance, 0, 0);
      }
      CloseHandle(hSingleInstanceMutex);
      return 0;
    }
  }

  enablePerMonitorDpiV2();

  Gdiplus::GdiplusStartupInput gdiplusInput;
  ULONG_PTR gdiplusToken = 0;
  Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusInput, nullptr);

  loadSystemIcm2Font();
  for (int i = 0; i < 16; ++i) {
    g_app.customColors[i] = rgb24ToColorRef((i < 8) ? g_app.ledDraft.proto_rgb[i] : 0x0E7A3AUL);
  }

  g_app.hAppIconBig   = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(IDI_STUDIO_ICON), IMAGE_ICON,
                                                      GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0));
  g_app.hAppIconSmall = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(IDI_STUDIO_ICON), IMAGE_ICON,
                                                      GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));

  WNDCLASSEXW wc = {};
  wc.cbSize        = sizeof(wc);
  wc.style         = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc   = StudioWndProc;
  wc.hInstance     = hInst;
  wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
  wc.hIcon         = g_app.hAppIconBig ? g_app.hAppIconBig : LoadIconW(nullptr, IDI_APPLICATION);
  wc.hIconSm       = g_app.hAppIconSmall ? g_app.hAppIconSmall : LoadIconW(nullptr, IDI_APPLICATION);
  wc.hbrBackground = nullptr;
  wc.lpszClassName = L"GunkDongleStudioV2Wnd";
  RegisterClassExW(&wc);

  const UINT sysDpi = queryWindowDpi(nullptr);
  const float sc    = (float)sysDpi / 96.0f;

  // Immediate <200 ms Splash Window while background std::thread loads 1,712 SPS .zip packages
  HWND hSplash = nullptr;
  if (g_app.screenshotPath.empty()) {
    hSplash = createImmediateSplashWindow(hInst, sc);
  }

  RECT wr = {0, 0, (LONG)(1380.0f * sc), (LONG)(960.0f * sc)};
  AdjustWindowRectEx(&wr, WS_OVERLAPPEDWINDOW, FALSE, 0);
  int initW = wr.right - wr.left;
  int initH = wr.bottom - wr.top;
  RECT workArea = {};
  if (g_app.screenshotPath.empty() && SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0)) {
    initW = std::min<int>(initW, (int)(workArea.right - workArea.left));
    initH = std::min<int>(initH, (int)(workArea.bottom - workArea.top));
  }

  const std::wstring wndTitle = std::wstring(SUITE_EDITION_WINDOW_TITLE_W) + L" v3.0.0  \u2014  Sanderson Tech LLC";
  HWND hwnd = CreateWindowExW(
      0, wc.lpszClassName,
      wndTitle.c_str(),
      WS_OVERLAPPEDWINDOW,
      CW_USEDEFAULT, CW_USEDEFAULT, initW, initH,
      nullptr, nullptr, hInst, nullptr);

  ShowWindow(hwnd, g_app.screenshotPath.empty() ? nCmdShow : SW_SHOWNOACTIVATE);
  UpdateWindow(hwnd);
  if (hSplash) {
    DestroyWindow(hSplash);
    hSplash = nullptr;
  }

  MSG m;
  while (GetMessageW(&m, nullptr, 0, 0) > 0) {
    TranslateMessage(&m);
    DispatchMessageW(&m);
  }

  if (g_app.hAppIconBig)   DestroyIcon(g_app.hAppIconBig);
  if (g_app.hAppIconSmall) DestroyIcon(g_app.hAppIconSmall);
  g_app.fontFamily.reset();
  Gdiplus::GdiplusShutdown(gdiplusToken);
  if (hSingleInstanceMutex) CloseHandle(hSingleInstanceMutex);
  return (int)m.wParam;
}
