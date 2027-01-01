/*
 * GunkDongleStudio(TM) v2.3 - Saab 9-3 (9440) CIM & Body Suite
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Includes:
 *   - Live Authenticated Key-in-Ignition Gate (SCL-jam safe 0x060/0x090 + CIM ISO-TP DID match + offline $27)
 *   - Wizard 1: 512B 93LC66A EEPROM Backup & Restore (Autonomous C6 BLKX + Golden Backup + WM_DROPFILES)
 *   - Card:     93LC66A XOR Viewer & Spare Key Table (Key #1 permanently locked; Keys #2..#5 editable + CRC heal)
 *   - Wizard 2: Guided 125 kHz ISM Coil Key Marriage + Read-Only Mystery Key Inspector & CSV Logger
 *   - Wizard 3: Gunk CIM Firmware Flasher (12842079AA: SCL Repair + Dongle-Free Comfort Blinkers + 5-ISK Sharing
 *               with .wal + GD_CMD_JOB_ARM unplug $3E pause/resume & [Restore Stock 12842079AA])
 *   - Wizard 4: No-Flash Window Anti-Pinch Toggle (33.3k I-Bus 12V HVWU $1A backup + $27/$3B per-door toggle)
 *
 * STRICT SECURITY & ZERO-OEM RULES:
 *   - ZERO embedded OEM .gbf/.bin ROMs; loads user-local SPS packages only.
 *   - ZERO raw $27 seed/key hex or 48-bit ISK hex exposed anywhere in UI or logs.
 *   - Full 48-bit Hitag2 challenge-response crypto preserved across all 5 key slots.
 */
#pragma once

#include "studio_backend.h"
#include "studio_sec_local.h"
#include "cim_12842079_gunk_patches.h"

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
namespace cim_suite {

static constexpr UINT WM_APP_CIM_REFRESH = WM_APP + 41;

enum CimWorkerState : int {
  CIM_WK_IDLE             = 0,
  CIM_WK_RUNNING_OP       = 1,
  CIM_WK_FLASHING_FW      = 2,
  CIM_WK_PAUSED_UNPLUGGED = 3,
};

enum CimRecoveryBannerMode : int {
  CIM_REC_NONE        = 0,
  CIM_REC_CASE_A_HELD = 1,
  CIM_REC_CASE_B_COLD = 2,
};

enum CimKeyWizStage : int {
  CIM_KW_IDLE        = 0,
  CIM_KW_WAIT_KEY_ON = 1,
  CIM_KW_WAIT_REMOTE = 2,
  CIM_KW_DONE        = 3,
  CIM_KW_ERROR       = 4,
};

struct CimUiFonts {
  Gdiplus::Font *fHdr      = nullptr;
  Gdiplus::Font *fBody     = nullptr;
  Gdiplus::Font *fBodyBold = nullptr;
  Gdiplus::Font *fSub      = nullptr;
  Gdiplus::Font *fSubBold  = nullptr;
};

struct CimGateSnapshot {
  bool         checked          = false;
  bool         passed           = false;
  bool         usb_ok           = false;
  bool         rpm_speed_ok     = false;
  bool         vbat_ok          = false;
  bool         ism_key_seated   = false;
  bool         ism_no_reject    = false;
  bool         transponder_match= false;
  bool         sec27_unlocked   = false;
  uint8_t      matched_slot     = 0;    // 1..5
  uint16_t     vbat_mv          = 0;
  std::wstring vin              = L"\u2014";
  std::wstring cim_pn           = L"\u2014";
  std::wstring summary          = L"Gate not yet verified \u2014 insert valid key into ISM and click [VERIFY LIVE KEY GATE].";
};

struct MysteryKeyProbeEntry {
  std::wstring timestamp;
  std::wstring vin;
  std::wstring ide_hex;       // 32-bit Page 0 IDE UID (non-secret public transponder ID)
  std::wstring classification;// ACTIVE, ORPHANED SAME-CAR, VIRGIN, FOREIGN LOCKED, NO COIL
  std::wstring slot_note;
};

struct SharedSlotDonorInfo {
  bool         populated = false;
  uint8_t      ide4[4]   = {0xFF, 0xFF, 0xFF, 0xFF};
  uint8_t      isk6[6]   = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  uint8_t      key_count = 0;
  std::wstring donor_vin = L"Empty Secondary Slot (0xFF \u2014 Unused)";
  std::wstring file_name;
};

struct DoorPinchState {
  std::wstring label;
  uint16_t     primary_tx   = 0;
  uint16_t     fallback_tx  = 0;
  uint16_t     active_tx    = 0;
  bool         online       = false;
  bool         backed_up    = false;
  bool         pinch_active = true;
  std::wstring part_num     = L"\u2014";
  std::wstring status_note  = L"Not read";
  uint8_t      did01[2]     = {};
  uint8_t      did62[4]     = {};
  uint8_t      did7B[4]     = {};
  uint8_t      didA1[7]     = {};
  uint8_t      didA2[2]     = {};
  uint8_t      didAB[7]     = {};
};

using CimRegisterHitFn = std::function<int(const Gdiplus::RectF &rc, std::function<void()> onClick)>;
using CimSetStatusFn   = std::function<void(const std::wstring &msg, Gdiplus::ARGB col)>;
using CimModalGuardFn  = std::function<void(bool enteringModal)>;
using CimNavActionFn   = std::function<void()>;

class CimSuiteController {
public:
  CimSuiteController();
  ~CimSuiteController();

