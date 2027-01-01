/*
 * GunkDongleStudio(TM) v2.3 - 18-ECU Saab Dual-Bus Scanner, DTC Reader & All-Module Calibration .zip Flasher
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Includes:
 *   - 18-ECU Saab Dual-Bus Scanner (500k P-Bus + 12V HVWU 33.3k I-Bus + K-Line/OBD-II)
 *   - $1A HW/SW Version Inventory, Local SPS Package Update Badges & GMW3110 Symptom DTC Decoder
 *   - RPM == 0 Clear-All-DTCs Safety Interlock & Full CSV Diagnostic Report Exporter
 *   - All-Module Calibration .zip Flasher (%LOCALAPPDATA%\GunkDongleStudio\Packages\*.zip + WM_DROPFILES)
 *     with enforceHwMatch ($1A CB), Battery Tender + Valid-Key Gates & .wal Unplug Pause/Resume
 */
#pragma once

#include "studio_backend.h"
#include "gunk_virtual_tis.h"
#include "studio_sec_local.h"
#include "dtc_decoder.h"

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
namespace diag_sps {

static constexpr UINT WM_APP_DIAG_SPS_REFRESH = WM_APP + 43;

enum DiagSpsWorkerState : int {
  DSPS_WK_IDLE             = 0,
  DSPS_WK_SCANNING         = 1,
  DSPS_WK_FLASHING         = 2,
  DSPS_WK_PAUSED_UNPLUGGED = 3,
};

struct DiagSpsUiFonts {
  Gdiplus::Font *fHdr      = nullptr;
  Gdiplus::Font *fBody     = nullptr;
  Gdiplus::Font *fBodyBold = nullptr;
  Gdiplus::Font *fSub      = nullptr;
  Gdiplus::Font *fSubBold  = nullptr;
};

enum SdmSquibHealth : uint8_t {
  SDM_OHM_UNKNOWN  = 0U,
  SDM_OHM_NOMINAL  = 1U, // ~1.8 - 3.6 Ohm (Emerald)
  SDM_OHM_SHORT    = 2U, // < 1.3 Ohm (Amber)
  SDM_OHM_MARGINAL = 3U, // 1.3-1.79 or 3.61-4.5 Ohm (Amber)
  SDM_OHM_OPEN     = 4U, // > 4.5 Ohm Open Plug / Clockspring (Red)
};

struct SdmSquibChannel {
  std::wstring   name;
  uint16_t       pid22    = 0;
  float          ohms     = 0.0f;
  bool           equipped = false;
  bool           valid    = false;
  SdmSquibHealth health   = SDM_OHM_UNKNOWN;
  std::wstring   status_txt = L"\u2014";
};

inline SdmSquibHealth classifySdmSquibOhms(float ohms, bool equipped = true) {
  if (!equipped || ohms <= 0.01f) return SDM_OHM_UNKNOWN;
  if (ohms > 4.50f) return SDM_OHM_OPEN;
  if (ohms < 1.30f) return SDM_OHM_SHORT;
  if (ohms >= 1.80f && ohms <= 3.60f) return SDM_OHM_NOMINAL;
  return SDM_OHM_MARGINAL;
}

// Strict Non-Crash SRS Clear Safety Gate (tested in --selftest):
//   - Requires RPM == 0 and Ignition ON
//   - Hard-blocks clearing if B0051 / B0052 / B0053 (0x8051..0x8053 Deployment Commanded) is latched!
inline bool canClearSdmNonCrashDtcs(uint16_t rpm,
                                    bool ignitionOn,
                                    const std::vector<DtcEntry> &sdmDtcs,
                                    bool *outCrashLatched = nullptr,
                                    std::wstring *outReason = nullptr) {
  if (outCrashLatched) *outCrashLatched = false;
  for (const auto &d : sdmDtcs) {
    if (d.dtc_raw == 0x8051U || d.dtc_raw == 0x8052U || d.dtc_raw == 0x8053U ||
        strcmp(d.code, "B0051") == 0 || strcmp(d.code, "B0052") == 0 || strcmp(d.code, "B0053") == 0) {
      if (outCrashLatched) *outCrashLatched = true;
      if (outReason) {
        *outReason = L"BLOCKED: B0051 (Deployment Commanded) Crash Event Latched! "
                     L"Gunk NEVER wipes crash EEPROM \u2014 replace deployed SRS components & SDM module.";
      }
      return false;
    }
  }
  if (rpm > 0U) {
    if (outReason) *outReason = L"BLOCKED: Engine must be OFF (RPM == 0) to clear SRS codes.";
    return false;
  }
  if (!ignitionOn) {
    if (outReason) *outReason = L"BLOCKED: Turn Ignition to ON (RPM == 0) before clearing SRS light.";
    return false;
  }
  if (outReason) *outReason = L"Ready to reset non-crash Airbag Light (Key ON, Engine OFF).";
  return true;
}

struct EcuScanRow {
  std::wstring tag;           // e.g. L"01_ECM"
  std::wstring name;          // e.g. L"Trionic 8 / Engine Control"
  uint8_t      bus       = 0; // GD_BUS_PBUS_500K, GD_BUS_IBUS_33K3, or 2=K-Line
  uint16_t     tx_id     = 0;
  uint16_t     rx_id     = 0;
  uint16_t     uudt_id   = 0;
  uint16_t     alt_tx_id = 0;
  bool         online    = false;
  bool         gunk_fw   = false;
  uint32_t     hw_pn_num = 0;
  uint32_t     sw_pn_num = 0;
  std::wstring hw_pn     = L"\u2014";
  std::wstring sw_pn     = L"\u2014";
  std::wstring alpha     = L"\u2014";
  std::wstring pkg_badge = L"\u2014";
  uint32_t     dtc_count = 0;
};

struct SpsPackageItem {
  std::wstring zip_path;
  std::wstring display_name;
  std::wstring target_tag;
  uint8_t      bus          = 0;
  uint16_t     tx_id        = 0;
  uint16_t     rx_id        = 0;
  uint16_t     chunk_bytes  = 240;
  uint16_t     sec_algo     = 0xFF00;
  uint16_t     alt_sec_algo = 0;
  bool         post_ae_f0   = false;
  bool         is_gbf_stream= true;
  uint32_t     app_pn       = 0;
  std::wstring alpha;
  std::vector<uint8_t> driver_gbf;
  std::vector<uint8_t> app_gbf;
};

using DiagSpsRegisterHitFn = std::function<int(const Gdiplus::RectF &rc, std::function<void()> onClick)>;
using DiagSpsSetStatusFn   = std::function<void(const std::wstring &msg, Gdiplus::ARGB col)>;
using DiagSpsModalGuardFn  = std::function<void(bool enteringModal)>;

class DiagSpsController {
public:
  DiagSpsController();
  ~DiagSpsController();

