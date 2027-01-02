/*
 * GunkDongleStudio(TM) v2.4.5 - Tab 2: "Extra Factory Options" (<1s $3B F7 + OEM DIDs + 1-Click Garage Undo)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once

#include "studio_backend.h"
#include "studio_gunk_fw.h"
#include "studio_og95_kw82.h"
#include "gunk_mod_option_block.h"

#include <objidl.h>
#include <gdiplus.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace gd_studio {
namespace extra_factory {

enum ExtraModuleSel : int {
  EX_MOD_CIM       = 0,
  EX_MOD_REC       = 1,
  EX_MOD_UEC       = 2,
  EX_MOD_ACC       = 3,
  EX_MOD_BCM_DOORS = 4,
};

struct ExtraOptFonts {
  Gdiplus::Font *fHdr      = nullptr;
  Gdiplus::Font *fBody     = nullptr;
  Gdiplus::Font *fBodyBold = nullptr;
  Gdiplus::Font *fSub      = nullptr;
  Gdiplus::Font *fSubBold  = nullptr;
};

using ExtraRegisterHitFn = std::function<int(const Gdiplus::RectF &rc, std::function<void()> onClick)>;
using ExtraSetStatusFn   = std::function<void(const std::wstring &msg, Gdiplus::ARGB col)>;
using ExtraModalGuardFn  = std::function<void(bool enteringModal)>;

class ExtraFactoryController {
public:
  ExtraFactoryController() = default;
  ~ExtraFactoryController();

  void init(HWND hwnd,
            DongleSession *session,
            gunk_fw::GunkFirmwareController *gunkFwCtrl,
            ExtraSetStatusFn statusCb,
            ExtraModalGuardFn modalCb);
  void shutdown();
  void setAllCardsCollapsed(bool collapsed);
  bool isBusy() const { return m_busy.load(); }

  int  selectedModule() const { return m_selModule; }
  void setSelectedModule(int idx) { m_selModule = (idx >= 0 && idx <= 4) ? idx : 0; }

  float renderTab(Gdiplus::Graphics &g,
                  float contentX,
                  float startY,
                  float contentW,
                  float scale,
                  const ExtraOptFonts &fonts,
                  bool dongleConnected,
                  ExtraRegisterHitFn regHit);

private:
  void launchTask(std::function<void()> fn);
  void notify(const std::wstring &msg, Gdiplus::ARGB col);
  bool isSelectedModuleUnlocked() const;
  bool isAutoDetectedOgPin8() const;
  bool isEffectiveOgPin8Platform() const;

  void openModuleDropdownMenu(int screenX, int screenY);
  void openWheelButtonDropdownMenu(bool isShiftUp, int screenX, int screenY);
  void actionBindLiveWheelButton(bool isShiftUp);

  void actionReadLiveGunkOption(int modIdx0To3);
  void actionApplyLiveGunkOption(int modIdx0To3);
  void actionTestMiuSportWinterIndicators();
  bool confirmExperimentalR5HardwareModal();
  void actionTestUecR5Relay2s();
  void actionToggleRemoteStartStop();

  void actionRead93BcmAndDoors();
  void actionApply93BcmAndDoors();
  void actionRead93UecAndRec();
  void actionApply93UecAndRec();
  void actionReadOg95DiceTwice();
  void actionApplyOg95DiceTwice();
  void actionRestoreOriginalCarCoding();
  void actionReadClusterHudConfig();
  void actionApplyClusterHudConfig();
  void actionUnlockFaceliftIpcFeatures();

  HWND                             m_hwnd    = nullptr;
  DongleSession                   *m_session = nullptr;
  gunk_fw::GunkFirmwareController *m_gunkFw  = nullptr;
  ExtraSetStatusFn                 m_setStatus;
  ExtraModalGuardFn                m_modalGuard;

  mutable std::mutex               m_mtx;
  std::thread                      m_worker;
  std::atomic<bool>                m_busy{false};
  std::atomic<bool>                m_bindingWheel{false};
  int                              m_selModule = EX_MOD_CIM;
  std::wstring                     m_lastNote  = L"Select a vehicle module above to read, customize, and save live comfort & lighting settings.";

  // Module 0: CIM (<1s $3B F7: Steering-Wheel MAUTO Shifter Remap + TCM Sport/Winter + Comfort + No-ICM)
  uint8_t                          m_cimMautoUpBtn   = CIM_WBTN_SEEK_UP;
  uint8_t                          m_cimMautoDnBtn   = CIM_WBTN_SEEK_DN;
  uint8_t                          m_cimMautoMute    = CIM_MAUTO_MUTE_MGATE_AUTO;
  bool                             m_cimComfortEn    = true;
  uint8_t                          m_cimFlashes      = 3;
  uint8_t                          m_cimTapMode      = 0;
  bool                             m_cimOppCancel    = true;
  bool                             m_cimNoIcm        = false;
  bool                             m_cimUnpluggedScl = true;
  bool                             m_cimPushStart    = true;
  bool                             m_cimFob4Start    = true;
  uint8_t                          m_cimTcmBtnMode   = CIM_TCM_BTN_OFF;
  bool                             m_cimDriveChime   = true;

  // [EXPERIMENTAL] Cooperative 04_UEC Relay R5 + 03_CIM Parked Remote Start (Default OFF!)
  CimR5RemoteStartConfig           m_r5Cfg{};
  bool                             m_r5HwAuto0306      = false;
  bool                             m_r5HwFuseRelay     = false;
  bool                             m_r5HwSchottkyDiode = false;
  std::wstring                     m_r5LiveStatus      = L"Default OFF \u2014 Requires 2003\u20132006 Auto + UEC Fuse 24 + Relay R5 + 15 A, >= 45 V Schottky (e.g. 15SQ045 / MBR1545)";

  // Module 1: REC (<1s $3B F7 + OEM DID $05)
  bool                             m_recStrobeEn     = true;
  uint8_t                          m_recPulses       = 3;
  uint8_t                          m_recSpeedMode    = 0;
  uint8_t                          m_recCooldownS    = 6;
  uint8_t                          m_recBulbMode     = GUNK_BULB_HALOGEN_STOCK;
  uint8_t                          m_recVoltMode     = GUNK_VREG_BULB_SAVER_12V6;
  bool                             m_recReverseWiper = false;

  // Module 2: UEC (<1s $3B F7 + OEM DID $04)
  bool                             m_uecCornerEn     = true;
  uint8_t                          m_uecMaxMph       = 28;
  bool                             m_uecAccompEn     = true;
  uint8_t                          m_uecAccompS      = 25;
  bool                             m_uecDeconflict   = true;
  uint8_t                          m_uecBulbMode     = GUNK_BULB_HALOGEN_STOCK;
  uint8_t                          m_uecVoltMode     = GUNK_VREG_BULB_SAVER_12V6;
  uint8_t                          m_uecDrlMode      = 0;
  uint8_t                          m_fmhTimerSec     = 30;
  bool                             m_headlampWasherTear = true;

  // Module 3: ACC (2-Stage Coolant-Driven ACC Start + °F/°C Sync + Window Roll-Down, <1s $3B F7)
  Acc2StageConfig                  m_accBase{};
  Acc2StageConfig                  m_accCfg{};
  bool                             m_accUseFahrenheit = true;

  // Module 4: BCM & Doors (Platform-Filtered: 03-11 9440 GMLAN vs 98-02 OG 9-3 / 98-10 OG 9-5 Pin-8)
  uint8_t                          m_bcmPlatMode        = 0U; // 0=Auto, 1=03-11 9-3 (9440), 2=OG 9-3 / OG 9-5 Pin-8
  bool                             m_collapse93BcmDoors = false;
  bool                             m_collapseOg95Pin8   = true;
  bool                             m_euFobComfortClose  = true;
  bool                             m_doorPinchOn[4]     = {true, true, true, true};
  bool                             m_autoSpeedLock12kph = false;
  bool                             m_keyOutAutoUnlock   = false;
  bool                             m_clusterHudEnable   = false;
  uint8_t                          m_clusterHudPage     = 0U;
  uint8_t                          m_clusterHudBlinks   = 3U;
  bool                             m_clusterHudUsUnits  = true;
  bool                             m_ipcTurboGaugeEn    = true;
  bool                             m_ipcShiftLightEn    = true;
  std::wstring                     m_clusterHudPreview  = L"Cluster Info HUD Standby (2007\u20132011 9-3 & 2006\u20132010 BLS)";
  og95_kw82::Og95DiceTwiceCoding   m_og95Coding{};
};

} // namespace extra_factory
} // namespace gd_studio
