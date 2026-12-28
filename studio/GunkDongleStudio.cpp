/*
 * ============================================================================
 *  GunkDongleStudio(TM) v2.1.0 - Standalone Three-Page Windows Companion App
 *  Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 *  SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 * ============================================================================
 *  - Native static C++17 Win32 + GDI+ (Per-Monitor High-DPI V2, dark DWM bar,
 *    multi-size .ico, single-instance wake-up, WM_DEVICECHANGE hotplug, tray)
 *  - Dual Automatic COM Port Yielding:
 *      1. Cooperative J2534 Preemption via Local\GunkDongleYieldComPort (<25ms)
 *      2. Smart Auto-Yield When Unfocused / Minimized ([x] Auto-Yield COM)
 *  - Page 1: Dongle LEDs, Standalone BLE (ELM327-Only Warning), 200-Frame Cable Test
 *  - Page 2: Saab 9-3 (2003–2006) Vehicle Features [IN DEBUGGING / EXPERIMENTAL]
 *  - Page 3: Commercial Windows App + J2534 + Native Tech2Win D-PDU (GunkDongleDPDU.dll)
 *            Installer, Saab Pin 7/8 Routing, GPIO0 220k/15k VBAT Presets & C6 Updater
 * ============================================================================
 */
#include "studio_backend.h"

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

namespace {

// Saab ICM2 Dark Matte Theme Palette (ARGB)
static constexpr Gdiplus::ARGB COL_BG_MAIN        = 0xFF101418;
static constexpr Gdiplus::ARGB COL_BG_HEADER      = 0xFF141A20;
static constexpr Gdiplus::ARGB COL_BG_CARD        = 0xFF182026;
static constexpr Gdiplus::ARGB COL_BG_ROW_ALT     = 0xFF141B21;
static constexpr Gdiplus::ARGB COL_BG_CTRL        = 0xFF11171C;
static constexpr Gdiplus::ARGB COL_BG_CTRL_HOVER  = 0xFF1F2B34;
static constexpr Gdiplus::ARGB COL_BORDER_CARD    = 0xFF283640;
static constexpr Gdiplus::ARGB COL_BORDER_SUBTLE  = 0xFF202B33;

static constexpr Gdiplus::ARGB COL_TEXT_PRIMARY   = 0xFFECF2F6;
static constexpr Gdiplus::ARGB COL_TEXT_SECONDARY = 0xFF9EB0BC;
static constexpr Gdiplus::ARGB COL_TEXT_MUTED     = 0xFF687A88;

static constexpr Gdiplus::ARGB COL_EMERALD        = 0xFF14B866;
static constexpr Gdiplus::ARGB COL_EMERALD_DARK   = 0xFF0E7A3A;
static constexpr Gdiplus::ARGB COL_EMERALD_BG     = 0xFF112920;
static constexpr Gdiplus::ARGB COL_TEAL           = 0xFF14B8A6;
static constexpr Gdiplus::ARGB COL_CYAN           = 0xFF00C8FF;
static constexpr Gdiplus::ARGB COL_AMBER          = 0xFFF59E0B;
static constexpr Gdiplus::ARGB COL_AMBER_BG       = 0xFF2C2110;
static constexpr Gdiplus::ARGB COL_DANGER         = 0xFFEF4444;
static constexpr Gdiplus::ARGB COL_DANGER_BG      = 0xFF2E1518;

static constexpr UINT WM_APP_CABLE_PROGRESS  = WM_APP + 11;
static constexpr UINT WM_APP_CABLE_FINISHED  = WM_APP + 12;
static constexpr UINT WM_APP_FLASH_PROGRESS  = WM_APP + 13;
static constexpr UINT WM_APP_FLASH_FINISHED  = WM_APP + 14;
static constexpr UINT WM_APP_YIELDED_J2534   = WM_APP + 15;
static constexpr UINT WM_APP_J2534_FINISHED  = WM_APP + 16;
static constexpr UINT WM_APP_TRAY_ICON       = WM_APP + 17;

static constexpr const wchar_t *kSingleInstanceMutexW = L"Local\\SandersonTech_GunkDongleStudio_SingleInstance";
static constexpr const wchar_t *kActivateMsgNameW     = L"WM_GUNKDONGLESTUDIO_ACTIVATE";
static UINT g_wmActivateInstance = 0;

static constexpr UINT_PTR TIMER_TELEM_POLL   = 1;
static constexpr UINT_PTR TIMER_SCREENSHOT   = 2;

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

static const wchar_t *kAirflowNames[7] = {
  L"KEEP", L"AUTO", L"DEFROST", L"PANEL", L"FLOOR", L"PANEL+FLOOR", L"DEF+FLOOR"
};

struct StudioState {
  HWND                      hwnd           = nullptr;
  UINT                      dpi            = 96;
  float                     scale          = 1.0f;

  // Windows System Font (Bahnschrift -> Consolas -> Segoe UI fallback; zero raw .ttf redistribution)
  std::unique_ptr<Gdiplus::FontFamily> fontFamily;
  std::wstring              loadedFontName = L"Bahnschrift";

  // 3-Page Navigation & Scroll State
  int                       activePage     = 0;   // 0=LEDs & Tools, 1=Vehicle Features, 2=Drivers & Firmware
  float                     scrollY        = 0.0f;
  float                     maxScrollY     = 0.0f;
  float                     headerHeightPx = 190.0f;
  bool                      protoExpanded  = false;
  bool                      showTempF      = true;

  // Dual Automatic COM Port Yield & Minimize-to-Tray State
  bool                      autoYieldOnUnfocus = true; // ON by default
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

  // Page 3: Commercial Installer, Native Tech2Win D-PDU, Saab K-Line, GPIO0 VBAT & Firmware State
  J2534Status               j2534Status{};
  GunkDpduConfig            dpduDraft{};
  GdVbatCalConfig           vbatCalDraft{15667UL, 0U, 0U, 0U, 0U, 0U};
  int                       vbatPresetIdx  = 0;
  bool                      j2534Testing   = false;
  J2534ProbeResult          j2534Res{};
  bool                      flashRunning   = false;
  int                       flashPct       = 0;
  std::wstring              flashStatus    = L"Ready — accepts .app.bin (0x10000) or .merged.bin (0x0).";

  // Footer Status Banner
  std::wstring              statusMsg      = L"Ready. Select a Gunk Dongle USB-C port or plug in an ESP32-C6.";
  Gdiplus::ARGB             statusColor    = COL_TEXT_SECONDARY;