  void init(HWND hwnd,
            DongleSession *session,
            DiagSpsSetStatusFn statusCb,
            DiagSpsModalGuardFn modalCb);
  void shutdown();
  void setAllCardsCollapsed(bool collapsed);

  bool isJobOrPauseActive() const;
  bool isWorkerBusy() const { return m_workerState.load() != DSPS_WK_IDLE; }

  // Loads/selects an SPS .zip package (from Explorer or WM_DROPFILES)
  bool loadSpsZipPackage(const std::wstring &zipPath);
  void refreshPackagesList();
  void refreshPackagesListAsync();
  bool isCatalogLoaded() const { return m_catalogLoaded.load(); }
  size_t indexedPackageCount() const { return m_indexedPkgCount.load(); }

  void onDongleConnected();
  void onHotplugPollTick();

  float renderTab(Gdiplus::Graphics &g,
                  float contentX,
                  float startY,
                  float contentW,
                  float scale,
                  const DiagSpsUiFonts &fonts,
                  const GunkHelloInfoRsp &hello,
                  const GunkDongTelemetryRsp &telem,
                  bool dongleConnected,
                  DiagSpsRegisterHitFn regHit);

private:
  void initDefault18EcuRowsLocked();
  bool parseSpsZipFile(const std::wstring &zipPath, SpsPackageItem &outPkg, std::wstring *outErr = nullptr);
  void requestUiRefresh();
  void notifyStatus(const std::wstring &msg, Gdiplus::ARGB col);
  void launchWorker(std::function<void()> fn, DiagSpsWorkerState st);