  void init(HWND hwnd,
            DongleSession *session,
            CimSetStatusFn statusCb,
            CimModalGuardFn modalCb,
            CimNavActionFn openVaultTabCb = nullptr,
            CimNavActionFn openHelpCb = nullptr);
  void shutdown();
  void setAllCardsCollapsed(bool collapsed);

  bool isJobOrPauseActive() const;
  bool isWorkerBusy() const { return m_workerState.load() != CIM_WK_IDLE; }

  // Loads a 512 B or 544 B 93LC66A EEPROM backup (.bin) from Explorer or WM_DROPFILES
  bool loadEepromFile(const std::wstring &path);

  // 1-Pass v2.4.5 Gunk CIM Flasher entry points (called from Tab 1 Gunk Modules & batch [Gunk All Un-Gunked Modules])
  void actionStartOnePassGunkCimFlash(bool restoreStockOnly = false);
  bool runOnePassGunkCimBatchSync(bool restoreStockOnly, std::wstring &outSummary);
  void actionStartEngineViaCim();

  void onDongleConnected();
  void onHotplugPollTick();

  float renderTab(Gdiplus::Graphics &g,
                  float contentX,
                  float startY,
                  float contentW,
                  float scale,
                  const CimUiFonts &fonts,
                  const GunkHelloInfoRsp &hello,
                  const GunkDongTelemetryRsp &telem,
                  bool dongleConnected,
                  CimRegisterHitFn regHit);

private:
  void requestUiRefresh();
  void notifyStatus(const std::wstring &msg, Gdiplus::ARGB col);
  void joinWorkerIfDone();
  void launchWorker(std::function<void()> fn, CimWorkerState state = CIM_WK_RUNNING_OP);

  // Live Authenticated Key-in-Ignition Gate (callable standalone or automatically before write ops)
  bool runLiveKeyGateInWorker(bool requireUnlock27, std::wstring &outErr);

  // Autonomous C6 BLKX 93LC66A Read/Write + Wired USB-C ISO-TP Fallback
  bool readLive93Lc66InWorker(bool autoGoldenSave, std::wstring &outMsg);
  bool writeLive93Lc66InWorker(const uint8_t targetRaw512[512], std::wstring &outMsg);
  void syncDecodedNvmLocked();

