/*
 * GunkDongleStudio(TM) v2.2 - Local Vault & GunkDiag(TM) Handheld Tab
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * STRICT ARCHITECTURAL & LEGAL GUARANTEES:
 *   - ZERO embedded OEM binaries, tables, ROMs, or calibrations.
 *   - ZERO LoadLibrary calls on OEM DLLs (100% passive CreateFileW / ReadFile).
 *   - ZERO network calls, ZERO external key calculators, ZERO seed/key hex display.
 *   - Passively indexes local user-installed TIS2000 / GlobalTIS / Tech2Win / SPS files,
 *     packs deduplicated .gbf/.utl module .zip archives (skipping *ghidra* and *.rep),
 *     and provisions the GunkDiag(TM) Handheld's internal sec_nvs flash over CH343
 *     (VID_1A86&PID_55D3) without requiring an SD card.
 */
#pragma once

#include "studio_backend.h"
#include "studio_sec_local.h"

#include <objidl.h>
#include <gdiplus.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace gd_studio {
namespace local_vault_ui {

struct VaultUiFonts {
  Gdiplus::Font *fHdr      = nullptr;
  Gdiplus::Font *fBody     = nullptr;
  Gdiplus::Font *fBodyBold = nullptr;
  Gdiplus::Font *fSub      = nullptr;
  Gdiplus::Font *fSubBold  = nullptr;
};

struct Ch343HandheldPort {
  std::wstring comPort;      // e.g. L"COM14"
  std::wstring friendlyName; // e.g. L"USB-Enhanced-SERIAL CH343 (COM14)"
  std::wstring hardwareId;   // e.g. L"USB\\VID_1A86&PID_55D3..."
};

struct RemovableSdDrive {
  std::wstring rootPath;     // e.g. L"E:\\"
  std::wstring volumeLabel;  // e.g. L"GUNKDIAG_SD"
  uint64_t     freeBytes  = 0;
  uint64_t     totalBytes = 0;
};

using VaultRegisterHitFn = std::function<int(const Gdiplus::RectF &rc, std::function<void()> onClick)>;
using VaultSetStatusFn   = std::function<void(const std::wstring &msg, Gdiplus::ARGB col)>;
using VaultModalGuardFn  = std::function<void(bool enteringModal)>;
using VaultNavHelpFn     = std::function<void()>;

// Resolves %LOCALAPPDATA%\GunkDongleStudio\studio_prefs.ini
std::wstring getStudioPrefsIniPath(bool createDirs = false);

// Resolves %LOCALAPPDATA%\GunkDongleStudio\Packages
std::wstring getLocalPackagesDir(bool createDirs = false);

class LocalVaultUiController {
public:
  LocalVaultUiController() = default;
  ~LocalVaultUiController();

  void init(HWND hwnd,
            VaultSetStatusFn statusCb,
            VaultModalGuardFn modalCb,
            VaultNavHelpFn openHelpCb = nullptr);

  void setAllCardsCollapsed(bool collapsed);
  void refreshConnectedHandheldAndDrives();

  // Passive local source ingestion (used by Explorer pickers, Auto-Scan, and Global Drag-and-Drop)
  bool runFullPcAutoScan(std::wstring *outSummary = nullptr);
  bool ingestTisFolder(const std::wstring &dirPath, std::wstring *outMsg = nullptr);
  bool ingestSecurityLibraryPath(const std::wstring &filePath, std::wstring *outMsg = nullptr);
  bool ingestTech2Card32mPath(const std::wstring &filePath, std::wstring *outMsg = nullptr);
  bool ingestEprom256kPath(const std::wstring &filePath, std::wstring *outMsg = nullptr);
  bool ingestSpsFolder(const std::wstring &dirPath, std::wstring *outMsg = nullptr);

  // Interactive Win32 Explorer Pickers
  void actionLocateInstalledTis();
  void actionLocateSecurityLib();
  void actionLocateTech2Bin();
  void actionLocateEpromBin();
  void actionLocateSpsFolder();

