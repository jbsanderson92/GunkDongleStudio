/*
 * GunkDongleStudio(TM) v2.2 - AW55-50SN 3D "TCM Suite", Reader & Unplug-Safe Flasher
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Includes:
 *   - 64 KB (.bin), 65,556 B Module-03 (.gbf), and 512 KB unified SH7055 (.bin) I/O
 *   - Mandatory immutable Golden Stock Backup (%LOCALAPPDATA%\GunkDongleStudio\Backups)
 *   - Live P-Bus TCM $1A Identification, $23 64 KB Reader (64B chunks, 10 ms P3),
 *     UUDT $A9 81 + OBD $03/$07 DTC Scanner/Clear, and $AE 08 33 Adaptation Reset
 *   - T8Suite-Style Double-Buffered GDI+ 3-View Editor:
 *       1. Rotatable 3D Surface View with Stock wireframe ghost & vertex click-drag
 *       2. Editable 2D Heatmap Table Grid with click-to-type & LOCKED sentinel badges
 *       3. Multi-Gear 2D Shift-Schedule XY Plot with draggable nodes
 *   - Unplug-Safe SH7055 Calibration Flasher (.wal + GD_CMD_JOB_ARM/PROGRESS/QUERY/RESUME)
 *     using GD_CMD_ISOTP_CFG + GD_CMD_ISOTP_TX (never BLKX) with Hot/Cold Case A & B Resume
 *   - Safe Zero-CAN Hardware Desk Unplug Drill ([Test Unplug & Resume (Desk Drill)])
 */
#pragma once

#include "studio_backend.h"
#include "studio_sec_local.h"
#include "tcm_aw55_codec.h"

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
namespace tcm_suite {

static constexpr UINT WM_APP_TCM_REFRESH = WM_APP + 40;

enum TcmMapFamilySel : int {
  TCM_FAM_NORMAL    = 0, // 0x94C4 (+ 0x9DC4)
  TCM_FAM_SPORT     = 1, // 0xA004..0xA6C4
  TCM_FAM_TCC       = 2, // 0x6534 Primary TCC Lock/Unlock
  TCM_FAM_AUX       = 3, // Aux / Winter / Grade shift families
  TCM_FAM_TORQUE    = 4, // 0x1ACA Per-gear torque limiters
  TCM_FAM_SENTRONIC = 5, // 0xC606 / 0xC60E Sentronic manual floors
};

enum TcmEditorViewMode : int {
  TCM_VIEW_3D_SURFACE = 0,
  TCM_VIEW_HEATMAP    = 1,
  TCM_VIEW_2D_GRAPH   = 2,
};

enum TcmDisplayUnit : int {
  TCM_UNIT_MPH  = 0,
  TCM_UNIT_KPH  = 1,
  TCM_UNIT_RPM  = 2,
  TCM_UNIT_NOUT = 3,
};

enum TcmWorkerState : int {
  TCM_WK_IDLE              = 0,
  TCM_WK_RUNNING_DIAG      = 1, // $1A, $23 Read, DTCs, Adaptation Reset, Dry-Run
  TCM_WK_FLASHING          = 2, // Active SH7055 $34/$36 calibration flash
  TCM_WK_PAUSED_UNPLUGGED  = 3, // Mid-flash USB-C unplugged — waiting for replug!
  TCM_WK_DRILL_RUNNING     = 4, // Desk Unplug Drill active
  TCM_WK_DRILL_WAIT_UNPLUG = 5, // Desk Unplug Drill paused at 42/256 (0x2A00) awaiting unplug/replug
};

enum TcmRecoveryBannerMode : int {
  TCM_REC_NONE        = 0,
  TCM_REC_CASE_A_HELD = 1, // ecu_session_held_alive == 1 & CRC match & offset > 0
  TCM_REC_CASE_B_COLD = 2, // ecu_session_held_alive == 0 (12V OBD lost / ECU session reset)
};

struct TcmDtcEntry {
  uint16_t     raw    = 0;
  uint8_t      status = 0;
  std::wstring code;
  std::wstring desc;
};

struct TcmLiveIdent {
  bool         valid          = false;
  uint16_t     tx_id          = 0x7E1U;
  uint16_t     rx_id          = 0x7E9U;
  std::wstring vin            = L"\u2014";
  std::wstring hw_pn          = L"\u2014";
  std::wstring os_pn          = L"\u2014";
  std::wstring cal_pn         = L"\u2014";
  std::wstring alpha          = L"\u2014";
  std::wstring ecu_addr_b0    = L"\u2014";
  std::wstring prog_date      = L"\u2014";
  bool         atf_temp_valid = false;
  int16_t      atf_temp_c     = 0;
};

struct TcmUiFonts {
  Gdiplus::Font *fHdr      = nullptr;
  Gdiplus::Font *fBody     = nullptr;
  Gdiplus::Font *fBodyBold = nullptr;
  Gdiplus::Font *fSub      = nullptr;
  Gdiplus::Font *fSubBold  = nullptr;
};

using TcmRegisterHitFn = std::function<int(const Gdiplus::RectF &rc, std::function<void()> onClick)>;
using TcmSetStatusFn   = std::function<void(const std::wstring &msg, Gdiplus::ARGB col)>;
using TcmModalGuardFn  = std::function<void(bool enteringModal)>;
using TcmNavActionFn   = std::function<void()>;

class TcmSuiteController {
public:
  TcmSuiteController();
  ~TcmSuiteController();

