/*
 * Gunk68K(TM) v3.0.0 - Shared MC68332 + Virtual Dual-CAN Co-Processor Runtime Core
 * Embedded Live Inside GunkDongleSuite_9440.exe & Standalone Gunk68K.exe
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once

#include <windows.h>
#include <gdiplus.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "gunk_virtual_tis.h"
#include "studio_backend.h"

namespace gunk68k_vm {

static constexpr uint8_t KEY_V_SMART_ENT = 0xFEU;

struct HeadlessBootProofResult {
  bool        boot_ok                  = false;
  bool        post_seen                = false;
  bool        welcome_reached          = false;
  bool        advanced_after_enter     = false;
  bool        candi_handshake_active   = false;
  bool        zero_dongle_tx_handled   = false;
  bool        restore_backup_ok        = false;
  bool        sps_cal_from_vault_ok    = false;
  uint64_t    cycles_executed          = 0ULL;
  uint32_t    final_pc                 = 0UL;
  uint32_t    sed_writes               = 0UL;
  uint32_t    u2c_frames               = 0UL;
  uint32_t    c2u_bytes                = 0UL;
  uint32_t    can_tx_attempts          = 0UL;
  uint32_t    lit_pixels_welcome       = 0UL;
  uint32_t    lit_pixels_after_enter   = 0UL;
  std::string welcome_screen_ascii;
  std::string post_enter_screen_ascii;
  std::string post_comm_screen_ascii;
  std::string error;
};

struct PanelHitBox {
  Gdiplus::RectF        rc{};
  std::wstring          label;
  std::function<void()> onClick;
};

// Initializes VM memory buffers & Musashi callback bindings once per process.
void ensureVmAllocated();

// Loads 256 KB boot flash + 32 MB working card (.cow) strictly from %LOCALAPPDATA%/GunkSuite/
// (running first-launch auto-find/backup if needed) and cold-boots MC68331 + MC68332 immediately.
bool bootWorkingCardFromVault(std::wstring *outStatusMsg = nullptr,
                              const std::wstring &overrideCardPath = L"",
                              const std::wstring &overrideBoot256kPath = L"");

// Starts or stops the background 60 Hz dual-CPU worker thread for live interactive UI rendering.
void startInteractiveWorkerThread();
void stopInteractiveWorkerThread();
bool isVmBootedAndRunning();

// Binds or hot-attaches a live DongleSession (USB-C or WinRT BLE). Passing nullptr runs in
// Zero-Dongle couch-boot mode with the Virtual Bus Co-Processor active and clean bus-RX timeouts.
void attachLiveDongleSession(gd_studio::DongleSession *sessionOrNull);
void onExternalRawCanFrame(const GunkRawCanFrame &rf);

// Restores tech2_work\gunk_tech2_work.bin + resets .cow straight from vault_originals\card\card32m_original.bin
// with ZERO external file access, and cold-reboots the live 68K VM.
bool restoreVirtualCardAndReboot(std::wstring *outStatusMsg = nullptr);

// Resets only the in-RAM + on-disk .cow sector overlay in <1 ms.
bool resetCowOverlayLive(std::wstring *outStatusMsg = nullptr);

// Triggers offline Auto-SAS grant on the active .cow card overlay.
bool grantOfflineAutoSasNow(std::wstring *outStatusMsg = nullptr);

// Copies working gunk_tech2_work.bin + boot ROM to a removable MicroSD card (/tech2/).
bool copyWorkingCardToRemovableSd(std::wstring *outStatusMsg = nullptr);

// Injects a Tech 2 keypad scan code (or KEY_V_SMART_ENT) or handles a Win32 WM_KEYDOWN virtual key.
void pushKeypadCode(uint8_t codeOrSmartEnt);
bool handleWin32KeyDown(WPARAM vk);

// Cycles VFD display color palette (0 = Classic Green, 1 = Nordic Blue, 2 = Warm Amber).
int  getVfdPaletteIndex();
void cycleVfdPalette();

// Current status / toast line & debug telemetry.
std::wstring getLiveStatusLine();
void         postOverlayToast(const std::wstring &msg, double durationMs = 3800.0);
void         getBusActivityTimestamps(double outTxMs[3], double outRxMs[3]);
void         renderCurrentVfdMono320x240(uint8_t outMono[240 * 40]);
bool         saveCurrentVfdPng(const std::wstring &pngPath, int paletteIdx = 1);

// Renders the complete Gunk68K VFD + Softkeys + Physical Keypad + Status Strip inside any GDI+ rectangle
// (shared 1:1 between GunkDongleSuite_9440.exe embedded view and standalone Gunk68K.exe!).
void renderInteractivePanel(Gdiplus::Graphics &g,
                            const Gdiplus::RectF &bounds,
                            float dpiScale,
                            float mouseX,
                            float mouseY,
                            bool embeddedInSuite,
                            const std::function<void()> &onReturnToSuiteTabs,
                            const std::function<void()> &onConnectToggleOrNull,
                            std::vector<PanelHitBox> &outHits);

// Deterministic headless real-card cold-boot, VFD capture, synthetic ENTER advance,
// zero-dongle Virtual Dual-CAN timeout check, .COW original-backup restore, and vault .gbf check.
HeadlessBootProofResult runHeadlessRealCardBootProof(const std::wstring &optWelcomePngPath,
                                                     const std::wstring &optMenuPngPath,
                                                     uint64_t maxBootCycles = 450000000ULL);

// Clean-room synthetic 68EC020 + .COW + Virtual TIS self-test (`Gunk68K.exe --selftest --offline`).
int runSyntheticOfflineSelfTestConsole();

} // namespace gunk68k_vm
