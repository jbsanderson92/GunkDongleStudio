/*
 * GunkDongleStudio(TM) & Gunk68K(TM) v3.0.0 - Owner-Drawn Win32 / DWM Dark UI System
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Eliminates inconsistent OS-gray Win32 controls, classic white popup menus, and light MessageBoxW:
 *   - DwmSetWindowAttribute(DWMWA_USE_IMMERSIVE_DARK_MODE = 20) + Win11 caption/border color sync
 *   - True BS_OWNERDRAW / WM_DRAWITEM Win32 child buttons with TrackMouseEvent hover & disabled lock states
 *   - Owner-drawn MF_OWNERDRAW / WM_MEASUREITEM / WM_DRAWITEM popup dropdown menus
 *   - Themed Modal Dialog replacement for MessageBoxW
 *   - Diagnostic Blue (#0A58CA -> #06357A) GUNK / 68K Square Badge & 4-Bar BLE RSSI Vector Renderer
 */
#pragma once

#include "studio_theme_v246.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

namespace gd_studio {
namespace ownerdraw_ui {

enum OwnerBtnRole : int {
  OBTN_NEUTRAL  = 0,
  OBTN_EMERALD  = 1,
  OBTN_BLUE     = 2,
  OBTN_CYAN     = 3,
  OBTN_AMBER    = 4,
  OBTN_DANGER   = 5,
};

inline void applyImmersiveDarkWindowChrome(HWND hWnd) {
  if (!hWnd || !IsWindow(hWnd)) return;
  const BOOL dark = theme_v246::isStudioThemeLight() ? FALSE : TRUE;
  // Attribute 20 (Win10 20H1+ / Win11) and fallback Attribute 19 (older Win10)
  if (FAILED(DwmSetWindowAttribute(hWnd, 20, &dark, sizeof(dark)))) {
    (void)DwmSetWindowAttribute(hWnd, 19, &dark, sizeof(dark));
  }
  // Win11 DWMWA_BORDER_COLOR (34), DWMWA_CAPTION_COLOR (35), DWMWA_TEXT_COLOR (36)
  const COLORREF capCol = theme_v246::argbToColorRef(theme_v246::g_active.bg_header);
  const COLORREF bdrCol = theme_v246::argbToColorRef(theme_v246::g_active.border_card);
  const COLORREF txtCol = theme_v246::argbToColorRef(theme_v246::g_active.text_primary);
  (void)DwmSetWindowAttribute(hWnd, 35, &capCol, sizeof(capCol));
  (void)DwmSetWindowAttribute(hWnd, 34, &bdrCol, sizeof(bdrCol));
  (void)DwmSetWindowAttribute(hWnd, 36, &txtCol, sizeof(txtCol));
}

inline void addRoundedPath(Gdiplus::GraphicsPath &p, const Gdiplus::RectF &rc, float rad) {
  const float d = std::min({rad * 2.0f, rc.Width, rc.Height});
  if (d <= 1.0f) {
    p.AddRectangle(rc);
    return;
  }
  p.AddArc(rc.X, rc.Y, d, d, 180.0f, 90.0f);
  p.AddArc(rc.X + rc.Width - d, rc.Y, d, d, 270.0f, 90.0f);
  p.AddArc(rc.X + rc.Width - d, rc.Y + rc.Height - d, d, d, 0.0f, 90.0f);
  p.AddArc(rc.X, rc.Y + rc.Height - d, d, d, 90.0f, 90.0f);
  p.CloseFigure();
}

// Subclass for Win32 BS_OWNERDRAW buttons so WM_MOUSEMOVE / WM_MOUSELEAVE trigger crisp hover repaints
struct OwnerBtnState {
  WNDPROC      origProc = nullptr;
  OwnerBtnRole role     = OBTN_NEUTRAL;
  bool         hovered  = false;
  bool         tracking = false;
};

inline LRESULT CALLBACK OwnerBtnSubclassProc(HWND hBtn, UINT msg, WPARAM wp, LPARAM lp) {
  auto *st = reinterpret_cast<OwnerBtnState *>(GetPropW(hBtn, L"GD_OWNER_BTN_ST"));
  if (!st) return DefWindowProcW(hBtn, msg, wp, lp);

  switch (msg) {
    case WM_MOUSEMOVE:
      if (!st->tracking) {
        TRACKMOUSEEVENT tme{};
        tme.cbSize    = sizeof(tme);
        tme.dwFlags   = TME_LEAVE;
        tme.hwndTrack = hBtn;
        TrackMouseEvent(&tme);
        st->tracking = true;
      }
      if (!st->hovered) {
        st->hovered = true;
        InvalidateRect(hBtn, nullptr, FALSE);
      }
      break;
    case WM_MOUSELEAVE:
      st->tracking = false;
      if (st->hovered) {
        st->hovered = false;
        InvalidateRect(hBtn, nullptr, FALSE);
      }
      break;
    case WM_ENABLE:
      InvalidateRect(hBtn, nullptr, FALSE);
      break;
    case WM_NCDESTROY: {
      WNDPROC orig = st->origProc;
      RemovePropW(hBtn, L"GD_OWNER_BTN_ST");
      delete st;
      return CallWindowProcW(orig, hBtn, msg, wp, lp);
    }
  }
  return CallWindowProcW(st->origProc, hBtn, msg, wp, lp);
}

inline HWND createOwnerDrawnButton(HWND hParent, int ctrlId, const wchar_t *label,
                                   int x, int y, int w, int h, OwnerBtnRole role = OBTN_NEUTRAL,
                                   bool enabled = true) {
  HWND hBtn = CreateWindowExW(
      0, L"BUTTON", label ? label : L"",
      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW | (enabled ? 0 : WS_DISABLED),
      x, y, w, h, hParent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ctrlId)),
      GetModuleHandleW(nullptr), nullptr);
  if (hBtn) {
    auto *st     = new OwnerBtnState();
    st->role     = role;
    st->origProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(hBtn, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(OwnerBtnSubclassProc)));
    SetPropW(hBtn, L"GD_OWNER_BTN_ST", reinterpret_cast<HANDLE>(st));
  }
  return hBtn;
}