  void init(HWND hwnd, DongleSession *session, TcmSetStatusFn statusCb, TcmModalGuardFn modalCb,
            TcmNavActionFn openVaultTabCb = nullptr, TcmNavActionFn openHelpCb = nullptr);
  void shutdown();
  void setAllCardsCollapsed(bool collapsed);

  // True whenever a TCM job/flash/drill is active OR paused awaiting USB-C replug.
  // Used by Studio to suppress TIMER_TELEM_POLL, autoYieldOnUnfocus, and J2534 COM yielding.
  bool isJobOrPauseActive() const;
  bool isWorkerBusy() const { return m_workerState.load() != TCM_WK_IDLE; }
  bool loadCalibrationFile(const std::wstring &path, int viewMode = -1, int presetIdx = -1);

  // Called whenever DongleSession connects (at startup, manual connect, or hotplug)
  void onDongleConnected();

  // Called on WM_DEVICECHANGE and periodic timer ticks to auto-reconnect after mid-flash USB-C unplug
  void onHotplugPollTick();

  // Interactive Viewport Mouse & Keyboard Hooks (called when TCM Suite tab is active)
  bool isEditingCell() const { return m_cellEditing; }
  void cancelInlineEdits();
  bool onMouseDown(float mx, float my, float headerH);
  bool onRightMouseDown(float mx, float my, float headerH);
  bool onMouseMove(float mx, float my, float headerH);
  bool onMouseUp(float mx, float my);
  bool onRightMouseUp(float mx, float my);
  bool onMouseWheel(float mx, float my, float headerH, int wheelDelta);
  bool onKeyDown(WPARAM wp);
  bool onChar(WPARAM wp);

  // Renders the entire TCM Suite tab with dynamic DPI-safe card heights; returns total height
  float renderTab(Gdiplus::Graphics &g,
                  float contentX,
                  float startY,
                  float contentW,
                  float scale,
                  const TcmUiFonts &fonts,
                  const GunkHelloInfoRsp &hello,
                  const GunkDongTelemetryRsp &telem,
                  bool dongleConnected,
                  TcmRegisterHitFn regHit);

private:
  struct ProjectedNode {
    int            curveIdx   = 0;
    int            ptIdx      = 0;
    uint8_t        gear1To5   = 1;
    uint8_t        pedalPct   = 0;
    uint16_t       stockNout  = 0;
    uint16_t       workNout   = 0;
    bool           isSentinel = false;
    bool           editable   = false;
    float          noutPerPx  = 8.0f;
    Gdiplus::PointF screenPt{};
  };

  HWND                        m_hwnd      = nullptr;
  DongleSession              *m_session   = nullptr;
  TcmSetStatusFn              m_setStatus;
  TcmModalGuardFn             m_modalGuard;
  TcmNavActionFn              m_openVaultTab;
  TcmNavActionFn              m_openHelp;
  float                       m_lastScale = 1.0f;

  // Collapsible Card States (ALL start minimized at launch per v2.2 spec)
  bool                        m_collapseEditor    = true;
  bool                        m_collapseFlasher   = true;
  bool                        m_collapseDiag      = true;

