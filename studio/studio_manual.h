/*
 * GunkDongleStudio(TM) v2.2 - Built-In Gunk Dongle User Manual & Printable HTML Exporter
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once

#include "studio_backend.h"

#include <objidl.h>
#include <gdiplus.h>

#include <cstdint>
#include <functional>
#include <string>

namespace gd_studio {
namespace manual_ui {

enum ManualChapterId : int {
  MAN_CH_HARDWARE_PINOUT = 0,  // 1. Hardware, OBD-II Pinout & BOOT Button
  MAN_CH_LED_REFERENCE   = 1,  // 2. LED Colors, Modes & Universal TX/RX Strobe
  MAN_CH_USBC_BLE_YIELD  = 2,  // 3. USB-C Priority, Standalone BLE ELM327 & Auto-Yielding
  MAN_CH_SAAB_ACC_BLINKS = 3,  // 4. 1-Pass Gunk Modules & Steering-Wheel MAUTO Sentronic Shifters
  MAN_CH_AW55_TCM_SUITE  = 4,  // 5. AW55-50SN OEM+ TCM Suite & Unplug-Safe 64 KB Flashing
  MAN_CH_OFFLINE_VAULT   = 5,  // 6. Offline Local Security Vault & Waveshare P4 /GUNKYstuff Sync
  MAN_CH_CIM_BODY_SUITE  = 6,  // 7. CIM & Keys Suite (93LC66A BLKX, Key #1 Permanent, 5-ISK & SAS 0.0°)
  MAN_CH_GUNK_FIRMWARE   = 7,  // 8. Zero-DTC Gunk Firmware (REC, UEC Smart LED, ACC VBAT>=12V)
  MAN_CH_DIAG_SPS_SUITE  = 8,  // 9. Async 18-ECU Saab Scanner & Stock SPS .zip Flasher
  MAN_CH_GLOBALTIS_GARAGE= 9,  // 10. 1,712-Package Catalog & My Garage Coding Backup/Undo
  MAN_CH_UNPLUG_SCL_SID  = 10, // 11. Unplugged-SCL Zero-DTC CIM & ISM Pin-2 Solenoid Safety
  MAN_CH_SDM_AIRBAG_SRS  = 11, // 12. Airbag / SRS (SDM 0x250) Squib Ohms & Non-Crash SRS Clear
  MAN_CH_COUNT           = 12
};

struct ManualUiFonts {
  Gdiplus::Font *fHdr      = nullptr;
  Gdiplus::Font *fBody     = nullptr;
  Gdiplus::Font *fBodyBold = nullptr;
  Gdiplus::Font *fSub      = nullptr;
  Gdiplus::Font *fSubBold  = nullptr;
};

using ManualRegisterHitFn = std::function<int(const Gdiplus::RectF &rc, std::function<void()> onClick)>;
using ManualSetStatusFn   = std::function<void(const std::wstring &msg, Gdiplus::ARGB col)>;

class ManualGuideController {
public:
  ManualGuideController();
  ~ManualGuideController() = default;

  void init(HWND hwnd, ManualSetStatusFn statusCb);
  void setAllChaptersCollapsed(bool collapsed);

  // Expands a specific chapter (0..5) and clears search filter so contextual [?] opens directly to it
  void openToChapter(int chapterIdx);

  // Keyboard hooks for live instant manual search filter
  bool isSearchFocused() const { return m_searchFocused; }
  void clearSearchFocus() { m_searchFocused = false; }
  bool onKeyDown(WPARAM wp);
  bool onChar(WPARAM wp);

  // Writes a clean single-file offline HTML manual to %LOCALAPPDATA%\GunkDongleStudio\ and opens it
  bool exportAndOpenPrintableHtml(bool openInBrowser = true, std::wstring *outHtmlPath = nullptr);

  float renderTab(Gdiplus::Graphics &g,
                  float contentX,
                  float startY,
                  float contentW,
                  float scale,
                  const ManualUiFonts &fonts,
                  ManualRegisterHitFn regHit);

private:
  HWND              m_hwnd = nullptr;
  ManualSetStatusFn m_setStatus;
  bool              m_collapsed[MAN_CH_COUNT];
  bool              m_searchFocused = false;
  std::wstring      m_searchQuery;
};

} // namespace manual_ui
} // namespace gd_studio