  // Optional automated screenshot target (--screenshot <path.png> [--page 1|2|3])
  std::wstring              screenshotPath;
  float                     initScrollLogical  = 0.0f;
  bool                      autoCableForShot   = false;
  bool                      autoJ2534ForShot   = false;
} g_app;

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
  const bool hovered = enabled && (id != 0) && (g_app.hoverId == id);
  Gdiplus::ARGB fill = enabled ? bgCol : 0xFF14191D;
  if (hovered) {
    BYTE a  = (BYTE)((fill >> 24) & 0xFF);
    BYTE r  = (BYTE)std::min(255, (int)((fill >> 16) & 0xFF) + 18);
    BYTE gr = (BYTE)std::min(255, (int)((fill >> 8) & 0xFF) + 22);
    BYTE b  = (BYTE)std::min(255, (int)(fill & 0xFF) + 24);
    fill = ((Gdiplus::ARGB)a << 24) | ((Gdiplus::ARGB)r << 16) | ((Gdiplus::ARGB)gr << 8) | b;
  }
  fillRoundRect(g, rc, S(7.0f), fill, enabled ? borderCol : COL_BORDER_SUBTLE, S(1.2f));
  drawText(g, label, font, rc, enabled ? textCol : COL_TEXT_MUTED,
           Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
  return hovered;
}

void drawPillToggle(Gdiplus::Graphics &g, Gdiplus::Font *font, const Gdiplus::RectF &rc,
                    bool isOn, bool enabled, std::function<void(bool)> onToggle) {
  const float halfW = rc.Width * 0.5f;
  Gdiplus::RectF rcOff(rc.X, rc.Y, halfW, rc.Height);
  Gdiplus::RectF rcOn(rc.X + halfW, rc.Y, halfW, rc.Height);

  fillRoundRect(g, rc, S(8.0f), COL_BG_CTRL, COL_BORDER_CARD, S(1.2f));

  if (!isOn) {
    Gdiplus::RectF inner(rcOff.X + S(2), rcOff.Y + S(2), rcOff.Width - S(4), rcOff.Height - S(4));
    fillRoundRect(g, inner, S(6.0f), 0xFF28343E, 0xFF3C4D5B, S(1.0f));
  } else {
    Gdiplus::RectF inner(rcOn.X + S(2), rcOn.Y + S(2), rcOn.Width - S(4), rcOn.Height - S(4));
    fillRoundRect(g, inner, S(6.0f), COL_EMERALD_DARK, COL_EMERALD, S(1.2f));
  }

  drawText(g, L"OFF", font, rcOff, !isOn ? COL_TEXT_PRIMARY : COL_TEXT_MUTED,
           Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
  drawText(g, L"ON", font, rcOn, isOn ? COL_TEXT_PRIMARY : COL_TEXT_MUTED,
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

  drawButton(g, font, rcMinus, L"−", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, false, enabled, std::move(onDec));
  fillRoundRect(g, rcVal, S(7.0f), COL_BG_CTRL, COL_BORDER_SUBTLE, S(1.0f));
  drawText(g, valText, font, rcVal, enabled ? COL_TEXT_PRIMARY : COL_TEXT_MUTED,
           Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
  drawButton(g, font, rcPlus, L"+", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, false, enabled, std::move(onInc));
}

std::wstring formatAccTempSetpoint(uint8_t code, bool showF) {
  if (code == 0U)  return L"KEEP CURRENT";
  if (code == 1U)  return L"LO (MAX COOL)";
  if (code >= 55U) return L"HI (MAX HEAT)";
  uint8_t hc = std::clamp<uint8_t>(code, 30U, 54U);
  const double degC = (double)hc * 0.5;
  const int degF    = (int)std::lround(degC * 9.0 / 5.0 + 32.0);
  wchar_t buf[64];
  if (showF) swprintf(buf, 64, L"%d °F  (%.1f °C)", degF, degC);
  else       swprintf(buf, 64, L"%.1f °C  (%d °F)", degC, degF);
  return buf;
}

uint8_t stepAccTempCode(uint8_t cur, int delta) {
  std::vector<uint8_t> seq = {0U, 1U};
  for (uint8_t c = 30U; c <= 54U; ++c) seq.push_back(c);
  seq.push_back(55U);
  int idx = 0;
  for (size_t i = 0; i < seq.size(); ++i) {
    if (seq[i] == cur) { idx = (int)i; break; }
  }
  idx = std::clamp(idx + delta, 0, (int)seq.size() - 1);
  return seq[(size_t)idx];
}

std::wstring formatAccFan(uint8_t code) {
  if (code == 0U) return L"KEEP";
  if (code == 1U) return L"AUTO";
  int pct = ((int)std::clamp<uint8_t>(code, 2U, 11U) - 1) * 10;
  wchar_t buf[32];
  swprintf(buf, 32, L"%d%% MANUAL", pct);
  return buf;
}

// ============================================================================
// Actions, Cooperative J2534 Preemption & Auto-Yield Synchronization
// ============================================================================
void refreshPortsList(bool autoSelect303a = true) {
  std::wstring prevPort = (g_app.selectedPortIdx >= 0 && g_app.selectedPortIdx < (int)g_app.ports.size())
                              ? g_app.ports[(size_t)g_app.selectedPortIdx].port
                              : L"";
  g_app.ports = enumerateComPorts();
  g_app.selectedPortIdx = -1;

  if (!prevPort.empty()) {
    for (size_t i = 0; i < g_app.ports.size(); ++i) {
      if (_wcsicmp(g_app.ports[i].port.c_str(), prevPort.c_str()) == 0) {
        g_app.selectedPortIdx = (int)i;
        break;
      }
    }
  }
  if (g_app.selectedPortIdx < 0 && autoSelect303a && !g_app.ports.empty()) {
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
  {L"100k/22k [5.55x Legacy]",            100UL, 22UL,  5545UL},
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
  g_app.hexEditBuf = formatHexRgb(g_app.ledDraft.idle_rgb);
  syncVbatUiFromCal();
}

void connectSelectedPort(bool silentAutoResume = false) {
  if (g_app.busyWorker.load()) return;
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
    std::wstring devName = utf8ToWide(g_app.bleDraft.ble_name, sizeof(g_app.bleDraft.ble_name));
    if (devName.empty()) devName = L"Gunk Dongle";
    wchar_t msg[192];
    swprintf(msg, 192, L"Connected to %ls (FW v%u.%u.%u) on %ls — USB-First Priority active (BLE auto-muted).",
             devName.c_str(), g_app.hello.fw_major, g_app.hello.fw_minor, g_app.hello.fw_patch, port.c_str());
    setStatus(msg, COL_EMERALD);
  } else {
    g_app.isConnected = false;
    if (portBusy) {
      g_app.yieldState        = YIELD_PORT_BUSY_OTHER;
      g_app.lastAutoYieldPort = port;
      setStatus(port + L" IN USE BY ANOTHER APP — Studio will stay out of the way until port is free.", COL_AMBER);
    } else if (!silentAutoResume) {
      g_app.yieldState = YIELD_NONE;
      setStatus(err, COL_DANGER);
    }
  }
}

void disconnectPort() {
  if (g_app.busyWorker.load()) return;
  g_app.session.disconnect();
  g_app.isConnected = false;
  g_app.yieldState  = YIELD_NONE;
  g_app.lastAutoYieldPort.clear();
  setStatus(L"Disconnected USB-C session (COM port free for other tools; BLE re-arms when idle).", COL_TEXT_SECONDARY);
}

void handleWindowUnfocusYield() {
  if (!g_app.autoYieldOnUnfocus || !g_app.isConnected || g_app.busyWorker.load() ||
      g_app.cableRunning || g_app.flashRunning || g_app.j2534Testing || g_app.inModalDialog) {
    return;
  }
  g_app.lastAutoYieldPort = g_app.session.connectedPort();
  g_app.session.disconnect();
  g_app.isConnected = false;
  g_app.yieldState  = YIELD_UNFOCUSED_FREE;
  setStatus(L"IDLE (COM PORT FREE FOR OTHER TOOLS) — Auto-yielded " + g_app.lastAutoYieldPort + L" while Studio is unfocused.", COL_TEAL);
}

void handleWindowFocusResume() {
  if (!g_app.autoYieldOnUnfocus || g_app.isConnected || g_app.busyWorker.load() ||
      g_app.flashRunning || g_app.j2534Testing) {
    return;
  }
  if ((g_app.yieldState == YIELD_UNFOCUSED_FREE || g_app.yieldState == YIELD_PORT_BUSY_OTHER) &&
      !g_app.lastAutoYieldPort.empty()) {
    connectSelectedPort(true);
  }
}

void startJ2534YieldWatcher(HWND hwnd) {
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
        if (!g_app.flashRunning) {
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

void pickRgbColorDialog(uint32_t &inoutRgb, const std::wstring &slotLabel) {
  g_app.hexEditing    = false;
  g_app.inModalDialog = true;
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
    }
    if (g_app.isConnected && !g_app.busyWorker.load()) {
      g_app.session.previewLedRgb(inoutRgb, 2000);
    }
    setStatus(L"Selected #" + formatHexRgb(inoutRgb) + L" for " + slotLabel + L" (live preview pulsed on dongle).", COL_TEAL);
  }
}

void actionSaveLeds() {
  g_app.hexEditing = false;
  applyHexInputToIdleRgb(false);
  if (!g_app.isConnected) {
    setStatus(L"Connect Gunk Dongle over USB-C first to save LED settings to NVS.", COL_AMBER);
    return;
  }
  GdLedConfig ack = {};
  if (g_app.session.saveLedConfig(g_app.ledDraft, ack)) {
    g_app.ledDraft   = ack;
    g_app.hexEditBuf = formatHexRgb(ack.idle_rgb);
    setStatus(L"Saved Dongle LED configuration to ESP32-C6 NVS.", COL_EMERALD);
  } else {
    setStatus(L"Failed saving LED settings — check USB-C connection.", COL_DANGER);
  }
}

void actionResetLeds() {
  g_app.hexEditing = false;
  if (!g_app.isConnected) {
    makeFactoryLedDefaults(g_app.ledDraft);
    g_app.hexEditBuf = formatHexRgb(g_app.ledDraft.idle_rgb);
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
    int ans = MessageBoxW(
        g_app.hwnd,
        L"Turning Dongle Bluetooth OFF will keep wireless BLE disabled when unplugged in the car "
        L"(no wireless Car Scanner / ELM327 connection).\n\n"
        L"You can re-enable Bluetooth anytime by:\n"
        L"  1. Plugging USB-C into a PC and turning Dongle Bluetooth ON here, OR\n"
        L"  2. Holding the internal BOOT button (GPIO9) for 3 seconds to Factory Reset.\n\n"
        L"Save Dongle Bluetooth = OFF?",
        L"Confirm Disable Standalone Dongle Bluetooth",
        MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2);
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
      g_app.cableRes.verdict = L"FAIL — CHARGE-ONLY CABLE, LOOSE CONNECTOR, OR CORRUPT FRAMES";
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
  L"CAN-Only Build (2003–2014 NG9-3 HS-CAN + SW-CAN — Default v2.0 Hardware)",
  L"Dual K-Line Build: Pin 7 + Saab Pin 8 Auto-Switch (TLIN1027 K1+K2) [DEFAULT]",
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
  HMENU hMenu = CreatePopupMenu();
  for (int i = 0; i < 8; ++i) {
    UINT flags = MF_STRING | ((i == g_app.vbatPresetIdx) ? MF_CHECKED : 0);
    AppendMenuW(hMenu, flags, (UINT_PTR)(3000 + i), kVbatPresets[i].label);
  }
  POINT pt = {anchorX, anchorY};
  ClientToScreen(g_app.hwnd, &pt);
  int cmd = (int)TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                                pt.x, pt.y, 0, g_app.hwnd, nullptr);
  DestroyMenu(hMenu);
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
      setStatus(L"Custom R1/R2 selected — edit R1 (kOhm) & R2 (kOhm) and click SAVE VBAT PRESET.", COL_CYAN);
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
  setStatus(std::wstring(L"Applied Tech2Win / K-Line Profile: ") + kKlineProfileLabels[g_app.dpduDraft.profile] +
                L" -> C:\\ProgramData\\GunkDongle\\gunkdongle.ini",
            COL_EMERALD);
}

void openKlineProfilePopupMenu(int anchorX, int anchorY) {
  g_app.fastInitEditing = false;
  g_app.inModalDialog   = true;
  HMENU hMenu = CreatePopupMenu();
  for (int i = 0; i < 4; ++i) {
    UINT flags = MF_STRING | ((i == g_app.dpduDraft.profile) ? MF_CHECKED : 0);
    AppendMenuW(hMenu, flags, (UINT_PTR)(2000 + i), kKlineProfileLabels[i]);
  }
  POINT pt = {anchorX, anchorY};
  ClientToScreen(g_app.hwnd, &pt);
  int cmd = (int)TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                                pt.x, pt.y, 0, g_app.hwnd, nullptr);
  DestroyMenu(hMenu);
  g_app.inModalDialog = false;
  if (cmd >= 2000 && cmd < 2004) {
    applyKlineProfileAndSync(cmd - 2000);
    InvalidateRect(g_app.hwnd, nullptr, FALSE);
  }
}

void actionOpenTech2WinLog() {
  std::wstring logPath = j2534::dpduLogPathW();
  if (GetFileAttributesW(logPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
    setStatus(L"No D-PDU debug log file yet at " + logPath + L" — enable Debug Log and connect Tech2Win first.", COL_AMBER);
    return;
  }
  HINSTANCE hr = ShellExecuteW(g_app.hwnd, L"open", logPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  if ((INT_PTR)hr <= 32) {
    setStatus(L"Could not open " + logPath + L".", COL_DANGER);
  } else {
    setStatus(L"Opened Tech2Win D-PDU debug log: " + logPath, COL_TEAL);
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

void actionUpdateFirmwareBin() {
  if (g_app.busyWorker.load() || g_app.flashRunning) return;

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
    setStatus(L"Select a Gunk Dongle COM port before launching the .bin Firmware Updater.", COL_AMBER);
    return;
  }

  g_app.inModalDialog = true;
  wchar_t fileBuf[MAX_PATH] = {};
  OPENFILENAMEW ofn = {};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = g_app.hwnd;
  ofn.lpstrFilter = L"ESP32-C6 Firmware Images (*.bin)\0*.bin\0All Files (*.*)\0*.*\0";
  ofn.lpstrFile   = fileBuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.lpstrTitle  = L"Select Gunk Dongle ESP32-C6 Firmware (.app.bin or .merged.bin)";
  ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  BOOL okPick     = GetOpenFileNameW(&ofn);
  g_app.inModalDialog = false;
  if (!okPick) return;

  std::wstring chosenBin(fileBuf);

  g_app.session.disconnect();
  g_app.isConnected  = false;
  g_app.busyWorker   = true;
  g_app.flashRunning = true;
  g_app.flashPct     = 1;
  g_app.flashStatus  = L"Preparing ESP32-C6 firmware update...";
  setStatus(L"Flashing " + chosenBin + L" to " + targetPort + L" — DO NOT UNPLUG USB-C...", COL_AMBER);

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

void actionReadVehicleCfg() {
  if (!g_app.isConnected) {
    setStatus(L"Connect Gunk Dongle over USB-C first to read Vehicle Features.", COL_AMBER);
    return;
  }
  GdAutonomousConfig cfg = {};
  if (g_app.session.readAutoConfig(cfg)) {
    g_app.autoDraft = cfg;
    setStatus(L"Read 2003–2006 Saab 9-3 Comfort Blinkers & ACC Start settings from Gunk Dongle.", COL_EMERALD);
  } else {
    setStatus(L"Failed reading Vehicle Features from dongle.", COL_DANGER);
  }
}

void actionSaveVehicleCfg() {
  if (!g_app.isConnected) {
    setStatus(L"Connect Gunk Dongle over USB-C first to save Vehicle Features to NVS.", COL_AMBER);
    return;
  }
  GdAutonomousConfig ack = {};
  uint8_t st = 0;
  if (g_app.session.saveAutoConfig(g_app.autoDraft, ack, &st)) {
    g_app.autoDraft = ack;
    setStatus(L"Saved 2003–2006 Saab 9-3 Comfort Blinkers & ACC Start settings to ESP32-C6 NVS.", COL_EMERALD);
  } else if (st == GD_STATUS_VEH_UNSUPPORTED) {
    setStatus(L"Safety Gate Rejected: Experimental vehicle features apply exclusively to 2003–2006 Saab 9-3!", COL_DANGER);
  } else {
    setStatus(L"Failed saving Vehicle Features over USB-C.", COL_DANGER);
  }
}

void actionResetVehicleDefaults() {
  makeFactoryAutoDefaults(g_app.autoDraft);
  if (!g_app.isConnected) {
    setStatus(L"Reset Vehicle Features draft to safe factory defaults (Comfort OFF, ACC Start OFF).", COL_AMBER);
    return;
  }
  GdAutonomousConfig ack = {};
  uint8_t st = 0;
  if (g_app.session.saveAutoConfig(g_app.autoDraft, ack, &st)) {
    g_app.autoDraft = ack;
    setStatus(L"Restored safe factory Vehicle Defaults in NVS (Comfort Blinkers OFF, ACC Start OFF).", COL_EMERALD);
  } else {
    setStatus(L"Failed writing reset Vehicle Defaults to dongle.", COL_DANGER);
  }
}

void openComPortPopupMenu(int anchorX, int anchorY) {
  g_app.inModalDialog = true;
  refreshPortsList(false);
  HMENU hMenu = CreatePopupMenu();
  if (g_app.ports.empty()) {
    AppendMenuW(hMenu, MF_STRING | MF_GRAYED, 1, L"No COM Ports Detected");
  } else {
    for (size_t i = 0; i < g_app.ports.size(); ++i) {
      UINT flags = MF_STRING | (((int)i == g_app.selectedPortIdx) ? MF_CHECKED : 0);
      AppendMenuW(hMenu, flags, (UINT_PTR)(1000 + i), g_app.ports[i].display.c_str());
    }
  }
  POINT pt = {anchorX, anchorY};
  ClientToScreen(g_app.hwnd, &pt);
  int cmd = (int)TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                                pt.x, pt.y, 0, g_app.hwnd, nullptr);
  DestroyMenu(hMenu);
  g_app.inModalDialog = false;
  if (cmd >= 1000 && (cmd - 1000) < (int)g_app.ports.size()) {
    g_app.selectedPortIdx = cmd - 1000;
    InvalidateRect(g_app.hwnd, nullptr, FALSE);
  }
}

// ============================================================================
// Saab ICM2 Custom Three-Page Renderer (Per-Monitor DPI v2)
// ============================================================================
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

  drawText(g, title, fHdr, Gdiplus::RectF(x + S(14), y, w - S(18) - badgeW, S(30)), COL_TEXT_PRIMARY);
  y += S(31);
  if (!subtitle.empty()) {
    const bool wrapSub = (subtitle.size() > 118U);
    const float subH   = wrapSub ? S(40.0f) : S(22.0f);
    drawText(g, subtitle, fSub, Gdiplus::RectF(x + S(14), y, w - S(18), subH), COL_TEXT_SECONDARY,
             Gdiplus::StringAlignmentNear, Gdiplus::StringAlignmentNear, wrapSub);
    y += wrapSub ? S(42.0f) : S(26.0f);
  } else {
    y += S(6);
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
// PAGE 1: DONGLE LEDS, STANDALONE WIRELESS (ELM327 WARNING) & USB-C CABLE TEST
// ----------------------------------------------------------------------------
float renderPage1Content(Gdiplus::Graphics &g, float contentX, float startY, float contentW,
                         Gdiplus::Font *fHdr, Gdiplus::Font *fBody, Gdiplus::Font *fBodyBold,
                         Gdiplus::Font *fSub, Gdiplus::Font *fSubBold) {
  float y = startY;
  const float pad  = S(22.0f);
  const float rowH = S(50.0f);
  const float gapY = S(8.0f);
  const float cx   = contentX + pad;
  const float cw   = contentW - pad * 2.0f;
  const float ctrlW = std::min(S(470.0f), cw * 0.48f);
  const float ctrlX = cx + cw - ctrlW;
  const float lblW  = cw - ctrlW - S(16.0f);

  // CARD A: DONGLE LEDS
  const float protoExtraH = g_app.protoExpanded ? S(236.0f) : 0.0f;
  const float cardAH      = S(596.0f) + protoExtraH;
  fillRoundRect(g, Gdiplus::RectF(contentX, y, contentW, cardAH), S(11.0f), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));

  float cy = y + S(18.0f);
  renderCardHeader(g, fHdr, fSub, cx, cy, cw,
                   L"DONGLE LEDS  •  CUSTOM IDLE & PROTOCOL RGB ENGINE",
                   L"Custom idle/protocol colors with shared PWM scaling across GPIO8 RGB LED & GPIO15 BT Status LED.");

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

  // 3. Main LED BLE Status
  int bleLedMode = 0;
  if ((g_app.ledDraft.idle_style & GD_LED_MAIN_BLE_OFF_BIT) != 0U) bleLedMode = 2;
  else if ((g_app.ledDraft.idle_style & GD_LED_BLE_ALWAYS_BLUE_BIT) != 0U) bleLedMode = 1;
  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Main LED BLE Status", L"Wireless BLE behavior on main RGB LED (OFF = stealth Idle Color)");
  drawSegmentedSelector(g, fBody, Gdiplus::RectF(ctrlX, cy + S(4), ctrlW, S(42)),
                        {L"FLASH ON TX/RX", L"ALWAYS BLUE", L"OFF"}, bleLedMode, [](int sel) {
                          g_app.ledDraft.idle_style &= (uint8_t)~(GD_LED_BLE_ALWAYS_BLUE_BIT | GD_LED_MAIN_BLE_OFF_BIT);
                          if (sel == 1)      g_app.ledDraft.idle_style |= GD_LED_BLE_ALWAYS_BLUE_BIT;
                          else if (sel == 2) g_app.ledDraft.idle_style |= GD_LED_MAIN_BLE_OFF_BIT;
                        });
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

    drawButton(g, fBodyBold, rcDec, L"−5%", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, false, true, []() {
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

    fillRoundRect(g, rcHex, S(7.0f), g_app.hexEditing ? 0xFF1B2731 : COL_BG_CTRL,
                  g_app.hexEditing ? COL_CYAN : COL_BORDER_CARD, S(1.4f));
    drawText(g, L"#" + g_app.hexEditBuf + (g_app.hexEditing ? L"|" : L""), fBodyBold, rcHex,
             COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
    registerHit(rcHex, false, []() {
      g_app.hexEditing = true;
      g_app.hexEditBuf = formatHexRgb(g_app.ledDraft.idle_rgb);
      setStatus(L"Editing Idle RGB Hex — type 6 hex digits (0-9, A-F) and press ENTER to preview on dongle.", COL_CYAN);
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

  // 7. Blink w/ Comfort
  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Blink w/ Comfort", L"1:1 Amber (#FF9600) sync pulse during Comfort Blinkers");
  drawPillToggle(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(190), cy + S(4), S(190), S(42)),
                 g_app.ledDraft.blink_with_comfort != 0U, true, [](bool on) {
                   g_app.ledDraft.blink_with_comfort = on ? 1U : 0U;
                 });
  cy += rowH + gapY;

  // 8. Protocol LEDs
  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Protocol LEDs", L"Per-protocol active RGB colors across all 8 modem modes");
  drawButton(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(340), cy + S(4), S(340), S(42)),
             g_app.protoExpanded ? L"HIDE PROTOCOL COLORS ▲" : L"CUSTOMIZE PROTOCOL COLORS... ▼",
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

  y += cardAH + S(18.0f);

  // CARD B: STANDALONE WIRELESS & BLE ELM327 DIAGNOSTICS (WITH NO-FLASHING DISCLAIMER)
  const float cardBH = S(262.0f);
  fillRoundRect(g, Gdiplus::RectF(contentX, y, contentW, cardBH), S(11.0f), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
  cy = y + S(18.0f);
  renderCardHeader(g, fHdr, fSub, cx, cy, cw,
                   L"STANDALONE WIRELESS & PAIRING  •  OPEN SINGLE-CLIENT BLE ELM327",
                   L"Bluetooth auto-mutes whenever USB-C is active on a PC, and resumes 150 ms after USB-C unplug.",
                   COL_CYAN);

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

  // Explicit BLE ELM327 No-Flashing Warning Callout
  {
    Gdiplus::RectF rcWarn(cx, cy, cw, S(46.0f));
    fillRoundRect(g, rcWarn, S(8.0f), COL_AMBER_BG, COL_AMBER, S(1.3f));
    drawText(g,
             L"NOTE: Bluetooth operates as Generic BLE ELM327 OBD-II diagnostics ONLY (telemetry & DTCs). "
             L"Do NOT flash ECUs over Bluetooth — use a verified USB-C cable.",
             fSubBold, Gdiplus::RectF(rcWarn.X + S(14), rcWarn.Y, rcWarn.Width - S(28), rcWarn.Height),
             COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter, false);
  }

  y += cardBH + S(18.0f);

  // CARD C: BUILT-IN 200-FRAME USB-C CABLE TESTER
  const float cardCH = S(268.0f);
  fillRoundRect(g, Gdiplus::RectF(contentX, y, contentW, cardCH), S(11.0f), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
  cy = y + S(18.0f);
  renderCardHeader(g, fHdr, fSub, cx, cy, cw,
                   L"BUILT-IN USB-C CABLE TESTER  •  200-FRAME FLASHING INTEGRITY BENCHMARK",
                   L"Streams 200 ascending COBS frames (32 B to 1024 B) with bidirectional CRC-16 & IEEE CRC-32 echo verification.",
                   COL_TEAL);

  {
    const float btnW = S(280.0f);
    drawButton(g, fBodyBold, Gdiplus::RectF(cx, cy, btnW, S(46)),
               g_app.cableRunning ? L"TESTING CABLE..." : L"RUN USB-C CABLE TEST",
               COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, false, !g_app.busyWorker.load(),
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
  }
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

    wchar_t v1[96] = L"— / 200  (0 CRC Errors)";
    wchar_t v2[96] = L"Min — / Avg — / Max — ms";
    wchar_t v3[96] = L"— KB/s";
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

  {
    Gdiplus::RectF rcVerd(cx, cy, cw, S(44.0f));
    Gdiplus::ARGB vBg  = COL_BG_CTRL;
    Gdiplus::ARGB vBdr = COL_BORDER_SUBTLE;
    Gdiplus::ARGB vTxt = COL_TEXT_SECONDARY;
    std::wstring vStr  = L"Click RUN USB-C CABLE TEST before ECU / SPS flashing to verify data pairs & latency.";
    if (g_app.cableRes.ran) {
      vStr = g_app.cableRes.verdict;
      if (g_app.cableRes.passed)      { vBg = COL_EMERALD_BG; vBdr = COL_EMERALD; vTxt = COL_TEXT_PRIMARY; }
      else if (g_app.cableRes.warn)   { vBg = COL_AMBER_BG;   vBdr = COL_AMBER;   vTxt = COL_TEXT_PRIMARY; }
      else                            { vBg = COL_DANGER_BG;  vBdr = COL_DANGER;  vTxt = COL_TEXT_PRIMARY; }
    }
    fillRoundRect(g, rcVerd, S(8.0f), vBg, vBdr, S(1.3f));
    drawText(g, vStr, fBodyBold, rcVerd, vTxt, Gdiplus::StringAlignmentCenter);
  }

  y += cardCH + S(24.0f);
  return y - startY;
}

// ----------------------------------------------------------------------------
// PAGE 2: SAAB 9-3 (2003–2006) VEHICLE FEATURES [IN DEBUGGING / EXPERIMENTAL]
// ----------------------------------------------------------------------------
float renderPage2Content(Gdiplus::Graphics &g, float contentX, float startY, float contentW,
                         Gdiplus::Font *fHdr, Gdiplus::Font *fBody, Gdiplus::Font *fBodyBold,
                         Gdiplus::Font *fSub) {
  float y = startY;
  const float pad  = S(22.0f);
  const float rowH = S(50.0f);
  const float gapY = S(7.0f);
  const float cx   = contentX + pad;
  const float cw   = contentW - pad * 2.0f;
  const float ctrlW = std::min(S(440.0f), cw * 0.46f);
  const float ctrlX = cx + cw - ctrlW;
  const float lblW  = cw - ctrlW - S(16.0f);

  // TOP BANNER CARD (2003–2006 ONLY & [IN DEBUGGING / EXPERIMENTAL])
  const float barH = S(156.0f);
  fillRoundRect(g, Gdiplus::RectF(contentX, y, contentW, barH), S(11.0f), COL_BG_CARD, COL_AMBER, S(1.4f));
  float cy = y + S(16.0f);
  renderCardHeader(
      g, fHdr, fSub, cx, cy, cw,
      L"SAAB 9-3 (2003–2006) VEHICLE FEATURES   [IN DEBUGGING / EXPERIMENTAL]",
      L"Currently in active debugging for 2003–2006 Saab 9-3 (33.3 kbps I-Bus) ONLY. Automatically pauses in 0 ms whenever USB-C or any diagnostic scan tool is active.",
      COL_AMBER);
  {
    const float bw = S(250.0f);
    drawButton(g, fBodyBold, Gdiplus::RectF(cx, cy + S(4), bw, S(44)),
               L"READ FROM DONGLE", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY, false, true, actionReadVehicleCfg);
    drawButton(g, fBodyBold, Gdiplus::RectF(cx + bw + S(14), cy + S(4), bw, S(44)),
               L"SAVE VEHICLE FEATURES", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, false, true, actionSaveVehicleCfg);
    drawButton(g, fBodyBold, Gdiplus::RectF(cx + (bw + S(14)) * 2.0f, cy + S(4), S(270.0f), S(44)),
               L"RESET VEHICLE DEFAULTS", COL_BG_CTRL_HOVER, COL_AMBER, COL_TEXT_PRIMARY, false, true, actionResetVehicleDefaults);
  }
  y += barH + S(18.0f);

  // CARD 1: COMFORT BLINKERS [IN DEBUGGING]
  const float card1H = S(610.0f);
  fillRoundRect(g, Gdiplus::RectF(contentX, y, contentW, card1H), S(11.0f), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
  cy = y + S(18.0f);
  renderCardHeader(g, fHdr, fSub, cx, cy, cw,
                   L"COMFORT BLINKERS  •  2003–2006 SAAB 9-3 I-BUS (0x211 -> 0x370)",
                   L"Monitors CIM turn-signal stalk contacts passively on 33.3k I-Bus; brief unlatched tap triggers smooth 380 ms OEM flashes.",
                   COL_AMBER, L"[IN DEBUGGING]");

  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Comfort Blinkers", L"Enable tap-to-blink lane-change signal sequence (2003–2006 Saab 9-3)");
  drawPillToggle(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(190), cy + S(4), S(190), S(42)),
                 g_app.autoDraft.comfort_enable != 0U, true, [](bool on) {
                   g_app.autoDraft.comfort_enable = on ? 1U : 0U;
                 });
  cy += rowH + gapY;

  uint8_t flashes = std::clamp<uint8_t>(g_app.autoDraft.comfort_flashes, 2U, 7U);
  wchar_t fLbl[32];
  swprintf(fLbl, 32, L"%u FLASHES", (unsigned)flashes);
  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Tap-to-Blink Flash Count", L"Total turn-signal blinks per brief stalk tap (3 = OEM default)");
  drawStepperControl(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(280), cy + S(4), S(280), S(42)),
                     fLbl,
                     []() { g_app.autoDraft.comfort_flashes = (uint8_t)std::clamp<int>((int)g_app.autoDraft.comfort_flashes - 1, 2, 7); },
                     []() { g_app.autoDraft.comfort_flashes = (uint8_t)std::clamp<int>((int)g_app.autoDraft.comfort_flashes + 1, 2, 7); });
  cy += rowH + gapY;

  int tapUiIdx = (g_app.autoDraft.tap_window_mode == 1U) ? 0 : ((g_app.autoDraft.tap_window_mode == 2U) ? 2 : 1);
  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Turn-Stalk Tap Window", L"Maximum unlatched stalk press duration recognized as a lane-change tap");
  drawSegmentedSelector(g, fBody, Gdiplus::RectF(ctrlX, cy + S(4), ctrlW, S(42)),
                        {L"250 ms (FAST)", L"350 ms (OEM)", L"450 ms (WIDE)"}, tapUiIdx, [](int sel) {
                          g_app.autoDraft.tap_window_mode = (sel == 0) ? 1U : ((sel == 2) ? 2U : 0U);
                        });
  cy += rowH + gapY;

  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Opposite Stalk Tap Cancels", L"Tapping the opposite direction immediately cancels active flashes");
  drawPillToggle(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(190), cy + S(4), S(190), S(42)),
                 g_app.autoDraft.opp_tap_cancel != 0U, true, [](bool on) {
                   g_app.autoDraft.opp_tap_cancel = on ? 1U : 0U;
                 });
  cy += rowH + gapY;

  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Highway +2 Flashes (> 55 mph)", L"Adds 2 extra blinks automatically above 88.5 km/h (55 mph)");
  drawPillToggle(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(190), cy + S(4), S(190), S(42)),
                 g_app.autoDraft.highway_plus2 != 0U, true, [](bool on) {
                   g_app.autoDraft.highway_plus2 = on ? 1U : 0U;
                 });
  cy += rowH + gapY;

  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Hazard / Full-Latch Abort", L"Yields immediately to OEM hazard switch or full turn-stalk latch");
  drawPillToggle(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(190), cy + S(4), S(190), S(42)),
                 g_app.autoDraft.hazard_abort != 0U, true, [](bool on) {
                   g_app.autoDraft.hazard_abort = on ? 1U : 0U;
                 });
  cy += rowH + S(12.0f);

  {
    drawText(g, L"EXTERIOR ACCOMPANIMENT & 3RD BRAKE (CHMSL) OPTIONS  [IN DEBUGGING]", fSub,
             Gdiplus::RectF(cx, cy, cw, S(20)), COL_AMBER);
    cy += S(24.0f);

    struct FlagItem { const wchar_t *label; uint8_t bit; };
    static const FlagItem kFlags[6] = {
      {L"Front Fog Cornering",       0x01U},
      {L"Fog Low-Speed (<28 mph)",   0x20U},
      {L"Rear Fog Accompaniment",    0x02U},
      {L"Rear Brake Accompaniment",  0x04U},
      {L"Reverse Accompaniment",     0x08U},
      {L"CHMSL 3-Pulse Brake",       0x10U},
    };
    const float colW  = (cw - S(24.0f)) / 3.0f;
    const float cellH = S(48.0f);
    for (int i = 0; i < 6; ++i) {
      const int c = i % 3;
      const int r = i / 3;
      const float fx = cx + (float)c * (colW + S(12.0f));
      const float fy = cy + (float)r * (cellH + S(10.0f));
      const bool active = ((g_app.autoDraft.extra_flags & kFlags[i].bit) != 0U);
      Gdiplus::RectF rcCell(fx, fy, colW, cellH);
      fillRoundRect(g, rcCell, S(8.0f), active ? COL_EMERALD_BG : COL_BG_CTRL,
                    active ? COL_EMERALD : COL_BORDER_CARD, S(1.2f));
      drawText(g, std::wstring(active ? L"[ON]  " : L"[OFF] ") + kFlags[i].label, fBody,
               Gdiplus::RectF(fx + S(12), fy, colW - S(20), cellH),
               active ? COL_TEXT_PRIMARY : COL_TEXT_SECONDARY);
      const uint8_t bit = kFlags[i].bit;
      registerHit(rcCell, false, [bit]() {
        g_app.autoDraft.extra_flags ^= bit;
      });
    }
  }

  y += card1H + S(18.0f);

  // CARD 2: ACC START [IN DEBUGGING]
  const float card2H = S(856.0f);
  fillRoundRect(g, Gdiplus::RectF(contentX, y, contentW, card2H), S(11.0f), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
  cy = y + S(18.0f);
  renderCardHeader(g, fHdr, fSub, cx, cy, cw,
                   L"ACC START  •  2003–2006 SAAB 9-3 CLIMATE AUTO-START (0x310 I-BUS)",
                   L"Fires 3.0s after engine start (0 -> >900 RPM on I-Bus 0x108), applying climate setpoints & optional coolant warmup stage.",
                   COL_TEAL, L"[IN DEBUGGING]");

  const bool unitF = (g_app.autoDraft.temp_unit_f != 0U);

  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"ACC Start Master", L"Automatically apply custom climate settings 3.0s after engine start (2003–2006)");
  drawPillToggle(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(190), cy + S(4), S(190), S(42)),
                 g_app.autoDraft.acc_master_enable != 0U, true, [](bool on) {
                   g_app.autoDraft.acc_master_enable = on ? 1U : 0U;
                 });
  cy += rowH + gapY;

  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Setpoint Display Units", L"Fahrenheit (°F) or Celsius (°C) formatting for ACC setpoints");
  drawSegmentedSelector(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(320), cy + S(4), S(320), S(42)),
                        {L"FAHRENHEIT (°F)", L"CELSIUS (°C)"}, unitF ? 0 : 1, [](int sel) {
                          g_app.autoDraft.temp_unit_f = (sel == 0) ? 1U : 0U;
                        });
  cy += rowH + gapY;

  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Sync Both Climate Zones", L"Mirror Driver temperature setpoint automatically onto Passenger zone");
  drawPillToggle(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(190), cy + S(4), S(190), S(42)),
                 g_app.autoDraft.acc_zone_sync != 0U, true, [](bool on) {
                   g_app.autoDraft.acc_zone_sync = on ? 1U : 0U;
                   if (on) g_app.autoDraft.acc_passenger_temp = g_app.autoDraft.acc_driver_temp;
                 });
  cy += rowH + gapY;

  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Driver Temperature Setpoint", L"KEEP, LO, 15.0°C..27.0°C (59°F..81°F), or HI");
  drawStepperControl(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(340), cy + S(4), S(340), S(42)),
                     formatAccTempSetpoint(g_app.autoDraft.acc_driver_temp, unitF),
                     []() {
                       g_app.autoDraft.acc_driver_temp = stepAccTempCode(g_app.autoDraft.acc_driver_temp, -1);
                       if (g_app.autoDraft.acc_zone_sync) g_app.autoDraft.acc_passenger_temp = g_app.autoDraft.acc_driver_temp;
                     },
                     []() {
                       g_app.autoDraft.acc_driver_temp = stepAccTempCode(g_app.autoDraft.acc_driver_temp, +1);
                       if (g_app.autoDraft.acc_zone_sync) g_app.autoDraft.acc_passenger_temp = g_app.autoDraft.acc_driver_temp;
                     });
  cy += rowH + gapY;

  const uint8_t pasVal = g_app.autoDraft.acc_zone_sync ? g_app.autoDraft.acc_driver_temp : g_app.autoDraft.acc_passenger_temp;
  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Passenger Temperature Setpoint",
               g_app.autoDraft.acc_zone_sync ? L"Synced to Driver zone (turn off Sync Both Zones for dual-zone)" : L"Independent passenger climate target");
  drawStepperControl(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(340), cy + S(4), S(340), S(42)),
                     formatAccTempSetpoint(pasVal, unitF),
                     []() { g_app.autoDraft.acc_passenger_temp = stepAccTempCode(g_app.autoDraft.acc_passenger_temp, -1); },
                     []() { g_app.autoDraft.acc_passenger_temp = stepAccTempCode(g_app.autoDraft.acc_passenger_temp, +1); },
                     g_app.autoDraft.acc_zone_sync == 0U);
  cy += rowH + gapY;

  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Startup Fan Speed", L"KEEP, AUTO, or 10%..100% manual blower level");
  drawStepperControl(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(300), cy + S(4), S(300), S(42)),
                     formatAccFan(g_app.autoDraft.acc_start_fan),
                     []() { g_app.autoDraft.acc_start_fan = (uint8_t)std::clamp<int>((int)g_app.autoDraft.acc_start_fan - 1, 0, 11); },
                     []() { g_app.autoDraft.acc_start_fan = (uint8_t)std::clamp<int>((int)g_app.autoDraft.acc_start_fan + 1, 0, 11); });
  cy += rowH + gapY;

  uint8_t airIdx = std::clamp<uint8_t>(g_app.autoDraft.acc_start_airflow, 0U, 6U);
  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Startup Airflow Mode", L"Vent distribution requested after engine start");
  drawStepperControl(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(300), cy + S(4), S(300), S(42)),
                     kAirflowNames[airIdx],
                     []() { g_app.autoDraft.acc_start_airflow = (uint8_t)std::clamp<int>((int)g_app.autoDraft.acc_start_airflow - 1, 0, 6); },
                     []() { g_app.autoDraft.acc_start_airflow = (uint8_t)std::clamp<int>((int)g_app.autoDraft.acc_start_airflow + 1, 0, 6); });
  cy += rowH + gapY;

  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"A/C Compressor Mode", L"KEEP stored ACC state, force A/C ON, or ECON (A/C OFF)");
  drawSegmentedSelector(g, fBody, Gdiplus::RectF(ctrlX, cy + S(4), ctrlW, S(42)),
                        {L"KEEP", L"A/C ON", L"ECON (OFF)"},
                        std::clamp<int>(g_app.autoDraft.acc_ac_mode, 0, 2),
                        [](int sel) { g_app.autoDraft.acc_ac_mode = (uint8_t)sel; });
  cy += rowH + gapY;

  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Cabin Air Recirculation", L"Cabin intake flap request on engine start");
  drawSegmentedSelector(g, fBody, Gdiplus::RectF(ctrlX, cy + S(4), ctrlW, S(42)),
                        {L"KEEP", L"RECIRC", L"FRESH", L"AUTO"},
                        std::clamp<int>(g_app.autoDraft.acc_recirc_mode, 0, 3),
                        [](int sel) { g_app.autoDraft.acc_recirc_mode = (uint8_t)sel; });
  cy += rowH + gapY;

  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Cold Weather Defrost Assist", L"Automatically engages Defrost when ambient temp <= 3°C (38°F)");
  drawPillToggle(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(190), cy + S(4), S(190), S(42)),
                 g_app.autoDraft.acc_cold_defrost != 0U, true, [](bool on) {
                   g_app.autoDraft.acc_cold_defrost = on ? 1U : 0U;
                 });
  cy += rowH + gapY;

  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Driver Seat Heater Auto-Start", L"Automatic driver seat heat request on startup");
  drawSegmentedSelector(g, fBody, Gdiplus::RectF(ctrlX, cy + S(4), ctrlW, S(42)),
                        {L"KEEP", L"OFF", L"OEM AUTO", L"<=38°F HIGH"},
                        std::clamp<int>(g_app.autoDraft.acc_seat_heat, 0, 3),
                        [](int sel) { g_app.autoDraft.acc_seat_heat = (uint8_t)sel; });
  cy += rowH + gapY;

  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Stage-2 Coolant Warmup Transition", L"Applies secondary fan/airflow stage once coolant reaches threshold");
  drawPillToggle(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(190), cy + S(4), S(190), S(42)),
                 g_app.autoDraft.acc_warmup_enable != 0U, true, [](bool on) {
                   g_app.autoDraft.acc_warmup_enable = on ? 1U : 0U;
                 });
  cy += rowH + gapY;

  uint8_t whc = std::clamp<uint8_t>(g_app.autoDraft.acc_warmup_half_c, 98U, 176U);
  int wDegC   = whc / 2;
  int wDegF   = (int)std::lround((double)wDegC * 9.0 / 5.0 + 32.0);
  wchar_t wBuf[64];
  if (unitF) swprintf(wBuf, 64, L"%d °F  (%d °C)", wDegF, wDegC);
  else       swprintf(wBuf, 64, L"%d °C  (%d °F)", wDegC, wDegF);
  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Warmup Coolant Threshold", L"Engine coolant temperature (0x170) that triggers Stage-2 transition");
  drawStepperControl(g, fBodyBold, Gdiplus::RectF(ctrlX + ctrlW - S(300), cy + S(4), S(300), S(42)),
                     wBuf,
                     []() { g_app.autoDraft.acc_warmup_half_c = (uint8_t)std::clamp<int>((int)g_app.autoDraft.acc_warmup_half_c - 2, 98, 176); },
                     []() { g_app.autoDraft.acc_warmup_half_c = (uint8_t)std::clamp<int>((int)g_app.autoDraft.acc_warmup_half_c + 2, 98, 176); },
                     g_app.autoDraft.acc_warmup_enable != 0U);
  cy += rowH + gapY;

  drawRowLabel(g, fBodyBold, fSub, cx, cy, lblW, rowH,
               L"Warmup Stage-2 Fan & Airflow", L"Target blower speed & vent mode once engine coolant is warm");
  {
    const float halfCtrl = (ctrlW - S(10.0f)) * 0.5f;
    drawStepperControl(g, fBody, Gdiplus::RectF(ctrlX, cy + S(4), halfCtrl, S(42)),
                       formatAccFan(g_app.autoDraft.acc_warmup_fan),
                       []() { g_app.autoDraft.acc_warmup_fan = (uint8_t)std::clamp<int>((int)g_app.autoDraft.acc_warmup_fan - 1, 0, 11); },
                       []() { g_app.autoDraft.acc_warmup_fan = (uint8_t)std::clamp<int>((int)g_app.autoDraft.acc_warmup_fan + 1, 0, 11); },
                       g_app.autoDraft.acc_warmup_enable != 0U);
    uint8_t wAir = std::clamp<uint8_t>(g_app.autoDraft.acc_warmup_airflow, 0U, 6U);
    drawStepperControl(g, fBody, Gdiplus::RectF(ctrlX + halfCtrl + S(10.0f), cy + S(4), halfCtrl, S(42)),
                       kAirflowNames[wAir],
                       []() { g_app.autoDraft.acc_warmup_airflow = (uint8_t)std::clamp<int>((int)g_app.autoDraft.acc_warmup_airflow - 1, 0, 6); },
                       []() { g_app.autoDraft.acc_warmup_airflow = (uint8_t)std::clamp<int>((int)g_app.autoDraft.acc_warmup_airflow + 1, 0, 6); },
                       g_app.autoDraft.acc_warmup_enable != 0U);
  }

  y += card2H + S(24.0f);
  return y - startY;
}