  // Loaded Calibration Buffers & Codec State (Strict 64 KB CAL-Only)
  mutable std::mutex          m_calMtx;
  bool                        m_calLoaded         = false;
  std::wstring                m_loadedFilePath;
  std::wstring                m_loadedFileLabel   = L"No 64 KB Calibration Loaded";
  std::wstring                m_autoStockB207rPath;
  std::vector<uint8_t>        m_baseCal;          // 65,536 B immutable baseline
  std::vector<uint8_t>        m_workCal;          // 65,536 B edited working cal
  TcmCalHeaderInfo            m_calInfo{};
  TcmModParams                m_params{};
  TcmPointOverrides           m_overrides{};
  TcmRebuildStats             m_stats{};
  bool                        m_clampsOk          = true;
  std::wstring                m_clampNote         = L"All 4 Safety Clamps Verified";
  bool                        m_goldenOnDisk      = false;
  std::wstring                m_goldenDiskPath;

  // Editor View & Rigid Bounding-Sphere 360-Degree 3D Surface State
  TcmMapFamilySel             m_family            = TCM_FAM_NORMAL;
  TcmEditorViewMode           m_viewMode          = TCM_VIEW_3D_SURFACE;
  TcmDisplayUnit              m_unit              = TCM_UNIT_MPH;
  bool                        m_lockViewStatic    = false; // Free 360° rigid bounding-sphere rotation ON by default!
  bool                        m_showStockGhost    = false; // Stock Ghost Wireframe OFF by default
  int                         m_3dSubGroup        = 0;     // 0=Upshifts/Lock, 1=Downshifts/Unlock
  float                       m_camYawDeg         = -38.0f;
  float                       m_camPitchDeg       = 26.0f;
  float                       m_camZoom           = 1.0f;
  Gdiplus::RectF              m_viewportRc{};
  std::vector<ProjectedNode>  m_projNodes;

  bool                        m_orbitDragging     = false;
  float                       m_orbitLastX        = 0.0f;
  float                       m_orbitLastY        = 0.0f;
  float                       m_orbitStartYaw     = 0.0f;
  float                       m_orbitStartPitch   = 0.0f;

  bool                        m_nodeDragging      = false;
  int                         m_dragCurveIdx      = -1;
  int                         m_dragPtIdx         = -1;
  float                       m_dragStartY        = 0.0f;
  int16_t                     m_dragStartDelta    = 0;
  uint8_t                     m_dragGear1To5      = 1;
  float                       m_dragNoutPerPx     = 8.0f;
  int                         m_hoverNodeIdx      = -1;

  int                         m_selCellCurve      = 0;
  int                         m_selCellPt         = 0;
  bool                        m_cellEditing       = false;
  std::wstring                m_cellEditBuf;

  // Live ECU State, Bench Override & Worker Progress
  mutable std::mutex          m_stateMtx;
  TcmLiveIdent                m_liveIdent{};
  std::vector<TcmDtcEntry>    m_dtcs;
  bool                        m_dtcsScanned       = false;
  bool                        m_benchOverride     = false;
  bool                        m_dryRunPassed      = false;

  std::atomic<int>            m_workerState{TCM_WK_IDLE};
  std::atomic<bool>           m_abortReq{false};
  std::atomic<bool>           m_simulateDropReq{false};
  std::thread                 m_workerThread;
  int                         m_progressPct       = 0;
  std::wstring                m_stageTitle        = L"IDLE";
  std::wstring                m_stageLine1        = L"Ready \u2014 open a calibration file or read live 64 KB TCM over USB-C.";
  std::wstring                m_stageLine2        = L"";
  std::wstring                m_unplugPortHint;

  // Power-Loss Recovery State (Case A Held vs Case B Cold)
  TcmRecoveryBannerMode       m_recMode           = TCM_REC_NONE;
  uint32_t                    m_recAckedOffset    = 0;
  uint16_t                    m_recAckedBlock     = 0;
  uint32_t                    m_recTpAcked        = 0;
  uint32_t                    m_recTxId           = 0x7E1U;
  uint32_t                    m_recRxId           = 0x7E9U;
  uint32_t                    m_recCalCrc32       = 0;
  std::wstring                m_recCalPn;
  std::wstring                m_recGoldenPath;