  // 18-ECU Dual-Bus + K-Line Scanner, OG 9-5 Pin 7/8 Sweep, Clear All & CSV Export
  void actionRunFull18EcuScan();
  void actionRunOg95Pin7And8Scan();
  void actionClearAllDtcs();
  void actionExportScanCsv();

  // Airbag / SRS (SDM 0x250 on 33.3k I-Bus) Live Squib Ohms & Non-Crash SRS Light Clear
  void initDefaultSdmSquibRowsLocked();
  void actionReadSdmAirbagOhmsAndDtcs();
  void actionClearSdmNonCrashSrsLight();
  bool probeAndReadSdmInWorker(bool doClearNonCrash);

  // All-Module Calibration .zip Flasher & Standalone Programmer (GDJ2 blkx_stage)
  bool classifySpsZipMetadataFast(const std::wstring &zipPath, SpsPackageItem &outPkg) const;
  void actionBrowseSpsZip();
  void actionStartSpsZipFlash(bool isResume = false);
  void executeSpsZipFlashInWorker(SpsPackageItem pkg, bool isResume, uint32_t resumeOff);
  void actionGatherOfflineGunkSpsInfo();
  void actionRunOfflineGunkSpsProgram();

  std::wstring getWalPath() const;
  bool saveWal(const SpsPackageItem &pkg);
  bool loadWal(SpsPackageItem &outPkg, uint32_t &outAppCrc32) const;
  void clearWal() const;

  HWND                       m_hwnd    = nullptr;
  DongleSession             *m_session = nullptr;
  DiagSpsSetStatusFn         m_setStatus;
  DiagSpsModalGuardFn        m_modalGuard;

  mutable std::mutex         m_mtx;
  std::thread                m_worker;
  std::thread                m_pkgThread;
  std::atomic<bool>          m_catalogLoaded{false};
  std::atomic<size_t>        m_indexedPkgCount{0};
  std::atomic<int>           m_workerState{DSPS_WK_IDLE};
  std::atomic<bool>          m_abortFlag{false};
  std::atomic<int>           m_progressPct{0};
  std::wstring               m_progressStage = L"Idle";

  // All cards below top launcher bar start COLLAPSED by default
  bool                       m_collapseScanner    = true;
  bool                       m_collapseDtcs       = true;
  bool                       m_collapseSdmAirbag  = true;
  bool                       m_collapseSpsFlasher = true;
  bool                       m_collapseGunkSps    = false;
  gunk_vtis::GunkSpsCalMode  m_gunkSpsMode        = gunk_vtis::GunkSpsCalMode::GUNK_ENHANCED;
  std::wstring               m_gunkSpsInfoLine    = L"Click [Scan Connected Car Modules] to check VIN, part numbers & compatibility.";

  std::wstring               m_scannedVin         = L"\u2014";
  uint32_t                   m_onlineEcuCount     = 0;
  int                        m_lastScanOutcome    = 0;
  std::wstring               m_lastScanBanner;
  std::vector<EcuScanRow>    m_ecus;
  std::vector<DtcEntry>      m_dtcs;

  // SDM (0x250 on 33.3k I-Bus) Airbag Squib Ohms & Non-Crash SRS Clear state
  bool                       m_sdmOnline          = false;
  uint16_t                   m_sdmActiveTx        = 0x250U;
  std::wstring               m_sdmHwSwInfo        = L"Not read yet \u2014 click [Read SDM Squib Ohms & SRS DTCs]";
  std::wstring               m_sdmBuckleStatus    = L"Driver Buckle: \u2014   \u2022   Pass. Buckle: \u2014   \u2022   PPS Occupant: \u2014";
  std::wstring               m_sdmBannerNote      = L"Scans Airbag & Seatbelt SRS faults, reads live igniter loop resistances (\u03A9), and resets the Airbag Light.";
  bool                       m_sdmCrashB0051      = false;
  std::vector<SdmSquibChannel> m_sdmSquibs;
  std::vector<DtcEntry>      m_sdmDtcs;

  std::vector<SpsPackageItem> m_packages;
  int                         m_selPkgIdx         = 0;
  bool                        m_enforceHwMatch    = true;
  bool                        m_hasRecoveryWal    = false;
  uint32_t                    m_recoveryOff       = 0;
  std::atomic<bool>           m_waitingReplug{false};
};

} // namespace diag_sps
} // namespace gd_studio
