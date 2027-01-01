/*
 * GunkDongleStudio(TM) v3.0.0 - 5 Trademark-Clean Cockpit Themes (Default: True Black AMOLED)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>

namespace gd_studio {
namespace theme_v246 {

enum StudioThemeId : int {
  STUDIO_THEME_NIGHT_PANEL_GREEN   = 0,
  STUDIO_THEME_BLACKOUT_AMOLED     = 1, // Out-of-the-Box v3.0 Default!
  STUDIO_THEME_WORKSHOP_SLATE      = 2,
  STUDIO_THEME_ICE_BLOCK_NORDIC    = 3,
  STUDIO_THEME_SHOP_BAY_DAYLIGHT   = 4,
  STUDIO_THEME_COUNT               = 5
};

struct StudioPalette {
  const wchar_t *name;
  const wchar_t *short_name;
  bool           is_light;

  Gdiplus::ARGB bg_main;
  Gdiplus::ARGB bg_header;
  Gdiplus::ARGB bg_card;
  Gdiplus::ARGB bg_row_alt;
  Gdiplus::ARGB bg_ctrl;
  Gdiplus::ARGB bg_ctrl_hover;
  Gdiplus::ARGB bg_modal;
  Gdiplus::ARGB bg_viewport;
  Gdiplus::ARGB border_card;
  Gdiplus::ARGB border_subtle;

  Gdiplus::ARGB bg_disabled;
  Gdiplus::ARGB border_disabled;
  Gdiplus::ARGB text_disabled;
  Gdiplus::ARGB bg_tab_active;
  Gdiplus::ARGB scroll_track;
  Gdiplus::ARGB scroll_thumb;

  Gdiplus::ARGB text_primary;
  Gdiplus::ARGB text_secondary;
  Gdiplus::ARGB text_muted;

  Gdiplus::ARGB emerald;
  Gdiplus::ARGB emerald_dark;
  Gdiplus::ARGB emerald_bg;
  Gdiplus::ARGB teal;
  Gdiplus::ARGB cyan;
  Gdiplus::ARGB cyan_bg;
  Gdiplus::ARGB amber;
  Gdiplus::ARGB amber_bg;
  Gdiplus::ARGB danger;
  Gdiplus::ARGB danger_bg;

  Gdiplus::ARGB diag_blue;
  Gdiplus::ARGB diag_blue_dark;
  Gdiplus::ARGB diag_blue_bg;
};

static constexpr StudioPalette kStudioThemes[STUDIO_THEME_COUNT] = {
  // 0: Night Panel Green (#07110B cockpit + #2EE86E phosphor-green & #F59E0B amber)
  {
    L"Night Panel Green", L"Night Panel", false,
    0xFF07110B, 0xFF0A1710, 0xFF0D1E14, 0xFF0A1810, 0xFF08140D, 0xFF153020, 0xFF09160E, 0xFF050D08,
    0xFF1E3E2A, 0xFF162E1F,
    0xFF08110B, 0xFF13261A, 0xFF42664E, 0xFF122B1C, 0xFF08140D, 0xFF234A32,
    0xFFE8FCEB, 0xFF96C7A4, 0xFF5C8B6A,
    0xFF2EE86E, 0xFF147A38, 0xFF0E2B19, 0xFF22D39A, 0xFF34E89E, 0xFF0D281D,
    0xFFF59E0B, 0xFF2D210B, 0xFFEF4444, 0xFF2C1315,
    0xFF0A58CA, 0xFF06357A, 0xFF091E3A
  },
  // 1: True Black AMOLED (DEFAULT: #000000 pure black + #0A0A0E surfaces + #14141C cards + high-contrast pills)
  {
    L"True Black AMOLED", L"True AMOLED", false,
    0xFF000000, 0xFF0A0A0E, 0xFF14141C, 0xFF0D0D14, 0xFF0A0A10, 0xFF1E1E2C, 0xFF0C0C12, 0xFF000000,
    0xFF262636, 0xFF1A1A26,
    0xFF09090D, 0xFF191923, 0xFF505668, 0xFF181C2C, 0xFF0A0A10, 0xFF34384E,
    0xFFF8FAFC, 0xFFB0BCCB, 0xFF727F92,
    0xFF00E599, 0xFF0A6E4B, 0xFF07261B, 0xFF14C8B4, 0xFF38BDF8, 0xFF0A2236,
    0xFFF59E0B, 0xFF291D08, 0xFFEF4444, 0xFF2B0F13,
    0xFF0A58CA, 0xFF06357A, 0xFF081C3A
  },
  // 2: Gunk Workshop Slate (#121519 matte charcoal engineering slate)
  {
    L"Gunk Workshop Slate", L"Workshop Slate", false,
    0xFF121519, 0xFF161B21, 0xFF1A2128, 0xFF151C22, 0xFF11171C, 0xFF222E38, 0xFF151B22, 0xFF0D1115,
    0xFF293742, 0xFF202B33,
    0xFF11161A, 0xFF1E2830, 0xFF526270, 0xFF192834, 0xFF11171C, 0xFF364856,
    0xFFECF2F6, 0xFF9EB0BC, 0xFF687A88,
    0xFF14B866, 0xFF0E7A3A, 0xFF112920, 0xFF14B8A6, 0xFF00C8FF, 0xFF0E2430,
    0xFFF59E0B, 0xFF2C2110, 0xFFEF4444, 0xFF2E1518,
    0xFF0A58CA, 0xFF06357A, 0xFF0B2242
  },
  // 3: Ice-Block Nordic Blue (#131821 graphite + #4DA3FF ice-block blue)
  {
    L"Ice-Block Nordic Blue", L"Nordic Blue", false,
    0xFF131821, 0xFF171E29, 0xFF1B2432, 0xFF161E2A, 0xFF111722, 0xFF25344A, 0xFF17202D, 0xFF0E131B,
    0xFF2C3C52, 0xFF223042,
    0xFF111620, 0xFF1F2B3C, 0xFF546880, 0xFF1B2C42, 0xFF111722, 0xFF384E6B,
    0xFFEEF4FC, 0xFFA2B6CC, 0xFF6D8299,
    0xFF22C57B, 0xFF117A48, 0xFF112B24, 0xFF2DD4BF, 0xFF4DA3FF, 0xFF132942,
    0xFFF59E0B, 0xFF2D2212, 0xFFEF4444, 0xFF2E161B,
    0xFF0A58CA, 0xFF06357A, 0xFF0C264C
  },
  // 4: Shop Bay Daylight (#F3F5F8 matte light theme for bright outdoor sun)
  {
    L"Shop Bay Daylight", L"Daylight", true,
    0xFFF3F5F8, 0xFFE6ECF2, 0xFFFFFFFF, 0xFFF6F8FB, 0xFFE9EEF4, 0xFFD6E0EC, 0xFFFFFFFF, 0xFFE9EEF4,
    0xFFC5D1DE, 0xFFD8E1EB,
    0xFFE8EDF2, 0xFFD2DCE6, 0xFF94A3B8, 0xFFD9EBFA, 0xFFE2E8F0, 0xFF94A3B8,
    0xFF111827, 0xFF334155, 0xFF64748B,
    0xFF0D9652, 0xFF12B76A, 0xFFDDF7E8, 0xFF0D8A7E, 0xFF0277BD, 0xFFDDF0FC,
    0xFFC97800, 0xFFFEF0D6, 0xFFDC2626, 0xFFFEE2E2,
    0xFF0A58CA, 0xFF06357A, 0xFFDCEAFB
  }
};

inline int           g_activeIdx = STUDIO_THEME_BLACKOUT_AMOLED;
inline StudioPalette g_active    = kStudioThemes[STUDIO_THEME_BLACKOUT_AMOLED];
inline float         g_mouseClientX = -1000.0f;
inline float         g_mouseClientY = -1000.0f;
inline float         g_headerClipY  = 0.0f;

inline void updateGlobalHoverCursor(float mx, float my, float headerClipY) {
  g_mouseClientX = mx;
  g_mouseClientY = my;
  g_headerClipY  = headerClipY;
}

inline bool isCanvasRectHovered(const Gdiplus::RectF &rc, bool inHeader = false) {
  if (!inHeader && g_mouseClientY < g_headerClipY) return false;
  return rc.Contains(g_mouseClientX, g_mouseClientY);
}

inline Gdiplus::ARGB computeHoveredFill(Gdiplus::ARGB fill, bool isLight) {
  const BYTE a = static_cast<BYTE>((fill >> 24) & 0xFF);
  int r        = static_cast<int>((fill >> 16) & 0xFF);
  int g        = static_cast<int>((fill >> 8) & 0xFF);
  int b        = static_cast<int>(fill & 0xFF);
  if (isLight) {
    r = std::max(0, r - 14);
    g = std::max(0, g - 12);
    b = std::max(0, b - 10);
  } else {
    r = std::min(255, r + 22);
    g = std::min(255, g + 26);
    b = std::min(255, b + 30);
  }
  return (static_cast<Gdiplus::ARGB>(a) << 24) |
         (static_cast<Gdiplus::ARGB>(r) << 16) |
         (static_cast<Gdiplus::ARGB>(g) << 8) |
         static_cast<Gdiplus::ARGB>(b);
}

inline COLORREF argbToColorRef(Gdiplus::ARGB c) {
  return RGB((c >> 16) & 0xFFU, (c >> 8) & 0xFFU, c & 0xFFU);
}

inline std::wstring getThemeCfgPath(bool createDir) {
  wchar_t localApp[MAX_PATH] = {};
  if (GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, MAX_PATH) == 0) return L"";
  std::wstring dir = std::wstring(localApp) + L"\\GunkDongleStudio";
  if (createDir) CreateDirectoryW(dir.c_str(), nullptr);
  return dir + L"\\ui_theme_v3.cfg";
}

inline void setStudioTheme(int idx, bool persist = true) {
  const int clamped = std::clamp(idx, 0, (int)STUDIO_THEME_COUNT - 1);
  g_activeIdx = clamped;
  g_active    = kStudioThemes[clamped];
  if (persist) {
    const std::wstring cfg = getThemeCfgPath(true);
    if (!cfg.empty()) {
      FILE *fp = _wfopen(cfg.c_str(), L"wb");
      if (fp) {
        fprintf(fp, "theme_v3=%d\n", clamped);
        fclose(fp);
      }
    }
  }
}

inline void loadPersistedStudioTheme() {
  const std::wstring cfg = getThemeCfgPath(false);
  if (cfg.empty()) {
    setStudioTheme(STUDIO_THEME_BLACKOUT_AMOLED, false);
    return;
  }
  FILE *fp = _wfopen(cfg.c_str(), L"rb");
  if (!fp) {
    setStudioTheme(STUDIO_THEME_BLACKOUT_AMOLED, false);
    return;
  }
  char buf[64] = {};
  const size_t n = fread(buf, 1U, sizeof(buf) - 1U, fp);
  fclose(fp);
  buf[n] = '\0';
  int parsed = STUDIO_THEME_BLACKOUT_AMOLED;
  if (sscanf(buf, "theme_v3=%d", &parsed) == 1) {
    setStudioTheme(parsed, false);
  } else {
    setStudioTheme(STUDIO_THEME_BLACKOUT_AMOLED, false);
  }
}

inline int activeStudioThemeIndex() { return g_activeIdx; }
inline const wchar_t *activeStudioThemeName() { return g_active.name; }
inline const wchar_t *activeStudioThemeShortName() { return g_active.short_name; }
inline bool isStudioThemeLight() { return g_active.is_light; }

} // namespace theme_v246
} // namespace gd_studio

#define STUDIO_USE_ACTIVE_THEME_COLORS()                                                               \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_BG_MAIN         = ::gd_studio::theme_v246::g_active.bg_main;         \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_BG_HEADER       = ::gd_studio::theme_v246::g_active.bg_header;       \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_BG_CARD         = ::gd_studio::theme_v246::g_active.bg_card;         \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_BG_ROW_ALT      = ::gd_studio::theme_v246::g_active.bg_row_alt;      \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_BG_CTRL         = ::gd_studio::theme_v246::g_active.bg_ctrl;         \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_BG_CTRL_HOVER   = ::gd_studio::theme_v246::g_active.bg_ctrl_hover;   \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_BG_MODAL        = ::gd_studio::theme_v246::g_active.bg_modal;        \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_BG_VIEWPORT     = ::gd_studio::theme_v246::g_active.bg_viewport;     \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_BORDER_CARD     = ::gd_studio::theme_v246::g_active.border_card;     \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_BORDER_SUBTLE   = ::gd_studio::theme_v246::g_active.border_subtle;   \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_BG_DISABLED     = ::gd_studio::theme_v246::g_active.bg_disabled;     \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_BORDER_DISABLED = ::gd_studio::theme_v246::g_active.border_disabled; \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_TEXT_DISABLED   = ::gd_studio::theme_v246::g_active.text_disabled;   \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_BG_TAB_ACTIVE   = ::gd_studio::theme_v246::g_active.bg_tab_active;   \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_SCROLL_TRACK    = ::gd_studio::theme_v246::g_active.scroll_track;    \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_SCROLL_THUMB    = ::gd_studio::theme_v246::g_active.scroll_thumb;    \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_TEXT_PRIMARY    = ::gd_studio::theme_v246::g_active.text_primary;    \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_TEXT_SECONDARY  = ::gd_studio::theme_v246::g_active.text_secondary;  \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_TEXT_MUTED      = ::gd_studio::theme_v246::g_active.text_muted;      \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_EMERALD         = ::gd_studio::theme_v246::g_active.emerald;         \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_EMERALD_DARK    = ::gd_studio::theme_v246::g_active.emerald_dark;    \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_EMERALD_BG      = ::gd_studio::theme_v246::g_active.emerald_bg;      \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_TEAL            = ::gd_studio::theme_v246::g_active.teal;            \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_CYAN            = ::gd_studio::theme_v246::g_active.cyan;            \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_CYAN_BG         = ::gd_studio::theme_v246::g_active.cyan_bg;         \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_AMBER           = ::gd_studio::theme_v246::g_active.amber;           \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_AMBER_BG        = ::gd_studio::theme_v246::g_active.amber_bg;        \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_DANGER          = ::gd_studio::theme_v246::g_active.danger;          \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_DANGER_BG       = ::gd_studio::theme_v246::g_active.danger_bg;       \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_DIAG_BLUE       = ::gd_studio::theme_v246::g_active.diag_blue;       \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_DIAG_BLUE_DARK  = ::gd_studio::theme_v246::g_active.diag_blue_dark;  \
  [[maybe_unused]] static const Gdiplus::ARGB &COL_DIAG_BLUE_BG    = ::gd_studio::theme_v246::g_active.diag_blue_bg
