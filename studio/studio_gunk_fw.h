/*
 * GunkDongleStudio(TM) v2.4.5 - Tab 1: "Gunk Modules" (1-Pass Zero-DTC Module Flasher)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Modules (2003-2006 Saab 9-3 / 9440):
 *   - [Check Car & Module Status] ($1A CB/C1/DB + $1A F7 -> OEM SW PN + STOCK vs GUNK v2.5 badges)
 *   - [Gunk All Un-Gunked Modules] + 1-Pass Battery-Tender-gated [Gunk This Module]:
 *       0: 03_CIM (12842079AA): Unplugged-SCL + ISM Coil Safety + MAUTO Shifters + Comfort + 5-ISK + No-ICM
 *       1: 05_REC (12772126AE): 3x CHMSL Strobe (0xFE54 gap-blanked) + 3-Mode Smart LED + Voltage Reg
 *       2: 04_UEC (12783250BE): <28 mph Upstream Cornering Fogs + 3-Mode Smart LED + 12.6V Bulb-Saver
 *       3: 16_ACC (12758248CA): Post-Crank VBAT>=12.0V Flap-Safe ACC Start + Speed==0 Warmup Windows
 */
#pragma once

#include "studio_backend.h"
#include "studio_sec_local.h"
#include "gunk_fw_patches.h"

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
class CimSuiteController;
}

namespace gunk_fw {

static constexpr UINT WM_APP_GUNK_FW_REFRESH = WM_APP + 42;

enum GunkFwTarget : int {
  GFW_TGT_REC = 0, // 05_REC 12772126AE (I-Bus 0x249/0x649, 240B chunks + $AE F0)
  GFW_TGT_UEC = 1, // 04_UEC 12783250BE (I-Bus 0x24F/0x64F, 240B chunks + $AE F0)
  GFW_TGT_ACC = 2, // 16_ACC 12758248CA (I-Bus 0x245/0x645, 512B chunks)
};

enum GunkFwWorkerState : int {
  GFW_WK_IDLE             = 0,
  GFW_WK_TUNING_OPT       = 1,
  GFW_WK_FLASHING         = 2,
  GFW_WK_PAUSED_UNPLUGGED = 3,
};

struct GunkFwUiFonts {
  Gdiplus::Font *fHdr      = nullptr;
  Gdiplus::Font *fBody     = nullptr;
  Gdiplus::Font *fBodyBold = nullptr;
  Gdiplus::Font *fSub      = nullptr;
  Gdiplus::Font *fSubBold  = nullptr;
};

using GunkFwRegisterHitFn = std::function<int(const Gdiplus::RectF &rc, std::function<void()> onClick)>;
using GunkFwSetStatusFn   = std::function<void(const std::wstring &msg, Gdiplus::ARGB col)>;
using GunkFwModalGuardFn  = std::function<void(bool enteringModal)>;

class GunkFirmwareController {
public:
  GunkFirmwareController();
  ~GunkFirmwareController();

  void init(HWND hwnd,
            DongleSession *session,
            cim_suite::CimSuiteController *cimCtrl,
            GunkFwSetStatusFn statusCb,
            GunkFwModalGuardFn modalCb,
            std::function<void(int)> jumpSettingsModCb = nullptr);
  void shutdown();
  void setAllCardsCollapsed(bool collapsed);

  bool isJobOrPauseActive() const;
  bool isWorkerBusy() const { return m_workerState.load() != GFW_WK_IDLE; }

  // Shared Bench Mode & Per-Module GUNKED Status (0=CIM, 1=REC, 2=UEC, 3=ACC)
  bool isBenchMode() const { return m_benchMode.load(); }
  void setBenchMode(bool en) { m_benchMode.store(en); requestUiRefresh(); }
  bool isModuleGunked(int modIdx0To3) const;
  void markModuleGunked(int modIdx0To3, bool gunked = true, uint8_t schemaVer = kGunkOptSchemaVer);
  std::wstring getModuleOemSwPn(int modIdx0To3) const;

  void actionCheckCarAndModuleStatus();
  void actionGunkAllUngunkedModules();

  void onDongleConnected();
  void onHotplugPollTick();

  float renderTab(Gdiplus::Graphics &g,
                  float contentX,
                  float startY,
                  float contentW,
                  float scale,
                  const GunkFwUiFonts &fonts,
                  const GunkHelloInfoRsp &hello,
                  const GunkDongTelemetryRsp &telem,
                  bool dongleConnected,
                  GunkFwRegisterHitFn regHit);

private:
  void requestUiRefresh();
  void notifyStatus(const std::wstring &msg, Gdiplus::ARGB col);
  void launchWorker(std::function<void()> fn, GunkFwWorkerState st = GFW_WK_TUNING_OPT);