  // Wizard 1 Actions
  void actionBackupLive93Lc66();
  void actionLoadEepromDialog();
  void actionSaveEditedEepromDialog();
  void actionRestoreBufferToCim();
  void actionRepairNvmMirrorAndCrcs();
  void actionRemoveSpareKeySlot(int slotIdx1Based);
  void actionRestoreSpareKeySlot(int slotIdx1Based);

  // Wizard 2 Actions (Guided Key Marriage, Zero-Hex Blank Key Wizard A, 5-Car Share Wizard B & Mystery Key Inspector)
  void actionStartKeyMarriage();
  void actionProgramCurrentKey();
  void actionAdvanceNextKey();
  void actionFinishKeyMarriage();
  void actionWizardAddBlankKeyStep1();
  void actionWizardAddBlankKeyStep2();
  void actionWizardShareKeyCopyDonor();
  void actionWizardShareKeyPrepareTarget();
  void actionWizardShareKeyCommitTarget();
  bool loadPersistedSharedDonorKey();
  bool savePersistedSharedDonorKey(const SavedSharedKeyProfile &prof);
  void actionProbeMysteryKeyReadOnly();
  void actionExportMysteryKeyCsv();

  // Wizard 3 Actions (Multi-Era 2003-2011 9440 & 9460 BLS Gunk CIM Firmware Flasher)
  bool locateLocalCimSpsFiles(std::vector<uint8_t> &outLoader867,
                              std::vector<uint8_t> &outStockApp179k,
                              std::wstring &outSourceDesc,
                              std::wstring &outErr,
                              uint32_t preferredCalPn = 0UL);
  void actionBrowseLocalCimGbf();
  void actionImportDonorIskForSlot(int slotIdx2To5);
  void actionClearDonorIskForSlot(int slotIdx2To5);
  void actionApplyComfortOptFast();
  void actionStartCimFirmwareFlash(bool restoreStockOnly, bool isResume = false);
  void executeCimFirmwareFlashInWorker(std::vector<uint8_t> loader867,
                                       std::vector<uint8_t> targetApp179k,
                                       bool isResume,
                                       uint32_t resumeOffset);

  // Wizard 4 Actions (No-Flash Window Anti-Pinch Toggle over 33.3k I-Bus 12V HVWU)
  void actionReadAndBackupAllDoors();
  void actionToggleDoorAntiPinch(int doorIdx, bool enablePinch);
  void actionRestoreAllDoorsStockBackup();

  // Wizard 5 Actions (SAS 0.0 deg Steering Angle Zero-Point Calibration on P-Bus 0x245)
  void actionReadLiveSasAngle();
  void actionCalibrateSasZeroPoint();

  // WAL persistence for unplug-safe CIM firmware flashing
  std::wstring getCimWalPath() const;
  bool saveCimWal(const std::vector<uint8_t> &loader867,
                  const std::vector<uint8_t> &targetApp179k,
                  const std::string &vinAscii,
                  const std::wstring &goldenPath);
  bool loadCimWal(std::vector<uint8_t> &outLoader867,
                  std::vector<uint8_t> &outTargetApp179k,
                  uint32_t &outAppCrc32,
                  std::wstring &outGoldenPath) const;
  void clearCimWal() const;

  HWND                       m_hwnd    = nullptr;
  DongleSession             *m_session = nullptr;
  CimSetStatusFn             m_setStatus;
  CimModalGuardFn            m_modalGuard;
  CimNavActionFn             m_openVaultTab;
  CimNavActionFn             m_openHelp;

  mutable std::mutex         m_mtx;
  std::thread                m_worker;
  std::atomic<int>           m_workerState{CIM_WK_IDLE};
  std::atomic<bool>          m_abortFlag{false};
  std::atomic<int>           m_progressPct{0};
  std::wstring               m_progressStage = L"Idle";

  // Every card below the top status/gate launcher bar starts COLLAPSED by default!
  bool                       m_collapseWiz1Backup   = true;
  bool                       m_collapseCardNvmTable = true;
  bool                       m_collapseWiz2KeyLearn = true;
  bool                       m_collapseWiz3FwFlasher= true;
  bool                       m_collapseWiz4AntiPinch= true;
  bool                       m_collapseWiz5SasCal   = true;