inline void paintOwnerDrawnButtonItem(const DRAWITEMSTRUCT *dis, float dpiScale = 1.0f) {
  if (!dis || dis->CtlType != ODT_BUTTON) return;
  const auto &pal = theme_v246::g_active;
  auto *st = reinterpret_cast<OwnerBtnState *>(GetPropW(dis->hwndItem, L"GD_OWNER_BTN_ST"));
  const OwnerBtnRole role = st ? st->role : OBTN_NEUTRAL;
  const bool hovered      = st && st->hovered;
  const bool enabled      = (dis->itemState & ODS_DISABLED) == 0;
  const bool pressed      = (dis->itemState & ODS_SELECTED) != 0;

  Gdiplus::ARGB bg  = pal.bg_ctrl_hover;
  Gdiplus::ARGB bdr = pal.border_card;
  Gdiplus::ARGB fg  = pal.text_primary;
  switch (role) {
    case OBTN_EMERALD: bg = pal.emerald_dark;   bdr = pal.emerald;   break;
    case OBTN_BLUE:    bg = pal.diag_blue_dark; bdr = pal.diag_blue; break;
    case OBTN_CYAN:    bg = pal.cyan_bg;        bdr = pal.cyan;      break;
    case OBTN_AMBER:   bg = pal.amber_bg;       bdr = pal.amber;     fg = pal.is_light ? pal.text_primary : pal.amber; break;
    case OBTN_DANGER:  bg = pal.danger_bg;      bdr = pal.danger;    fg = pal.is_light ? pal.text_primary : pal.danger; break;
    default:           bg = pal.bg_ctrl;        bdr = pal.border_card; break;
  }

  if (!enabled) {
    bg  = pal.bg_disabled;
    bdr = pal.border_disabled;
    fg  = pal.text_disabled;
  } else if (pressed) {
    bg = theme_v246::computeHoveredFill(bg, !pal.is_light);
  } else if (hovered) {
    bg = theme_v246::computeHoveredFill(bg, pal.is_light);
  }

  const int w = std::max<int>(1, dis->rcItem.right - dis->rcItem.left);
  const int h = std::max<int>(1, dis->rcItem.bottom - dis->rcItem.top);
  Gdiplus::Bitmap back(w, h, PixelFormat32bppARGB);
  {
    Gdiplus::Graphics g(&back);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
    Gdiplus::SolidBrush clearBr((Gdiplus::Color(pal.bg_modal)));
    g.FillRectangle(&clearBr, 0, 0, w, h);

    Gdiplus::RectF rc(1.0f, 1.0f, static_cast<float>(w) - 2.0f, static_cast<float>(h) - 2.0f);
    Gdiplus::GraphicsPath path;
    addRoundedPath(path, rc, 7.0f * dpiScale);
    Gdiplus::SolidBrush fillBr((Gdiplus::Color(bg)));
    g.FillPath(&fillBr, &path);
    Gdiplus::Pen pen((Gdiplus::Color(bdr)), (hovered && enabled) ? (1.8f * dpiScale) : (1.3f * dpiScale));
    g.DrawPath(&pen, &path);

    wchar_t txt[256]{};
    GetWindowTextW(dis->hwndItem, txt, 255);
    Gdiplus::FontFamily fam(L"Segoe UI");
    Gdiplus::Font fnt(&fam, 14.5f * dpiScale, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush txtBr((Gdiplus::Color(fg)));
    Gdiplus::StringFormat fmt;
    fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
    fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    g.DrawString(txt, -1, &fnt, rc, &fmt, &txtBr);
  }
  Gdiplus::Graphics gOut(dis->hDC);
  gOut.DrawImage(&back, static_cast<INT>(dis->rcItem.left), static_cast<INT>(dis->rcItem.top));
}

// ============================================================================
// Vector Badge: Blue Square "GUNK / 68K" Launcher Tile + 4-Bar BLE Signal Meter
// ============================================================================
inline void drawGunk68kBlueTileBadge(Gdiplus::Graphics &g, const Gdiplus::RectF &rc) {
  Gdiplus::GraphicsPath sq;
  addRoundedPath(sq, rc, std::min(rc.Width, rc.Height) * 0.22f);
  Gdiplus::LinearGradientBrush grad(
      Gdiplus::PointF(rc.X, rc.Y),
      Gdiplus::PointF(rc.X, rc.Y + rc.Height),
      Gdiplus::Color(0xFF0A58CAUL),
      Gdiplus::Color(0xFF06357AUL));
  g.FillPath(&grad, &sq);
  Gdiplus::Pen bdr((Gdiplus::Color(0xFF60A5FAUL)), std::max(1.0f, rc.Width * 0.045f));
  g.DrawPath(&bdr, &sq);

  Gdiplus::FontFamily fam(L"Bahnschrift");
  Gdiplus::FontFamily fallback(L"Segoe UI");
  const Gdiplus::FontFamily *useFam = fam.IsAvailable() ? &fam : &fallback;

  Gdiplus::Font fTop(useFam, std::max(6.5f, rc.Height * 0.23f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
  Gdiplus::Font fBot(useFam, std::max(9.0f, rc.Height * 0.42f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
  fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

  Gdiplus::SolidBrush topBr((Gdiplus::Color(0xFFDCEEFFUL)));
  Gdiplus::SolidBrush botBr((Gdiplus::Color(0xFFFFFFFFUL)));
  g.DrawString(L"GUNK", -1, &fTop, Gdiplus::RectF(rc.X, rc.Y + rc.Height * 0.05f, rc.Width, rc.Height * 0.34f), &fmt, &topBr);
  g.DrawString(L"68K",  -1, &fBot, Gdiplus::RectF(rc.X, rc.Y + rc.Height * 0.36f, rc.Width, rc.Height * 0.58f), &fmt, &botBr);
}

inline void drawBleSignalBars(Gdiplus::Graphics &g, const Gdiplus::RectF &rc, int bars0To4,
                              Gdiplus::ARGB activeCol, Gdiplus::ARGB dimCol) {
  const float gap  = std::max(1.5f, rc.Width * 0.08f);
  const float barW = (rc.Width - gap * 3.0f) / 4.0f;
  for (int i = 0; i < 4; ++i) {
    const float hFrac = 0.34f + 0.22f * static_cast<float>(i);
    const float bh    = rc.Height * hFrac;
    const float bx    = rc.X + static_cast<float>(i) * (barW + gap);
    const float by    = rc.Y + rc.Height - bh;
    Gdiplus::SolidBrush br((Gdiplus::Color((i < bars0To4) ? activeCol : dimCol)));
    g.FillRectangle(&br, bx, by, barW, bh);
  }
}

// ============================================================================
// Owner-Drawn Dark Popup Menu (Replaces Classic White Win32 TrackPopupMenu)
// ============================================================================
struct ThemedMenuItem {
  int          id      = 0;
  std::wstring label;
  bool         checked = false;
  bool         enabled = true;
};

struct ThemedMenuCtx {
  std::vector<ThemedMenuItem> items;
  float                       scale = 1.0f;
};

inline int showThemedPopupMenu(HWND hOwner, int clientAnchorX, int clientAnchorY,
                               const std::vector<ThemedMenuItem> &items, float dpiScale = 1.0f) {
  if (!hOwner || items.empty()) return 0;

  static bool s_reg = false;
  static const wchar_t *kPopupCls = L"GdThemedPopupHostWnd";
  if (!s_reg) {
    WNDCLASSEXW wc{};
    wc.cbSize      = sizeof(wc);
    wc.lpfnWndProc = [](HWND hw, UINT m, WPARAM wp, LPARAM lp) -> LRESULT {
      auto *ctx = reinterpret_cast<ThemedMenuCtx *>(GetWindowLongPtrW(hw, GWLP_USERDATA));
      if (m == WM_NCCREATE) {
        auto *cs = reinterpret_cast<CREATESTRUCTW *>(lp);
        SetWindowLongPtrW(hw, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
      }
      if (m == WM_MEASUREITEM && ctx) {
        auto *mis = reinterpret_cast<MEASUREITEMSTRUCT *>(lp);
        if (mis && mis->CtlType == ODT_MENU) {
          const size_t idx = static_cast<size_t>(mis->itemData);
          const size_t chars = (idx < ctx->items.size()) ? ctx->items[idx].label.size() : 20U;
          mis->itemWidth  = static_cast<UINT>(std::clamp<float>((static_cast<float>(chars) * 8.4f + 56.0f) * ctx->scale,
                                                                210.0f * ctx->scale, 560.0f * ctx->scale));
          mis->itemHeight = static_cast<UINT>(34.0f * ctx->scale);
          return TRUE;
        }
      }
      if (m == WM_DRAWITEM && ctx) {
        auto *dis = reinterpret_cast<DRAWITEMSTRUCT *>(lp);
        if (dis && dis->CtlType == ODT_MENU) {
          const auto &pal  = theme_v246::g_active;
          const size_t idx = static_cast<size_t>(dis->itemData);
          const bool sel   = (dis->itemState & ODS_SELECTED) != 0;
          const bool disab = (dis->itemState & (ODS_DISABLED | ODS_GRAYED)) != 0;

          const int w = std::max<int>(1, dis->rcItem.right - dis->rcItem.left);
          const int h = std::max<int>(1, dis->rcItem.bottom - dis->rcItem.top);
          Gdiplus::Bitmap bmp(w, h, PixelFormat32bppARGB);
          {
            Gdiplus::Graphics g(&bmp);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
            const Gdiplus::ARGB bg = (sel && !disab) ? pal.diag_blue_dark : pal.bg_card;
            Gdiplus::SolidBrush bBr((Gdiplus::Color(bg)));
            g.FillRectangle(&bBr, 0, 0, w, h);

            if (idx < ctx->items.size()) {
              const auto &it = ctx->items[idx];
              Gdiplus::FontFamily fam(L"Segoe UI");
              Gdiplus::Font fnt(&fam, 14.0f * ctx->scale,
                                it.checked ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                                Gdiplus::UnitPixel);
              if (it.checked) {
                Gdiplus::SolidBrush chkBr((Gdiplus::Color(pal.emerald)));
                g.FillRectangle(&chkBr, 4.0f * ctx->scale, 6.0f * ctx->scale, 4.0f * ctx->scale, h - 12.0f * ctx->scale);
              }
              const Gdiplus::ARGB fg = disab ? pal.text_disabled
                                             : ((sel && !pal.is_light) ? 0xFFFFFFFFUL : pal.text_primary);
              Gdiplus::SolidBrush tBr((Gdiplus::Color(fg)));
              Gdiplus::StringFormat fmt;
              fmt.SetAlignment(Gdiplus::StringAlignmentNear);
              fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
              fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
              const std::wstring disp = (it.checked ? L"\u2713  " : L"    ") + it.label;
              g.DrawString(disp.c_str(), -1, &fnt,
                           Gdiplus::RectF(10.0f * ctx->scale, 0.0f, w - 18.0f * ctx->scale, static_cast<float>(h)),
                           &fmt, &tBr);
            }
          }
          Gdiplus::Graphics gOut(dis->hDC);
          gOut.DrawImage(&bmp, static_cast<INT>(dis->rcItem.left), static_cast<INT>(dis->rcItem.top));
          return TRUE;
        }
      }
      return DefWindowProcW(hw, m, wp, lp);
    };
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.lpszClassName = kPopupCls;
    RegisterClassExW(&wc);
    s_reg = true;
  }

  ThemedMenuCtx ctx{items, dpiScale};
  HWND hHost = CreateWindowExW(0, kPopupCls, L"", WS_POPUP, 0, 0, 1, 1,
                               hOwner, nullptr, GetModuleHandleW(nullptr), &ctx);
  HMENU hMenu = CreatePopupMenu();
  MENUINFO mi{};
  mi.cbSize  = sizeof(mi);
  mi.fMask   = MIM_BACKGROUND;
  HBRUSH hBg = CreateSolidBrush(theme_v246::argbToColorRef(theme_v246::g_active.bg_card));
  mi.hbrBack = hBg;
  SetMenuInfo(hMenu, &mi);

  for (size_t i = 0; i < items.size(); ++i) {
    UINT fl = MF_OWNERDRAW | (items[i].enabled ? 0U : (MF_DISABLED | MF_GRAYED));
    AppendMenuW(hMenu, fl, static_cast<UINT_PTR>(items[i].id), reinterpret_cast<LPCWSTR>(i));
  }

  POINT pt{clientAnchorX, clientAnchorY};
  ClientToScreen(hOwner, &pt);
  const int chosen = static_cast<int>(
      TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                     pt.x, pt.y, 0, hHost ? hHost : hOwner, nullptr));
  DestroyMenu(hMenu);
  DeleteObject(hBg);
  if (hHost) DestroyWindow(hHost);
  return chosen;
}

// ============================================================================
// Owner-Drawn Dark Modal Dialog (Replaces Classic OS-Gray MessageBoxW)
// ============================================================================
struct ThemedModalButtonSpec {
  int          resultId = IDOK;
  std::wstring label;
  OwnerBtnRole role     = OBTN_NEUTRAL;
};

struct ThemedModalState {
  std::wstring                       title;
  std::wstring                       body;
  std::vector<ThemedModalButtonSpec> buttons;
  float                              scale  = 1.0f;
  int                                result = IDCANCEL;
  bool                               closed = false;
};

inline int showThemedModalDialog(HWND hOwner,
                                 const std::wstring &title,
                                 const std::wstring &body,
                                 const std::vector<ThemedModalButtonSpec> &buttons,
                                 float dpiScale = 1.0f) {
  static bool s_reg = false;
  static const wchar_t *kDlgCls = L"GdThemedModalDialogWnd";
  if (!s_reg) {
    WNDCLASSEXW wc{};
    wc.cbSize      = sizeof(wc);
    wc.style       = CS_HREDRAW | CS_VREDRAW;
    wc.hInstance   = GetModuleHandleW(nullptr);
    wc.hCursor     = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = kDlgCls;
    wc.lpfnWndProc = [](HWND hw, UINT m, WPARAM wp, LPARAM lp) -> LRESULT {
      auto *st = reinterpret_cast<ThemedModalState *>(GetWindowLongPtrW(hw, GWLP_USERDATA));
      switch (m) {
        case WM_NCCREATE: {
          auto *cs = reinterpret_cast<CREATESTRUCTW *>(lp);
          SetWindowLongPtrW(hw, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
          return TRUE;
        }
        case WM_CREATE:
          applyImmersiveDarkWindowChrome(hw);
          if (st) {
            RECT rc{};
            GetClientRect(hw, &rc);
            const int cw   = rc.right - rc.left;
            const int ch   = rc.bottom - rc.top;
            const int pad  = static_cast<int>(20.0f * st->scale);
            const int gap  = static_cast<int>(10.0f * st->scale);
            const int btnH = static_cast<int>(42.0f * st->scale);
            const int cnt  = std::max<int>(1, static_cast<int>(st->buttons.size()));
            const int btnW = (cw - pad * 2 - gap * (cnt - 1)) / cnt;
            const int btnY = ch - pad - btnH;
            for (int i = 0; i < cnt; ++i) {
              createOwnerDrawnButton(hw, st->buttons[i].resultId, st->buttons[i].label.c_str(),
                                     pad + i * (btnW + gap), btnY, btnW, btnH, st->buttons[i].role, true);
            }
          }
          return 0;
        case WM_ERASEBKGND:
          return 1;
        case WM_DRAWITEM:
          paintOwnerDrawnButtonItem(reinterpret_cast<const DRAWITEMSTRUCT *>(lp), st ? st->scale : 1.0f);
          return TRUE;
        case WM_COMMAND:
          if (st && HIWORD(wp) == BN_CLICKED) {
            st->result = LOWORD(wp);
            st->closed = true;
            DestroyWindow(hw);
            return 0;
          }
          break;
        case WM_KEYDOWN:
          if (st && wp == VK_ESCAPE) {
            st->result = IDCANCEL;
            st->closed = true;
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

            Gdiplus::RectF cardRc(16.0f * s, 14.0f * s, w - 32.0f * s, h - 84.0f * s);
            Gdiplus::GraphicsPath cp;
            addRoundedPath(cp, cardRc, 10.0f * s);
            Gdiplus::SolidBrush cardBr((Gdiplus::Color(pal.bg_card)));
            g.FillPath(&cardBr, &cp);
            Gdiplus::Pen cardPen((Gdiplus::Color(pal.border_card)), 1.3f * s);
            g.DrawPath(&cardPen, &cp);

            if (st) {
              Gdiplus::FontFamily fam(L"Segoe UI");
              Gdiplus::Font fHdr(&fam, 16.5f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
              Gdiplus::Font fBody(&fam, 14.0f * s, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
              Gdiplus::SolidBrush hBr((Gdiplus::Color(pal.emerald)));
              Gdiplus::SolidBrush bBr((Gdiplus::Color(pal.text_primary)));
              g.DrawString(st->title.c_str(), -1, &fHdr,
                           Gdiplus::RectF(cardRc.X + 16.0f * s, cardRc.Y + 12.0f * s, cardRc.Width - 32.0f * s, 28.0f * s),
                           nullptr, &hBr);
              g.DrawString(st->body.c_str(), -1, &fBody,
                           Gdiplus::RectF(cardRc.X + 16.0f * s, cardRc.Y + 44.0f * s, cardRc.Width - 32.0f * s, cardRc.Height - 56.0f * s),
                           nullptr, &bBr);
            }
          }
          Gdiplus::Graphics gOut(hdc);
          gOut.DrawImage(&bmp, 0, 0);
          EndPaint(hw, &ps);
          return 0;
        }
        case WM_CLOSE:
          if (st) {
            st->result = IDCANCEL;
            st->closed = true;
          }
          DestroyWindow(hw);
          return 0;
      }
      return DefWindowProcW(hw, m, wp, lp);
    };
    RegisterClassExW(&wc);
    s_reg = true;
  }

  size_t lineCnt = 2U;
  for (wchar_t c : body) {
    if (c == L'\n') ++lineCnt;
  }
  const int dlgW = static_cast<int>(640.0f * dpiScale);
  const int dlgH = static_cast<int>(std::clamp<float>((165.0f + static_cast<float>(lineCnt) * 21.0f) * dpiScale,
                                                      260.0f * dpiScale, 560.0f * dpiScale));

  int x = CW_USEDEFAULT, y = CW_USEDEFAULT;
  if (hOwner && IsWindow(hOwner)) {
    RECT ro{};
    GetWindowRect(hOwner, &ro);
    x = ro.left + ((ro.right - ro.left) - dlgW) / 2;
    y = ro.top + ((ro.bottom - ro.top) - dlgH) / 2;
  }

  ThemedModalState st{title, body, buttons, dpiScale, IDCANCEL, false};
  if (hOwner && IsWindow(hOwner)) EnableWindow(hOwner, FALSE);

  HWND hDlg = CreateWindowExW(
      WS_EX_DLGMODALFRAME, kDlgCls, title.c_str(),
      WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
      x, y, dlgW, dlgH, hOwner, nullptr, GetModuleHandleW(nullptr), &st);
  if (!hDlg) {
    if (hOwner && IsWindow(hOwner)) EnableWindow(hOwner, TRUE);
    return IDCANCEL;
  }

  MSG msg{};
  while (!st.closed && GetMessageW(&msg, nullptr, 0, 0) > 0) {
    if (!IsDialogMessageW(hDlg, &msg)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
  }
  if (hOwner && IsWindow(hOwner)) {
    EnableWindow(hOwner, TRUE);
    SetForegroundWindow(hOwner);
  }
  return st.result;
}

// ============================================================================
// Uniform Top-of-Tab "READ CAR" Lock Banner (Enforced Across All Vehicle Tabs)
// ============================================================================
inline float renderReadCarLockBanner(
    Gdiplus::Graphics &g,
    Gdiplus::Font *fBodyBold,
    Gdiplus::Font *fSub,
    float contentX,
    float y,
    float contentW,
    float scale,
    bool dongleConnected,
    bool busy,
    const std::function<int(const Gdiplus::RectF &, std::function<void()>)> &regHit,
    std::function<void()> onReadCarClick) {
  const auto &pal = theme_v246::g_active;
  const float h   = 62.0f * scale;
  Gdiplus::RectF rc(contentX, y, contentW, h);
  Gdiplus::GraphicsPath p;
  addRoundedPath(p, rc, 10.0f * scale);
  Gdiplus::SolidBrush fillBr((Gdiplus::Color(pal.amber_bg)));
  g.FillPath(&fillBr, &p);
  Gdiplus::Pen pen((Gdiplus::Color(pal.amber)), 1.5f * scale);
  g.DrawPath(&pen, &p);

  const float btnW = 178.0f * scale;
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(Gdiplus::StringAlignmentNear);
  fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

  Gdiplus::SolidBrush t1((Gdiplus::Color(pal.amber)));
  Gdiplus::SolidBrush t2((Gdiplus::Color(pal.text_primary)));
  g.DrawString(L"VEHICLE SESSION LOCKED \u2014 READ CAR REQUIRED", -1, fBodyBold,
               Gdiplus::RectF(contentX + 16.0f * scale, y + 7.0f * scale, contentW - btnW - 36.0f * scale, 24.0f * scale),
               &fmt, &t1);
  g.DrawString(L"Connect Dongle to Vehicle, Turn Key to ON, and Click READ CAR to Unlock Vehicle Tools", -1, fSub,
               Gdiplus::RectF(contentX + 16.0f * scale, y + 32.0f * scale, contentW - btnW - 36.0f * scale, 22.0f * scale),
               &fmt, &t2);

  Gdiplus::RectF rBtn(contentX + contentW - btnW - 14.0f * scale, y + 12.0f * scale, btnW, 38.0f * scale);
  const bool en  = dongleConnected && !busy;
  const bool hov = en && theme_v246::isCanvasRectHovered(rBtn, false);
  Gdiplus::ARGB bBg  = en ? (hov ? theme_v246::computeHoveredFill(pal.emerald_dark, pal.is_light) : pal.emerald_dark)
                          : pal.bg_disabled;
  Gdiplus::ARGB bBdr = en ? pal.emerald : pal.border_disabled;
  Gdiplus::ARGB bFg  = en ? pal.text_primary : pal.text_disabled;

  Gdiplus::GraphicsPath bp;
  addRoundedPath(bp, rBtn, 7.0f * scale);
  Gdiplus::SolidBrush bFill((Gdiplus::Color(bBg)));
  g.FillPath(&bFill, &bp);
  Gdiplus::Pen bPen((Gdiplus::Color(bBdr)), 1.3f * scale);
  g.DrawPath(&bPen, &bp);

  Gdiplus::StringFormat cfmt;
  cfmt.SetAlignment(Gdiplus::StringAlignmentCenter);
  cfmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  Gdiplus::SolidBrush bTxt((Gdiplus::Color(bFg)));
  g.DrawString(L"READ CAR", -1, fBodyBold, rBtn, &cfmt, &bTxt);

  if (en && regHit && onReadCarClick) {
    regHit(rBtn, std::move(onReadCarClick));
  }
  return h + 12.0f * scale;
}

} // namespace ownerdraw_ui
} // namespace gd_studio