  // Internal Helpers
  void notifyUi(const std::wstring &toast = L"", Gdiplus::ARGB col = 0xFF9EB0BC);
  void setProgressStatus(int pct, const std::wstring &stage, const std::wstring &l1, const std::wstring &l2 = L"");
  void joinWorkerIfDone();
  bool launchWorker(TcmWorkerState initState, std::function<void()> fn);

  void rebuildWorkingCalLocked();
  void refreshGoldenBackupFlagLocked();
  bool ensureGoldenStockSavedLocked(const uint8_t *stockCal64k, const char *calPnAscii, std::wstring &outPath, std::wstring &outErr);

  // File I/O Actions (Strict 64 KB CAL-Only: 65,536 B .bin or 65,556 B Module-03 .gbf)
  std::wstring discoverAutoStockB207rPath() const;
  void actionOpenCalFile();
  void actionLoadAutoFoundStockB207r();
  void actionSaveTuned64kCal();
  void actionRestoreGoldenStock();
  void actionSeedGoldenFromBase();

  // Map Editing Helpers
  int  activeFamilyCurveCount() const;
  std::wstring curveLabelForFamily(int curveIdx, uint8_t *outGear1To5 = nullptr, bool *outIsDownOrUnlock = nullptr) const;
  void decodeFamilyCurvePair(int curveIdx, TcmDecodedCurve &outWork, TcmDecodedCurve &outBase) const;
  bool isFamilyCurvePointEditable(int curveIdx, int ptIdx, const TcmDecodedCurve &baseCurve) const;
  int16_t *mutableOverrideSlot(int curveIdx, int ptIdx);
  const int16_t *constOverrideSlot(int curveIdx, int ptIdx) const;
  std::wstring formatPhysicalValue(uint16_t nout, uint8_t gear1To5) const;
  bool parsePhysicalValueToNout(const std::wstring &txt, uint8_t gear1To5, uint16_t &outNout) const;
  void nudgeSelectedCell(int stepDir);
  void resetSelectedCell();
  void resetAllOverrides();
  void commitCellEdit();

  // Viewport Sub-Renderers
  void render3dSurfaceViewport(Gdiplus::Graphics &g, const Gdiplus::RectF &rc, float scale, const TcmUiFonts &fonts);
  void renderHeatmapViewport(Gdiplus::Graphics &g, const Gdiplus::RectF &rc, float scale, const TcmUiFonts &fonts, TcmRegisterHitFn &regHit);
  void render2dGraphViewport(Gdiplus::Graphics &g, const Gdiplus::RectF &rc, float scale, const TcmUiFonts &fonts);

  // Live P-Bus TCM & Flasher Workers
  bool detectTcmAndQuickProbeEcm(uint16_t &outTxId, uint16_t &outRxId, std::wstring &outErr);
  bool queryTcmIdentOnChannel(uint16_t txId, uint16_t rxId, TcmLiveIdent &outId, std::wstring &outErr);
  void sendReturnToNormal20BestEffort(uint16_t txId, uint16_t rxId);

  void startIdentifyJob();
  void startRead64kJob();
  void startReadDtcsJob();
  void startClearDtcsJob();
  void startResetAdaptationsJob();
  void startTestClusterSportLightJob();
  void startDryRunJob();
  void startFlashCalJob(bool fromWalRecovery = false, bool flashGoldenBackup = false);
  void startResumeCaseAJob();
  void actionSafeAbortRecovery();
  void actionClearRecoveryRecord();
  void startDeskUnplugDrillJob();

  // WAL Persistence (%LOCALAPPDATA%\GunkDongleStudio\Backups\tcm_flash.wal)
  std::wstring getWalFilePath(bool createDir = false) const;
  bool writeFlashWal(uint32_t txId, uint32_t rxId, const uint8_t gbf20[20],
                     const uint8_t cal64k[TCM_AW55_CAL_SIZE], const TcmCalHeaderInfo &info,
                     const std::wstring &goldenPath, uint32_t &outCalCrc32, std::wstring &outErr);
  void deleteFlashWal();
  void evaluateRecoveryBannerLocked();
};

} // namespace tcm_suite
} // namespace gd_studio