  // Live Authenticated Key-in-Ignition Gate snapshot
  CimGateSnapshot            m_gate;

  // 93LC66A 512B + 32B XOR buffer state
  bool                       m_nvmLoaded            = false;
  bool                       m_nvmDirty             = false;
  bool                       m_hasXor32             = false;
  uint8_t                    m_raw512[512]          = {};
  uint8_t                    m_xor32[32]            = {};
  uint8_t                    m_baselinePlain512[512]= {};
  uint8_t                    m_editPlain512[512]    = {};
  Cim93Lc66::Report          m_nvmReport            = {};
  cim_nvm_validation_t       m_nvmVal               = {};
  std::wstring               m_nvmSourceLabel       = L"No 512B image loaded";
  std::wstring               m_goldenEepromPath;

  // Wizard 2: Guided Key Marriage, Wizard A (Add Blank Key), Wizard B (Share Key Across Cars) & Mystery Key Inspector
  CimKeyWizStage             m_keyWizStage          = CIM_KW_IDLE;
  uint8_t                    m_keyWizSlot           = 1;
  bool                       m_blankWizSwapReady    = false;
  bool                       m_shareWizSwapReady    = false;
  bool                       m_hasSavedDonorKey     = false;
  SavedSharedKeyProfile      m_savedDonorKey        = {};
  std::wstring               m_savedDonorBadge      = L"No Donor Key Copied Yet";
  std::wstring               m_keyWizPrompt         = L"Choose Guided Wizard A [Add New Blank Key] or Wizard B [Share Existing Key Across 2\u20135 Cars] (Zero Manual Codes).";
  std::vector<MysteryKeyProbeEntry> m_keyProbes;

  // Wizard 3: Multi-Era Gunk CIM Firmware Flasher (2003-2011 9440 & 9460 BLS)
  bool                       m_patchSclRepair       = true;
  bool                       m_patchComfortBlink    = true;
  uint8_t                    m_comfortFlashes       = 3;
  uint8_t                    m_comfortTapMode       = 0; // 0=350ms, 1=250ms, 2=450ms
  bool                       m_comfortOppCancel     = true;
  bool                       m_patch5Isk            = true;
  bool                       m_patchPushStart       = true;
  bool                       m_patchFob4thStart     = true;
  bool                       m_patchNoIcmDelete     = false;
  bool                       m_patchTelemetry5Hz    = false;
  SharedSlotDonorInfo        m_sharedSlots[4];      // Slots #2..#5 (idx 0..3)
  std::wstring               m_manualCimGbfPath;
  std::wstring               m_manualMod749Path;
  std::wstring               m_fwFlashNote          = L"Ready \u2014 auto-discovers user-local 03_CIM 12842079AA package from Local Vault / calibration folder.";
  CimRecoveryBannerMode      m_recoveryMode         = CIM_REC_NONE;
  uint32_t                   m_recoveryOffset       = 0;
  std::atomic<bool>          m_waitingReplugResume{false};

  // Wizard 4: No-Flash Window Anti-Pinch Toggle
  DoorPinchState             m_doors[4];
  bool                       m_bcmComfortRead       = false;
  uint8_t                    m_bcmDid08             = 0x00;
  uint16_t                   m_bcmActiveTx          = 0x242;
  std::wstring               m_antiPinchBackupPath;

  // Wizard 5: SAS 0.0 deg Steering Angle Calibration
  bool                       m_sasAngleValid        = false;
  float                      m_sasAngleDeg          = 0.0f;
  std::wstring               m_sasStatusNote        = L"Center steering wheel straight ahead (RPM == 0, Key ON) and click [READ LIVE SAS ANGLE] or [CALIBRATE SAS 0.0\u00B0].";
};

} // namespace cim_suite
} // namespace gd_studio