// ----------------------------------------------------------------------------
// PAGE 3: COMMERCIAL WINDOWS INSTALLER, NATIVE D-PDU, K-LINE, GPIO0 VBAT & .BIN
// ----------------------------------------------------------------------------
float renderPage3Content(Gdiplus::Graphics &g, float contentX, float startY, float contentW,
                         Gdiplus::Font *fHdr, Gdiplus::Font *fBody, Gdiplus::Font *fBodyBold,
                         Gdiplus::Font *fSub, Gdiplus::Font *fSubBold) {
  float y = startY;
  const float pad = S(22.0f);
  const float cx  = contentX + pad;
  const float cw  = contentW - pad * 2.0f;

  // --------------------------------------------------------------------------
  // v2.1.0 SAFETY NOTE BANNER
  // --------------------------------------------------------------------------
  {
    Gdiplus::RectF rcSafe(contentX, y, contentW, S(46.0f));
    fillRoundRect(g, rcSafe, S(9.0f), COL_DANGER_BG, COL_DANGER, S(1.5f));
    drawText(g,
             L"v2.1.0 SAFETY NOTE: Do NOT use for ECU flashing until live in-car Tech2Win / J2534 stress testing is completed.",
             fBodyBold, Gdiplus::RectF(rcSafe.X + S(14), rcSafe.Y, rcSafe.Width - S(28), rcSafe.Height),
             COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
    y += S(58.0f);
  }

  // --------------------------------------------------------------------------
  // CARD A: COMMERCIAL WINDOWS APP, 32-BIT J2534 & NATIVE TECH2WIN D-PDU INSTALLER
  // --------------------------------------------------------------------------
  const float cardAH = S(428.0f);
  fillRoundRect(g, Gdiplus::RectF(contentX, y, contentW, cardAH), S(11.0f), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
  float cy = y + S(18.0f);
  renderCardHeader(g, fHdr, fSub, cx, cy, cw,
                   L"WINDOWS APP, 32-BIT J2534 & NATIVE TECH2WIN D-PDU (GunkDongleDPDU.dll) INSTALLER",
                   L"Installs Studio to Program Files (x86) + Shortcuts, and GunkDongleJ2534.dll + GunkDongleDPDU.dll + gunk_pdu_root.xml (43 chars).",
                   COL_EMERALD);

  // Unified App + J2534 + D-PDU Registry Detection Info Box
  {
    const bool allOk = g_app.j2534Status.app_installed && g_app.j2534Status.registered && g_app.j2534Status.dpdu_registered;
    Gdiplus::RectF rcReg(cx, cy, cw, S(58.0f));
    fillRoundRect(g, rcReg, S(8.0f), COL_BG_CTRL,
                  allOk ? COL_EMERALD : (g_app.j2534Status.registered ? COL_AMBER : COL_BORDER_CARD), S(1.1f));

    std::wstring regLine1;
    if (g_app.j2534Status.registered && g_app.j2534Status.dpdu_registered) {
      wchar_t rbuf[256];
      swprintf(rbuf, 256,
               L"APP: %ls   •   J2534: v%ls   •   TECH2WIN D-PDU: REGISTERED (%u/129 chars)   •   K-Line: %ls",
               g_app.j2534Status.app_installed ? L"INSTALLED" : L"PORTABLE",
               g_app.j2534Status.dll_version.c_str(),
               (unsigned)g_app.j2534Status.dpdu_root_path.size(),
               g_app.j2534Status.kline_reg_enabled ? L"ON (1)" : L"CAN-ONLY (0)");
      regLine1 = rbuf;
    } else if (g_app.j2534Status.registered) {
      regLine1 = L"J2534: REGISTERED (v" + g_app.j2534Status.dll_version +
                 L")   •   TECH2WIN D-PDU: NOT REGISTERED (Click INSTALL APP & DRIVERS TO WINDOWS)";
    } else {
      regLine1 = L"STATUS:  NOT INSTALLED   (Click INSTALL APP & DRIVERS TO WINDOWS for 1-click commercial setup)";
    }

    std::wstring regLine2;
    if (g_app.j2534Status.registered && g_app.j2534Status.dpdu_registered) {
      regLine2 = L"Root XML: " + g_app.j2534Status.dpdu_root_path + L"   •   App: " + g_app.j2534Status.app_exe_path;
      if (g_app.j2534Status.mdi_backup_present) {
        regLine2 += L"   (GM MDI Backup Saved)";
      }
    } else if (!g_app.j2534Status.dpdu_root_path.empty()) {
      regLine2 = L"Current D-PDU API Root File (will be backed up automatically): " + g_app.j2534Status.dpdu_root_path;
    } else {
      regLine2 = L"Targets: C:\\Program Files (x86)\\Sanderson Tech\\Gunk Dongle Studio\\ + C:\\ProgramData\\GunkDongle\\";
    }

    drawText(g, regLine1, fBodyBold, Gdiplus::RectF(rcReg.X + S(14), rcReg.Y + S(5), rcReg.Width - S(28), S(24)),
             allOk ? COL_EMERALD : COL_AMBER);
    drawText(g, regLine2, fSub, Gdiplus::RectF(rcReg.X + S(14), rcReg.Y + S(31), rcReg.Width - S(28), S(21)),
             COL_TEXT_SECONDARY);
  }
  cy += S(68.0f);

  // 3 Action Buttons: INSTALL APP & DRIVERS TO WINDOWS | UNINSTALL | TEST DRIVERS
  {
    const float b1W = S(364.0f);
    const float b2W = S(188.0f);
    const float b3W = cw - b1W - b2W - S(24.0f);
    drawButton(g, fBodyBold, Gdiplus::RectF(cx, cy, b1W, S(44)),
               L"INSTALL APP & DRIVERS TO WINDOWS", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
               false, !g_app.busyWorker.load(), []() { actionInstallJ2534(true); });
    drawButton(g, fBodyBold, Gdiplus::RectF(cx + b1W + S(12), cy, b2W, S(44)),
               L"UNINSTALL", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_PRIMARY,
               false, !g_app.busyWorker.load(), []() { actionInstallJ2534(false); });
    drawButton(g, fBodyBold, Gdiplus::RectF(cx + b1W + b2W + S(24), cy, b3W, S(44)),
               g_app.j2534Testing ? L"TESTING J2534 + D-PDU..." : L"TEST DRIVERS (J2534 + TECH2WIN D-PDU)",
               0xFF12303B, COL_CYAN, COL_TEXT_PRIMARY,
               false, !g_app.busyWorker.load(), actionRunJ2534LiveTest);
  }
  cy += S(54.0f);

  // Multi-line J2534 + D-PDU Live Transcript Box
  {
    Gdiplus::RectF rcLog(cx, cy, cw, S(168.0f));
    fillRoundRect(g, rcLog, S(8.0f), COL_BG_CTRL, COL_BORDER_SUBTLE, S(1.0f));
    if (!g_app.j2534Res.ran) {
      drawText(g,
               L"Ready to verify 32-bit WOW64 J2534 + Native Tech2Win D-PDU chain:\n"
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

  // Driver Verdict Banner
  {
    Gdiplus::RectF rcJv(cx, cy, cw, S(42.0f));
    Gdiplus::ARGB vBg  = COL_BG_CTRL;
    Gdiplus::ARGB vBdr = COL_BORDER_SUBTLE;
    std::wstring vStr  = L"Click TEST DRIVERS to verify both 32-bit GunkDongleJ2534.dll and 32-bit Native GunkDongleDPDU.dll.";
    if (g_app.j2534Res.ran) {
      vStr = g_app.j2534Res.verdict;
      if (g_app.j2534Testing)              { vBg = 0xFF122834;     vBdr = COL_CYAN; }
      else if (g_app.j2534Res.vehicle_live){ vBg = COL_EMERALD_BG; vBdr = COL_EMERALD; }
      else if (g_app.j2534Res.passed)      { vBg = COL_AMBER_BG;   vBdr = COL_AMBER; }
      else                                 { vBg = COL_DANGER_BG;  vBdr = COL_DANGER; }
    }
    fillRoundRect(g, rcJv, S(8.0f), vBg, vBdr, S(1.3f));
    drawText(g, vStr, fBodyBold, rcJv, COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
  }

  y += cardAH + S(18.0f);

  // --------------------------------------------------------------------------
  // CARD B: SAAB K-LINE PIN 7 / PIN 8 ROUTING & D-PDU LOG (gunkdongle.ini)
  // --------------------------------------------------------------------------
  const float cardBH = S(268.0f);
  fillRoundRect(g, Gdiplus::RectF(contentX, y, contentW, cardBH), S(11.0f), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
  cy = y + S(18.0f);
  renderCardHeader(g, fHdr, fSub, cx, cy, cw,
                   L"SAAB K-LINE PIN 7 / PIN 8 ROUTING & D-PDU LOG  •  C:\\ProgramData\\GunkDongle\\gunkdongle.ini",
                   L"Out-of-the-box default auto-switches Saab OG9-3 / OG9-5 Pin 7 (DICE/Engine) & Pin 8 (0x28 ABS/ESP, 0x70 AHL).",
                   COL_CYAN);

  // Row 1: K-Line Hardware / Routing Profile Dropdown
  {
    const float lblW = S(210.0f);
    drawText(g, L"Hardware / Routing Profile", fBodyBold, Gdiplus::RectF(cx, cy, lblW, S(42)), COL_TEXT_PRIMARY);
    Gdiplus::RectF rcProf(cx + lblW + S(12), cy, cw - lblW - S(12), S(42));
    std::wstring profTxt = std::wstring(kKlineProfileLabels[std::clamp(g_app.dpduDraft.profile, 0, 3)]) + L"  ▾";
    drawButton(g, fBodyBold, rcProf, profTxt, COL_BG_CTRL, COL_CYAN, COL_TEXT_PRIMARY,
               false, !g_app.busyWorker.load(), [rcProf]() {
                 openKlineProfilePopupMenu((int)rcProf.X, (int)(rcProf.Y + rcProf.Height));
               });
  }
  cy += S(52.0f);

  // Row 2: Pin 7 / Pin 8 / Pins 7+8 Map + FastInitPins Inline Editor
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

    drawPinMapBox(0, L"Tech2Win Asks Pin 7 ->",    g_app.dpduDraft.pin7);
    drawPinMapBox(1, L"Tech2Win Asks Pin 8 ->",    g_app.dpduDraft.pin8);
    drawPinMapBox(2, L"Tech2Win Asks Pins 7+8 ->", g_app.dpduDraft.pin7and8);

    // Column 4: FastInitPins (e.g. 24:8 28:8 70:8)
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
      setStatus(L"Editing FastInitPins (format: hex:pin, e.g. 24:8 28:8 70:8 — press Enter to save to gunkdongle.ini).", COL_CYAN);
    }, HIT_FASTINIT_INPUT);
  }
  cy += S(68.0f);

  // Row 3: Tech2Win D-PDU Debug Log Toggle + [ OPEN D-PDU DEBUG LOG ] Button
  {
    drawRowLabel(g, fBodyBold, fSub, cx, cy, cw - S(430.0f), S(46.0f),
                 L"Write Tech2Win D-PDU Debug Log (C:\\ProgramData\\GunkDongle\\dpdu_debug.log)",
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
  }

  y += cardBH + S(18.0f);

  // --------------------------------------------------------------------------
  // CARD C: OFFICIAL GPIO0 220k / 15k VBAT DIVIDER PRESET & NVS CALIBRATION
  // --------------------------------------------------------------------------
  const float cardVbH = S(286.0f);
  fillRoundRect(g, Gdiplus::RectF(contentX, y, contentW, cardVbH), S(11.0f), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
  cy = y + S(18.0f);
  renderCardHeader(g, fHdr, fSub, cx, cy, cw,
                   L"GPIO0 VBAT DIVIDER PRESET  •  OFFICIAL CAPLESS 220k / 15k HARDWARE ADC STANDARD",
                   L"Auto-selects GPIO0 attenuation (>=15x: 2.5dB, 10-14.99x: 6dB, <10x: 11dB). Honest 0 mV on unpowered USB bench.",
                   COL_EMERALD);

  // Row 1: GPIO0 VBAT Divider Preset Dropdown + Live Readout Badge
  {
    const float lblW  = S(210.0f);
    const float liveW = S(310.0f);
    drawText(g, L"GPIO0 VBAT Divider Preset", fBodyBold, Gdiplus::RectF(cx, cy, lblW, S(42)), COL_TEXT_PRIMARY);
    Gdiplus::RectF rcVp(cx + lblW + S(12), cy, cw - lblW - liveW - S(24), S(42));
    std::wstring vpTxt = std::wstring(kVbatPresets[std::clamp(g_app.vbatPresetIdx, 0, 7)].label) + L"  ▾";
    drawButton(g, fBodyBold, rcVp, vpTxt, COL_BG_CTRL, COL_EMERALD, COL_TEXT_PRIMARY,
               false, !g_app.busyWorker.load(), [rcVp]() {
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
      swprintf(liveBuf, 128, L"Ratio: %.2fx (%ls)  •  USB Offline",
               (double)g_app.vbatCalDraft.ratio_milli / 1000.0, attStr);
    }
    drawText(g, liveBuf, fSubBold, rcLive, g_app.isConnected ? COL_EMERALD : COL_TEXT_SECONDARY,
             Gdiplus::StringAlignmentCenter);
  }
  cy += S(52.0f);

  // Row 2: Custom R1 (kOhm) | Custom R2 (kOhm) | Diode Offset (0..600 mV) | Save / Reset Buttons
  {
    const float boxW = S(148.0f);
    // R1 (kOhm)
    drawText(g, L"Top R1 (+12V->GPIO0)", fSubBold, Gdiplus::RectF(cx, cy, boxW, S(18)), COL_TEXT_SECONDARY);
    Gdiplus::RectF rcR1(cx, cy + S(20), boxW, S(38));
    fillRoundRect(g, rcR1, S(7.0f), COL_BG_CTRL, g_app.r1Editing ? COL_CYAN : COL_BORDER_CARD, S(1.2f));
    drawText(g, g_app.r1EditBuf + (g_app.r1Editing ? L"|" : L" kΩ"), fSubBold, rcR1,
             COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
    registerHit(rcR1, false, []() {
      g_app.hexEditing = g_app.fastInitEditing = g_app.r2Editing = false;
      g_app.r1Editing  = true;
      g_app.vbatPresetIdx = 7;
      setStatus(L"Editing Custom Top Resistor R1 in kOhms (press Enter to compute ratio).", COL_CYAN);
    }, HIT_CUSTOM_R1_INPUT);

    // R2 (kOhm)
    const float r2X = cx + boxW + S(12);
    drawText(g, L"Bottom R2 (GPIO0->GND)", fSubBold, Gdiplus::RectF(r2X, cy, boxW, S(18)), COL_TEXT_SECONDARY);
    Gdiplus::RectF rcR2(r2X, cy + S(20), boxW, S(38));
    fillRoundRect(g, rcR2, S(7.0f), COL_BG_CTRL, g_app.r2Editing ? COL_CYAN : COL_BORDER_CARD, S(1.2f));
    drawText(g, g_app.r2EditBuf + (g_app.r2Editing ? L"|" : L" kΩ"), fSubBold, rcR2,
             COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
    registerHit(rcR2, false, []() {
      g_app.hexEditing = g_app.fastInitEditing = g_app.r1Editing = false;
      g_app.r2Editing  = true;
      g_app.vbatPresetIdx = 7;
      setStatus(L"Editing Custom Bottom Resistor R2 in kOhms (press Enter to compute ratio).", COL_CYAN);
    }, HIT_CUSTOM_R2_INPUT);

    // Diode Offset mV (0..600 mV)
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

    // Save & Reset Default Buttons
    const float actX = dX + dW + S(14);
    const float actW = (cw - (actX - cx) - S(10)) * 0.5f;
    drawButton(g, fSubBold, Gdiplus::RectF(actX, cy + S(20), actW, S(38)),
               L"SAVE VBAT PRESET", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
               false, !g_app.busyWorker.load(), []() { actionSaveVbatCal(false); });
    drawButton(g, fSubBold, Gdiplus::RectF(actX + actW + S(10), cy + S(20), actW, S(38)),
               L"RESET 220k/15k", COL_BG_CTRL_HOVER, COL_AMBER, COL_TEXT_PRIMARY,
               false, !g_app.busyWorker.load(), []() { actionSaveVbatCal(true); });
  }
  cy += S(68.0f);

  // Row 3: Mandatory B+ / B- LiPo Pad Warning
  {
    Gdiplus::RectF rcBwarn(cx, cy, cw, S(38.0f));
    fillRoundRect(g, rcBwarn, S(7.0f), COL_AMBER_BG, COL_AMBER, S(1.2f));
    drawText(g,
             L"WARNING: Wire divider strictly to left-edge pad 0 (GPIO0). NEVER wire +12V to the round underside B+/B- LiPo charger pads!",
             fSubBold, Gdiplus::RectF(rcBwarn.X + S(12), rcBwarn.Y, rcBwarn.Width - S(24), rcBwarn.Height),
             COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
  }

  y += cardVbH + S(18.0f);

  // --------------------------------------------------------------------------
  // CARD D: ESP32-C6 FIRMWARE UPDATER (.BIN)
  // --------------------------------------------------------------------------
  const float cardCH = S(138.0f);
  fillRoundRect(g, Gdiplus::RectF(contentX, y, contentW, cardCH), S(11.0f), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
  cy = y + S(18.0f);
  renderCardHeader(g, fHdr, fSub, cx, cy, cw,
                   L"ESP32-C6 FIRMWARE UPDATER  •  ZERO-DEPENDENCY USB-C ROM SLIP FLASHER",
                   L"Auto-detects 0x10000 (.app.bin) vs 0x00000 (.merged.bin), flashes over USB-C, and verifies v2.1.0 reboot.",
                   COL_AMBER);
  {
    const float btnW = S(334.0f);
    drawButton(g, fBodyBold, Gdiplus::RectF(cx, cy, btnW, S(46)),
               g_app.flashRunning ? L"FLASHING ESP32-C6..." : L"UPDATE DONGLE FIRMWARE (.BIN)...",
               COL_BG_CTRL_HOVER, COL_AMBER, COL_TEXT_PRIMARY, false, !g_app.busyWorker.load(),
               actionUpdateFirmwareBin);

    Gdiplus::RectF rcFProg(cx + btnW + S(16), cy + S(4), cw - btnW - S(16), S(38));
    fillRoundRect(g, rcFProg, S(8.0f), COL_BG_CTRL, COL_BORDER_CARD, S(1.0f));
    if (g_app.flashPct > 0) {
      float fp = std::clamp((float)g_app.flashPct / 100.0f, 0.0f, 1.0f);
      fillRoundRect(g, Gdiplus::RectF(rcFProg.X, rcFProg.Y, std::max(S(16.0f), rcFProg.Width * fp), rcFProg.Height),
                    S(8.0f), COL_EMERALD_DARK);
    }
    drawText(g, g_app.flashStatus, fSub,
             Gdiplus::RectF(rcFProg.X + S(12), rcFProg.Y, rcFProg.Width - S(24), rcFProg.Height),
             COL_TEXT_PRIMARY, Gdiplus::StringAlignmentNear);
  }

  y += cardCH + S(18.0f);

  // --------------------------------------------------------------------------
  // CARD E: HARDWARE FACTORY RESET (GPIO9 BOOT) & SANDERSON TECH LLC DRIVER SUITE
  // --------------------------------------------------------------------------
  const float cardDH = S(168.0f);
  fillRoundRect(g, Gdiplus::RectF(contentX, y, contentW, cardDH), S(11.0f), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
  cy = y + S(18.0f);
  renderCardHeader(g, fHdr, fSub, cx, cy, cw,
                   L"HARDWARE FACTORY RESET (GPIO9 BOOT) & NATIVE ISO 22900-2 ARCHITECTURE",
                   L"Physical recovery procedure, TLIN1027 K1/K2 echo verification, and clean-room Sanderson Tech LLC drivers.",
                   COL_TEAL);

  drawText(g,
           L"• 3-SECOND BOOT BUTTON FACTORY RESET: Hold internal BOOT (GPIO9) for 3.0s (Amber blink -> bright Green) to wipe "
           L"experimental vehicle features OFF and restore default LEDs, 220k/15k GPIO0 VBAT & Bluetooth ON.",
           fSub, Gdiplus::RectF(cx, cy, cw, S(40)), COL_TEXT_PRIMARY,
           Gdiplus::StringAlignmentNear, Gdiplus::StringAlignmentNear, false);
  cy += S(44.0f);

  Gdiplus::RectF rcKNote(cx, cy, cw, S(38.0f));
  fillRoundRect(g, rcKNote, S(7.0f), COL_EMERALD_BG, COL_EMERALD, S(1.1f));
  drawText(g,
           L"100% Original Sanderson Tech LLC Driver Suite: GunkDongleJ2534.dll (SAE J2534-1/2) + GunkDongleDPDU.dll (ISO 22900-2 v2.2.0).",
           fSubBold, Gdiplus::RectF(rcKNote.X + S(12), rcKNote.Y, rcKNote.Width - S(24), rcKNote.Height),
           COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);

  y += cardDH + S(24.0f);
  (void)fBody;
  return y - startY;
}

void renderStudioCanvas(Gdiplus::Graphics &g, int clientW, int clientH) {
  g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

  g_app.hits.clear();
  g_app.nextAutoHitId = 100;

  // Oversized Saab ICM2 typography hierarchy
  auto fTitle    = makeFont(28.5f, Gdiplus::FontStyleBold);    // 28.5 px Banner
  auto fTabHdr   = makeFont(22.5f, Gdiplus::FontStyleBold);    // 22.5 px Tabs & Section Headers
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

  g.SetClip(Gdiplus::RectF(0.0f, viewTop, (float)clientW, viewH));
  const float startY = viewTop + S(16.0f) - g_app.scrollY;
  float totalContentH = 0.0f;
  if (g_app.activePage == 0) {
    totalContentH = renderPage1Content(g, marginX, startY, contentW, fTabHdr.get(), fBody.get(), fBodyBold.get(), fSub.get(), fSubBold.get());
  } else if (g_app.activePage == 1) {
    totalContentH = renderPage2Content(g, marginX, startY, contentW, fTabHdr.get(), fBody.get(), fBodyBold.get(), fSub.get());
  } else {
    totalContentH = renderPage3Content(g, marginX, startY, contentW, fTabHdr.get(), fBody.get(), fBodyBold.get(), fSub.get(), fSubBold.get());
  }
  g_app.maxScrollY = std::max(0.0f, totalContentH + S(20.0f) - viewH);
  if (g_app.scrollY > g_app.maxScrollY) {
    g_app.scrollY = g_app.maxScrollY;
  }

  if (g_app.maxScrollY > 1.0f) {
    const float sbX = (float)clientW - S(14.0f);
    Gdiplus::RectF rcTrack(sbX, viewTop + S(8), S(8.0f), viewH - S(16));
    fillRoundRect(g, rcTrack, S(4.0f), 0xFF151C22);
    const float ratio  = std::clamp(viewH / (totalContentH + S(20.0f)), 0.10f, 1.0f);
    const float thumbH = std::max(S(36.0f), rcTrack.Height * ratio);
    const float thumbY = rcTrack.Y + (rcTrack.Height - thumbH) * (g_app.scrollY / g_app.maxScrollY);
    Gdiplus::RectF rcThumb(sbX, thumbY, S(8.0f), thumbH);
    fillRoundRect(g, rcThumb, S(4.0f), 0xFF394B59);
    g_app.scrollTrackRc = rcTrack;
    g_app.scrollThumbRc = rcThumb;
  } else {
    g_app.scrollTrackRc = Gdiplus::RectF();
    g_app.scrollThumbRc = Gdiplus::RectF();
  }
  g.ResetClip();

  // ==========================================================================
  // 2. PERSISTENT TOP CONNECTION, AUTO-YIELD, TELEMETRY & 3-PAGE HEADER
  // ==========================================================================
  {
    Gdiplus::SolidBrush hdrBr(argbToColor(COL_BG_HEADER));
    g.FillRectangle(&hdrBr, 0.0f, 0.0f, (float)clientW, headerH);
    Gdiplus::Pen hdrBorder(argbToColor(COL_BORDER_CARD), S(1.5f));
    g.DrawLine(&hdrBorder, 0.0f, headerH, (float)clientW, headerH);
  }

  const float hdrW = (float)clientW - marginX * 2.0f;
  float hy = S(12.0f);

  // Row 1: App Title + Connected Banner | [x] Auto-Yield COM + COM Dropdown + Refresh + Connect
  {
    std::wstring banner = L"GUNK DONGLE STUDIO";
    if (g_app.isConnected) {
      std::wstring bName = utf8ToWide(g_app.bleDraft.ble_name, sizeof(g_app.bleDraft.ble_name));
      if (bName.empty()) bName = L"Gunk Dongle";
      wchar_t ver[64];
      swprintf(ver, 64, L" • %ls (v%u.%u.%u)", bName.c_str(),
               g_app.hello.fw_major, g_app.hello.fw_minor, g_app.hello.fw_patch);
      banner += ver;
    } else {
      banner += L" • v2.1.0";
    }

    Gdiplus::ARGB dotCol = g_app.isConnected ? COL_EMERALD
                                             : ((g_app.yieldState != YIELD_NONE) ? COL_AMBER : COL_TEXT_MUTED);
    Gdiplus::SolidBrush dotBr(argbToColor(dotCol));
    g.FillEllipse(&dotBr, marginX, hy + S(12), S(14), S(14));

    const float rightControlsW = S(740.0f);
    drawText(g, banner, fTitle.get(),
             Gdiplus::RectF(marginX + S(20), hy, std::max(S(220.0f), hdrW - rightControlsW - S(16)), S(40)),
             COL_TEXT_PRIMARY);

    const float rx = marginX + hdrW - rightControlsW;
    Gdiplus::RectF rcTray(rx, hy + S(1), S(96), S(40));
    Gdiplus::RectF rcYield(rx + S(104), hy + S(1), S(166), S(40));
    Gdiplus::RectF rcCom(rx + S(278), hy + S(1), S(216), S(40));
    Gdiplus::RectF rcRef(rx + S(502), hy + S(1), S(102), S(40));
    Gdiplus::RectF rcCon(rx + S(612), hy + S(1), S(128), S(40));

    // Compact [x] Tray (Minimize-to-Tray) toggle
    drawButton(g, fSubBold.get(), rcTray,
               g_app.minToTray ? L"[✓] Tray" : L"[  ] Tray",
               g_app.minToTray ? COL_EMERALD_BG : COL_BG_CTRL,
               g_app.minToTray ? COL_EMERALD : COL_BORDER_CARD,
               COL_TEXT_PRIMARY, true, true, []() {
                 g_app.minToTray = !g_app.minToTray;
                 setStatus(g_app.minToTray
                               ? L"Minimize-to-Tray: ON (minimizing hides Studio cleanly to the Windows notification tray)."
                               : L"Minimize-to-Tray: OFF (standard taskbar minimize).",
                           COL_TEAL);
               });

    // Compact [x] Auto-Yield COM toggle
    drawButton(g, fSubBold.get(), rcYield,
               g_app.autoYieldOnUnfocus ? L"[✓] Auto-Yield COM" : L"[  ] Auto-Yield COM",
               g_app.autoYieldOnUnfocus ? COL_EMERALD_BG : COL_BG_CTRL,
               g_app.autoYieldOnUnfocus ? COL_EMERALD : COL_BORDER_CARD,
               COL_TEXT_PRIMARY, true, true, []() {
                 g_app.autoYieldOnUnfocus = !g_app.autoYieldOnUnfocus;
                 setStatus(g_app.autoYieldOnUnfocus
                               ? L"Auto-Yield COM When Unfocused: ON (frees COM port automatically when switching to other apps)."
                               : L"Auto-Yield COM When Unfocused: OFF (J2534 cooperative preemption remains active).",
                           COL_TEAL);
               });

    std::wstring portText = L"SELECT COM PORT ▾";
    if (g_app.selectedPortIdx >= 0 && g_app.selectedPortIdx < (int)g_app.ports.size()) {
      const auto &pe = g_app.ports[(size_t)g_app.selectedPortIdx];
      portText = (pe.is_vid_303a ? (pe.port + L" (Gunk Dongle) ▾") : (pe.port + L" ▾"));
    }
    drawButton(g, fBodyBold.get(), rcCom, portText, COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY,
               true, !g_app.busyWorker.load(), [rcCom]() {
                 openComPortPopupMenu((int)rcCom.X, (int)(rcCom.Y + rcCom.Height));
               });

    drawButton(g, fBodyBold.get(), rcRef, L"REFRESH", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_PRIMARY,
               true, !g_app.busyWorker.load(), []() {
                 refreshPortsList(true);
                 setStatus(L"Refreshed Windows USB COM port list.", COL_TEXT_SECONDARY);
               });

    drawButton(g, fBodyBold.get(), rcCon,
               g_app.isConnected ? L"DISCONNECT" : L"CONNECT",
               g_app.isConnected ? COL_DANGER_BG : COL_EMERALD_DARK,
               g_app.isConnected ? COL_DANGER : COL_EMERALD,
               COL_TEXT_PRIMARY, true, !g_app.busyWorker.load(), []() {
                 if (g_app.isConnected) disconnectPort();
                 else connectSelectedPort(false);
               });
  }
  hy += S(49.0f);

  // Row 2: Live Telemetry Strip & Link / Auto-Yield Status Badge
  {
    float bx = marginX;
    const float bh = S(36.0f);
    auto drawBadge = [&](const std::wstring &txt, float w, Gdiplus::ARGB bg, Gdiplus::ARGB bdr,
                         Gdiplus::ARGB fg = COL_TEXT_PRIMARY, std::function<void()> onClick = nullptr) {
      Gdiplus::RectF r(bx, hy, w, bh);
      fillRoundRect(g, r, S(7.0f), bg, bdr, S(1.1f));
      drawText(g, txt, fSubBold.get(), r, fg, Gdiplus::StringAlignmentCenter);
      if (onClick) registerHit(r, true, std::move(onClick));
      bx += w + S(8.0f);
    };

    wchar_t vbatTxt[48] = L"VBAT: — V";
    if (g_app.isConnected) {
      uint16_t mv = g_app.telem.vbat_mv;
      swprintf(vbatTxt, 48, L"VBAT: %.2f V", (double)mv / 1000.0);
    }
    drawBadge(vbatTxt, S(128), COL_BG_CTRL, COL_BORDER_CARD, g_app.isConnected ? COL_TEXT_PRIMARY : COL_TEXT_MUTED);

    wchar_t tempTxt[48];
    if (g_app.isConnected) {
      double degC = (double)g_app.telem.mcu_temp_c10 / 10.0;
      if (g_app.showTempF) swprintf(tempTxt, 48, L"C6: %.1f °F ⇄", degC * 9.0 / 5.0 + 32.0);
      else                 swprintf(tempTxt, 48, L"C6: %.1f °C ⇄", degC);
    } else {
      swprintf(tempTxt, 48, g_app.showTempF ? L"C6: — °F ⇄" : L"C6: — °C ⇄");
    }
    drawBadge(tempTxt, S(130), COL_BG_CTRL_HOVER, COL_TEAL, COL_TEXT_PRIMARY, []() {
      g_app.showTempF = !g_app.showTempF;
    });

    const bool hasPbus = g_app.isConnected && ((g_app.hello.cap_flags & GD_CAP_TWAI0_PBUS) != 0U);
    const bool hasIbus = g_app.isConnected && ((g_app.hello.cap_flags & GD_CAP_TWAI1_IBUS) != 0U);
    drawBadge(g_app.telem.pbus_active ? L"P-BUS LIVE" : L"P-BUS", S(92),
              hasPbus ? COL_EMERALD_BG : COL_BG_CTRL, hasPbus ? COL_EMERALD : COL_BORDER_SUBTLE,
              hasPbus ? COL_TEXT_PRIMARY : COL_TEXT_MUTED);
    drawBadge(g_app.telem.ibus_active ? L"I-BUS LIVE" : L"I-BUS", S(92),
              hasIbus ? COL_EMERALD_BG : COL_BG_CTRL, hasIbus ? COL_EMERALD : COL_BORDER_SUBTLE,
              hasIbus ? COL_TEXT_PRIMARY : COL_TEXT_MUTED);
    const bool hasK1 = g_app.isConnected && ((g_app.hello.cap_flags & GD_CAP_KLINE7_POP) != 0U || g_app.telem.k1_hw_present != 0U);
    const bool hasK2 = g_app.isConnected && ((g_app.hello.cap_flags & GD_CAP_KLINE8_POP) != 0U || g_app.telem.k2_hw_present != 0U);
    drawBadge(hasK1 ? L"K-LINE 7" : L"K1 PIN 7", S(108),
              hasK1 ? COL_EMERALD_BG : COL_BG_CTRL, hasK1 ? COL_EMERALD : COL_BORDER_SUBTLE,
              hasK1 ? COL_TEXT_PRIMARY : COL_TEXT_MUTED);
    drawBadge(hasK2 ? L"K-LINE 8" : L"K2 PIN 8", S(108),
              hasK2 ? COL_EMERALD_BG : COL_BG_CTRL, hasK2 ? COL_EMERALD : COL_BORDER_SUBTLE,
              hasK2 ? COL_TEXT_PRIMARY : COL_TEXT_MUTED);

    // Link Priority / Cooperative Yield Status Badge
    const float remW = std::max(S(260.0f), marginX + hdrW - bx);
    Gdiplus::RectF rcLink(bx, hy, remW, bh);
    if (g_app.isConnected) {
      std::wstring bleSaved = (g_app.bleDraft.ble_enabled != 0U) ? L" • OBD BLE: ON" : L" • OBD BLE: OFF";
      fillRoundRect(g, rcLink, S(7.0f), COL_EMERALD_BG, COL_EMERALD, S(1.2f));
      drawText(g, L"USB-C ACTIVE • BLE AUTO-MUTED" + bleSaved, fSubBold.get(), rcLink,
               COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
    } else if (g_app.yieldState == YIELD_TO_J2534) {
      fillRoundRect(g, rcLink, S(7.0f), COL_AMBER_BG, COL_AMBER, S(1.2f));
      drawText(g, L"YIELDED TO J2534 DRIVER — CLICK CONNECT TO RESUME", fSubBold.get(), rcLink,
               COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
      registerHit(rcLink, true, []() { connectSelectedPort(false); });
    } else if (g_app.yieldState == YIELD_UNFOCUSED_FREE) {
      fillRoundRect(g, rcLink, S(7.0f), 0xFF102A2E, COL_TEAL, S(1.2f));
      drawText(g, L"IDLE (COM PORT FREE FOR OTHER TOOLS)", fSubBold.get(), rcLink,
               COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
    } else if (g_app.yieldState == YIELD_PORT_BUSY_OTHER) {
      std::wstring p = g_app.lastAutoYieldPort.empty() ? L"COM PORT" : g_app.lastAutoYieldPort;
      fillRoundRect(g, rcLink, S(7.0f), COL_AMBER_BG, COL_AMBER, S(1.2f));
      drawText(g, p + L" IN USE BY ANOTHER APP", fSubBold.get(), rcLink,
               COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
    } else {
      fillRoundRect(g, rcLink, S(7.0f), COL_BG_CTRL, COL_BORDER_SUBTLE, S(1.1f));
      drawText(g, L"IDLE (COM PORT FREE FOR OTHER TOOLS)", fSubBold.get(), rcLink,
               COL_TEXT_SECONDARY, Gdiplus::StringAlignmentCenter);
    }
  }
  hy += S(46.0f);

  // Row 3: Prominent 3-Page Navigation Bar
  {
    const float tabH   = S(46.0f);
    const float tabGap = S(12.0f);
    const float tabW   = (hdrW - tabGap * 2.0f) / 3.0f;

    auto renderPageTab = [&](int pageIdx, const std::wstring &title) {
      Gdiplus::RectF rc(marginX + (float)pageIdx * (tabW + tabGap), hy, tabW, tabH);
      const bool active = (g_app.activePage == pageIdx);
      fillRoundRect(g, rc, S(9.0f),
                    active ? 0xFF1A2923 : COL_BG_CTRL,
                    active ? COL_EMERALD : COL_BORDER_CARD,
                    active ? S(1.8f) : S(1.1f));
      if (active) {
        Gdiplus::RectF bar(rc.X + S(16), rc.Y + rc.Height - S(4.5f), rc.Width - S(32), S(3.5f));
        fillRoundRect(g, bar, S(2.0f), COL_EMERALD);
      }
      drawText(g, title, fTabHdr.get(), rc, active ? COL_TEXT_PRIMARY : COL_TEXT_SECONDARY,
               Gdiplus::StringAlignmentCenter);
      registerHit(rc, true, [pageIdx]() {
        if (g_app.activePage != pageIdx) {
          g_app.hexEditing      = false;
          g_app.r1Editing       = false;
          g_app.r2Editing       = false;
          if (g_app.fastInitEditing) {
            g_app.fastInitEditing = false;
            commitFastInitPinsEdit(false);
          }
          g_app.activePage = pageIdx;
          g_app.scrollY    = 0.0f;
          if (pageIdx == 2) {
            g_app.j2534Status     = j2534::queryStatus();
            g_app.dpduDraft       = j2534::loadDpduConfig();
            g_app.fastInitEditBuf = utf8ToWide(g_app.dpduDraft.fast_init_pins.c_str());
          }
          InvalidateRect(g_app.hwnd, nullptr, FALSE);
        }
      });
    };

    renderPageTab(0, L"1. DONGLE LEDS & TOOLS");
    renderPageTab(1, L"2. VEHICLE FEATURES");
    renderPageTab(2, L"3. DRIVERS, TECH2WIN & FIRMWARE");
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
             Gdiplus::RectF(marginX, fy, hdrW - S(275), footerH), g_app.statusColor);
    drawText(g, L"UI Font: " + g_app.loadedFontName + L" (System)", fSub.get(),
             Gdiplus::RectF(marginX + hdrW - S(270), fy, S(270), footerH),
             COL_TEXT_MUTED, Gdiplus::StringAlignmentFar);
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
  BOOL dark = TRUE;
  if (FAILED(DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark)))) {
    DwmSetWindowAttribute(hwnd, 19, &dark, sizeof(dark));
  }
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
  wcscpy_s(nid.szTip, L"Gunk Dongle Studio v2.1.0 — Sanderson Tech LLC");

  if (add && !g_app.trayIconAdded) {
    if (Shell_NotifyIconW(NIM_ADD, &nid)) {
      g_app.trayIconAdded = true;
    }
  } else if (!add && g_app.trayIconAdded) {
    Shell_NotifyIconW(NIM_DELETE, &nid);
    g_app.trayIconAdded = false;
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

LRESULT CALLBACK StudioWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (g_wmActivateInstance != 0 && msg == g_wmActivateInstance) {
    restoreStudioWindow(hwnd);
    setStatus(L"Focused existing Gunk Dongle Studio v2.1.0 window.", COL_TEAL);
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

      if (g_app.screenshotPath.empty()) {
        startJ2534YieldWatcher(hwnd);
      }

      g_app.j2534Status     = j2534::queryStatus();
      g_app.dpduDraft       = j2534::loadDpduConfig();
      g_app.fastInitEditBuf = utf8ToWide(g_app.dpduDraft.fast_init_pins.c_str());
      refreshPortsList(true);
      if (g_app.selectedPortIdx >= 0 && g_app.ports[(size_t)g_app.selectedPortIdx].is_vid_303a) {
        connectSelectedPort(false);
      }
      SetTimer(hwnd, TIMER_TELEM_POLL, 600, nullptr);

      if (g_app.initScrollLogical > 0.0f) {
        g_app.scrollY = S(g_app.initScrollLogical);
      }
      if (!g_app.screenshotPath.empty()) {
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
      }
      return 0;
    }

    case WM_ACTIVATEAPP: {
      if (!g_app.screenshotPath.empty()) return 0;
      if (wp == FALSE) {
        handleWindowUnfocusYield();
      } else {
        handleWindowFocusResume();
      }
      return 0;
    }

    case WM_SIZE: {
      if (wp == SIZE_MINIMIZED && g_app.screenshotPath.empty()) {
        handleWindowUnfocusYield();
        if (g_app.minToTray) {
          ensureTrayIcon(hwnd, true);
          ShowWindow(hwnd, SW_HIDE);
        }
      } else if (wp == SIZE_RESTORED && g_app.screenshotPath.empty()) {
        handleWindowFocusResume();
      }
      return 0;
    }

    case WM_DEVICECHANGE: {
      if ((wp == DBT_DEVNODES_CHANGED || wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEREMOVECOMPLETE) &&
          !g_app.busyWorker.load() && !g_app.flashRunning && !g_app.j2534Testing) {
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
      return TRUE;
    }

    case WM_APP_TRAY_ICON: {
      if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) {
        restoreStudioWindow(hwnd);
      } else if (lp == WM_RBUTTONUP) {
        POINT pt = {};
        GetCursorPos(&pt);
        HMENU hMenu = CreatePopupMenu();
        AppendMenuW(hMenu, MF_STRING, 4001, L"Open Gunk Dongle Studio v2.1.0");
        AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(hMenu, MF_STRING, 4002, L"Exit");
        SetForegroundWindow(hwnd);
        int cmd = (int)TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
        DestroyMenu(hMenu);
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

    case WM_MOUSEMOVE: {
      const float mx = (float)GET_X_LPARAM(lp);
      const float my = (float)GET_Y_LPARAM(lp);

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
        InvalidateRect(hwnd, nullptr, FALSE);
      }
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
          auto cb = it->onClick;
          if (cb) cb();
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        }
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
      if (g_app.draggingSlider || g_app.draggingScroll) {
        g_app.draggingSlider = false;
        g_app.draggingScroll = false;
        ReleaseCapture();
      }
      return 0;
    }

    case WM_MOUSEWHEEL: {
      int delta = GET_WHEEL_DELTA_WPARAM(wp);
      g_app.scrollY = std::clamp(g_app.scrollY - ((float)delta / 120.0f) * S(72.0f),
                                 0.0f, g_app.maxScrollY);
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }

    case WM_KEYDOWN: {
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

      if (g_app.hexEditing) {
        if (wp == VK_RETURN) {
          g_app.hexEditing = false;
          applyHexInputToIdleRgb(true);
          return 0;
        }
        if (wp == VK_ESCAPE) {
          g_app.hexEditing = false;
          g_app.hexEditBuf = formatHexRgb(g_app.ledDraft.idle_rgb);
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        }
        if (wp == VK_BACK) {
          if (!g_app.hexEditBuf.empty()) g_app.hexEditBuf.pop_back();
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
                if (!hex.empty()) g_app.hexEditBuf = hex;
                GlobalUnlock(hData);
              }
            }
            CloseClipboard();
          }
          if (g_app.hexEditBuf.size() == 6U) applyHexInputToIdleRgb(true);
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
      if (g_app.hexEditing) {
        wchar_t c = (wchar_t)towupper((wint_t)wp);
        if ((c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'F')) {
          if (g_app.hexEditBuf.size() >= 6U) g_app.hexEditBuf.clear();
          g_app.hexEditBuf.push_back(c);
          if (g_app.hexEditBuf.size() == 6U) {
            applyHexInputToIdleRgb(true);
          }
          InvalidateRect(hwnd, nullptr, FALSE);
        }
      }
      return 0;
    }

    case WM_TIMER: {
      if (wp == TIMER_TELEM_POLL) {
        if (g_app.isConnected && !g_app.busyWorker.load()) {
          GunkHelloInfoRsp h = {};
          GunkDongTelemetryRsp t = {};
          if (g_app.session.pollTelemetry(&h, &t)) {
            g_app.hello = h;
            g_app.telem = t;
            InvalidateRect(hwnd, nullptr, FALSE);
          } else {
            g_app.isConnected = false;
            setStatus(L"USB-C connection lost — Gunk Dongle unplugged or reset.", COL_AMBER);
          }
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

    case WM_APP_YIELDED_J2534: {
      g_app.isConnected = false;
      g_app.yieldState  = YIELD_TO_J2534;
      setStatus(L"YIELDED TO J2534 DRIVER — Released COM port in <25 ms for external J2534 Pass-Thru tool. Click CONNECT to resume.", COL_AMBER);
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

    case WM_DESTROY: {
      KillTimer(hwnd, TIMER_TELEM_POLL);
      ensureTrayIcon(hwnd, false);
      stopJ2534YieldWatcher();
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

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nCmdShow) {
  int argc = 0;
  LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  bool silentSetupFlag = false;

  if (argv && argc >= 2) {
    for (int i = 1; i < argc; ++i) {
      if (_wcsicmp(argv[i], L"/S") == 0 || _wcsicmp(argv[i], L"/silent") == 0 || _wcsicmp(argv[i], L"/quiet") == 0) {
        silentSetupFlag = true;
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
      if (_wcsicmp(argv[i], L"--selftest") == 0) {
        std::wstring comArg = (i + 1 < argc) ? argv[i + 1] : L"AUTO";
        int rc = runCliSelfTest(comArg);
        LocalFree(argv);
        return rc;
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
        g_app.activePage = std::clamp(pg - 1, 0, 2);
      } else if (_wcsicmp(argv[i], L"--expand-proto") == 0) {
        g_app.protoExpanded = true;
      } else if (_wcsicmp(argv[i], L"--scroll") == 0 && (i + 1 < argc)) {
        g_app.initScrollLogical = (float)_wtof(argv[++i]);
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
        int ans = MessageBoxW(
            nullptr,
            L"Gunk Dongle Suite v2.1.0 installed successfully!\n\n"
            L"• App: C:\\Program Files (x86)\\Sanderson Tech\\Gunk Dongle Studio\\GunkDongleStudio.exe\n"
            L"• Drivers: C:\\ProgramData\\GunkDongle\\ (GunkDongleJ2534.dll + GunkDongleDPDU.dll)\n"
            L"• Shortcuts: Start Menu & Desktop\n\n"
            L"Launch Gunk Dongle Studio v2.1.0 now?",
            L"Gunk Dongle Suite v2.1.0 Setup",
            MB_ICONINFORMATION | MB_YESNO);
        if (ans == IDYES) {
          ShellExecuteW(nullptr, L"open", j2534::kAppExePathW, nullptr, j2534::kAppInstallDirW, SW_SHOWNORMAL);
        }
      } else {
        MessageBoxW(nullptr, msg.c_str(), L"Gunk Dongle Suite v2.1.0 Setup", MB_ICONERROR | MB_OK);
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
  RECT wr = {0, 0, (LONG)(1340.0f * sc), (LONG)(960.0f * sc)};
  AdjustWindowRectEx(&wr, WS_OVERLAPPEDWINDOW, FALSE, 0);
  int initW = wr.right - wr.left;
  int initH = wr.bottom - wr.top;
  RECT workArea = {};
  if (g_app.screenshotPath.empty() && SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0)) {
    initW = std::min<int>(initW, (int)(workArea.right - workArea.left));
    initH = std::min<int>(initH, (int)(workArea.bottom - workArea.top));
  }

  HWND hwnd = CreateWindowExW(
      0, wc.lpszClassName,
      L"Gunk Dongle Studio v2.1.0  —  Sanderson Tech LLC",
      WS_OVERLAPPEDWINDOW,
      CW_USEDEFAULT, CW_USEDEFAULT, initW, initH,
      nullptr, nullptr, hInst, nullptr);

  ShowWindow(hwnd, g_app.screenshotPath.empty() ? nCmdShow : SW_SHOWNOACTIVATE);
  UpdateWindow(hwnd);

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