  // GunkDiag Handheld Actions (SD-Free Internal Flash First + Waveshare P4 Flasher + /GUNKYstuff/FLASHER/ SD Sync)
  void actionExtractAllFromLocalGlobalTis();
  void actionProvisionHandheldInternalFlash();
  void actionFlashWaveshareP4Handheld();
  void actionQuickSync2006ModulePack();
  void actionSyncFullLibrary();
  void actionCancelSync();
  void actionCopyAssetsToSdDrive();
  void actionCopyWorkingTech2ToHandheldSd();
  void actionOpenPackagesFolder();
  int  runCliQuickSync2006(const std::wstring &portOrAuto);

  float renderTab(Gdiplus::Graphics &g,
                  float contentX,
                  float startY,
                  float contentW,
                  float scale,
                  const VaultUiFonts &fonts,
                  VaultRegisterHitFn regHit);

private:
  void loadPersistedPaths();
  void savePersistedPaths() const;
  void refreshIndexedPackageCount();
  void notifyToast(const std::wstring &msg, Gdiplus::ARGB col);

  HWND                        m_hwnd = nullptr;
  VaultSetStatusFn            m_setStatus;
  VaultModalGuardFn           m_modalGuard;
  VaultNavHelpFn              m_openHelp;

  // All detail sections underneath the top hero card start MINIMIZED at app launch
  bool                        m_collapseVaultDetails  = true;
  bool                        m_collapseHandheld      = true;
  bool                        m_collapseSdSecondary   = true;
  bool                        m_collapseIndieShowcase = true;

  // 5 Local Install Source Paths & Verified Flags
  std::wstring                m_tisFolderPath;
  bool                        m_tisFolderOk          = false;

  std::wstring                m_secLibPath;
  bool                        m_secLibOk             = false;

  std::wstring                m_tech2BinPath;
  bool                        m_tech2BinOk           = false;
  bool                        m_tech2HasSas          = false;

  std::wstring                m_epromBinPath;
  bool                        m_epromBinOk           = false;

  std::wstring                m_spsFolderPath;
  bool                        m_spsFolderOk          = false;
  uint32_t                    m_spsIndexedZipCount   = 0;
  uint32_t                    m_spsIndexedModuleCnt  = 0;

  // Auto-Detected GunkDiag CH343 Ports & Mounted Removable SD/USBMSC Drives
  std::vector<Ch343HandheldPort> m_ch343Ports;
  int                            m_selCh343Idx       = 0;
  std::vector<RemovableSdDrive>  m_sdDrives;
  int                            m_selSdIdx          = 0;
  std::wstring                   m_lastHandheldNote  = L"Ready \u2014 plug in GunkDiag\u2122 Handheld (CH343 USB-C) for SD-free internal sec_nvs provisioning.";

  // Offline GlobalTIS 1998-2011 Extractor & Handheld Flasher / SD Sync Worker State
  mutable std::mutex             m_gtMtx;
  std::thread                    m_gtThread;
  std::atomic<bool>              m_gtRunning{false};
  std::atomic<int>               m_gtPct{0};
  std::wstring                   m_gtStatusNote      = L"Ready \u2014 click to passively extract 1998\u20132011 Saab 9-3 & 9-5 SPS packages + $27 algorithms from local GlobalTIS.";

  std::thread                    m_hhThread;
  std::atomic<bool>              m_hhBusy{false};
  std::atomic<bool>              m_syncActive{false};
  std::atomic<bool>              m_syncCancelReq{false};
  std::atomic<int>               m_syncPct{0};
  std::atomic<uint32_t>          m_syncPkgIdx{0};
  std::atomic<uint32_t>          m_syncPkgTotal{0};
  std::atomic<uint32_t>          m_syncKbpsX10{0};
  std::atomic<int>               m_syncEtaSec{-1};
  mutable std::mutex             m_syncMtx;
  std::wstring                   m_syncStageLabel;

  bool executeSyncWorker(bool quick2006Only,
                         const std::wstring &overrideComPort,
                         bool verboseStdout,
                         std::wstring &outSummary);
};

} // namespace local_vault_ui
} // namespace gd_studio