  // Locate local .gbf driver + app from Local Vault Packages\*.zip or Desktop SPS dump
  bool locateModuleSpsPair(GunkFwTarget tgt,
                           std::vector<uint8_t> &outDriverGbf,
                           std::vector<uint8_t> &outAppGbf,
                           std::wstring &outDesc,
                           std::wstring &outErr);
  void actionBrowseModuleGbf(GunkFwTarget tgt);
  void actionStartModuleFlash(GunkFwTarget tgt, bool restoreStock, bool isResume = false);
  void executeGbfStreamFlashInWorker(GunkFwTarget tgt,
                                     std::vector<uint8_t> driverGbf,
                                     std::vector<uint8_t> targetAppGbf,
                                     bool isResume,
                                     uint32_t resumeStreamOff);

  // WAL persistence for unplug-safe I-Bus GBF stream flashing
  std::wstring getWalPath() const;
  bool saveWal(GunkFwTarget tgt,
               const std::vector<uint8_t> &driverGbf,
               const std::vector<uint8_t> &targetAppGbf);
  bool loadWal(GunkFwTarget &outTgt,
               std::vector<uint8_t> &outDriverGbf,
               std::vector<uint8_t> &outTargetAppGbf,
               uint32_t &outAppCrc32) const;
  void clearWal() const;

  HWND                            m_hwnd    = nullptr;
  DongleSession                  *m_session = nullptr;
  cim_suite::CimSuiteController  *m_cimCtrl = nullptr;
  GunkFwSetStatusFn               m_setStatus;
  GunkFwModalGuardFn              m_modalGuard;
  std::function<void(int)>        m_jumpSettingsMod;

  mutable std::mutex              m_mtx;
  std::thread                     m_worker;
  std::atomic<int>                m_workerState{GFW_WK_IDLE};
  std::atomic<bool>               m_abortFlag{false};
  std::atomic<bool>               m_benchMode{false};
  std::atomic<int>                m_progressPct{0};
  std::wstring                    m_progressStage = L"Idle";

  // 7 Module Cards (0=CIM, 1=REC, 2=UEC, 3=ACC, 4=BCM, 5=Doors, 6=MIU)
  bool                            m_collapseCim   = false;
  bool                            m_collapseRec   = false;
  bool                            m_collapseUec   = false;
  bool                            m_collapseAcc   = false;
  bool                            m_collapseBcm   = true;
  bool                            m_collapseDoors = true;
  bool                            m_collapseMiu   = true;

  // Live detected Car & Module Status ($1A CB/C1 + $1A F7 probe)
  bool                            m_probed[4]     = {false, false, false, false};
  bool                            m_online[4]     = {false, false, false, false};
  bool                            m_detected[4]   = {false, false, false, false};
  uint8_t                         m_schemaVer[4]  = {0, 0, 0, 0};
  std::wstring                    m_oemSwPn[4]    = {L"12842079AA", L"12772126AE", L"12783250BE", L"12758248CA"};
  std::wstring                    m_tunerSummary  = L"Click [CHECK CAR & MODULE STATUS] to probe OEM SW & STOCK vs GUNK v2.5 badges across CIM, REC, UEC & ACC.";

  // Default 1-pass seed options (runtime-editable in <1s in Tab 2 Extra Factory Options!)
  bool                            m_recEn         = true;
  uint8_t                         m_recPulses     = 3;
  uint8_t                         m_recSpeedMode  = 0;
  uint8_t                         m_recCooldownS  = 6;
  std::wstring                    m_recManualPath;

  bool                            m_uecCornerEn   = true;
  uint8_t                         m_uecMaxMph     = 28;
  bool                            m_uecAccompEn   = true;
  uint8_t                         m_uecAccompS    = 25;
  bool                            m_uecDeconflictSportTap = true;
  std::wstring                    m_uecManualPath;

  bool                            m_accStartEn    = true;
  uint8_t                         m_accWinMode    = 1;
  uint8_t                         m_accWinMask    = 0x03;
  uint8_t                         m_accCoolantC   = 55;
  bool                            m_accParkedOnly = true;
  std::wstring                    m_accManualPath;

  // Unplug recovery state
  bool                            m_hasRecoveryWal = false;
  GunkFwTarget                    m_recoveryTgt    = GFW_TGT_REC;
  uint32_t                        m_recoveryOff    = 0;
  std::atomic<bool>               m_waitingReplug{false};
};

} // namespace gunk_fw
} // namespace gd_studio
