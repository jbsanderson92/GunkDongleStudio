/*
 * GunkDongleStudio(TM) v2.4 - Multi-Era Custom SID Configurator (07-11 MIU, 03-06 SID-HPD/No-ICM & T7 OpenSID)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once

#include "studio_backend.h"
#include "studio_garage.h"

#include <objidl.h>
#include <gdiplus.h>

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace gd_studio {
namespace sid_custom {

static constexpr size_t kTrionic7BinSizeBytes = 524288U; // 512 KB

struct T7OpenSidRow {
  char   short_label[5] = "Mreq"; // 4-char SID display label (NUL-terminated)
  char   symbol_name[24]= "m_Request";
  size_t file_label_off = 0;      // Offset inside 512 KB .bin if located in SID table
};

struct T7BinInspection {
  bool        valid_t7          = false;
  bool        checksum_fw_ok    = false;
  bool        checksum_fb_ok    = false;
  bool        checksum_f2_ok    = false;
  bool        has_f2_field      = false;
  bool        opensid_found     = false;
  bool        opensid_enabled   = false;
  size_t      opensid_flag_off  = 0;
  uint32_t    fw_length         = 0;
  uint32_t    sram_offset       = 0;
  uint32_t    fw_csum_file_off  = 0;
  uint32_t    stored_fw_csum    = 0;
  uint32_t    calc_fw_csum      = 0;
  uint32_t    stored_fb_csum    = 0;
  uint32_t    calc_fb_csum      = 0;
  uint32_t    stored_f2_csum    = 0;
  uint32_t    calc_f2_csum      = 0;
  std::string vin;
  std::string part_number;
  std::string sw_version;
  std::string engine_desc;
  std::vector<T7OpenSidRow> sid_rows;
};

// Inspects a 512 KB Trionic 7 .bin, parses reverse-TLV footer, verifies all 3 T7 checksums, and locates OpenSID table
bool inspectTrionic7Bin512k(const uint8_t *bin512k,
                            size_t len,
                            T7BinInspection &outInfo,
                            std::wstring *outErr = nullptr);

// Recalculates & writes FW 16-area checksum + reverse-TLV footer FB & F2 checksums in RAM and self-verifies
bool recalculateAndVerifyTrionic7Checksums512k(std::vector<uint8_t> &inoutBin512k,
                                               T7BinInspection &outVerifiedInfo,
                                               std::wstring &outErr);

// Builds a valid synthetic 512 KB clean-room T7 test image in RAM for --selftest round-trip & corruption tests
void buildSyntheticTrionic7SelfTestImage512k(std::vector<uint8_t> &outBin512k);

// Builds a clean-room 03-06 SID-HPD 115,200-baud UART text packet (sum8 mod-256 checksum)
std::vector<uint8_t> buildSidHpdTextPacket(uint8_t regionId, uint16_t subRegionId, const std::string &asciiText);

struct SidCustomFonts {
  Gdiplus::Font *fHdr      = nullptr;
  Gdiplus::Font *fBody     = nullptr;
  Gdiplus::Font *fBodyBold = nullptr;
  Gdiplus::Font *fSub      = nullptr;
  Gdiplus::Font *fSubBold  = nullptr;
};

using SidRegisterHitFn = std::function<int(const Gdiplus::RectF &rc, std::function<void()> onClick)>;
using SidSetStatusFn   = std::function<void(const std::wstring &msg, Gdiplus::ARGB col)>;
using SidModalGuardFn  = std::function<void(bool enteringModal)>;

class SidCustomController {
public:
  SidCustomController() = default;
  ~SidCustomController() = default;

  void init(HWND hwnd,
            DongleSession *session,
            garage::GarageController *garageCtrl,
            SidSetStatusFn statusCb,
            SidModalGuardFn modalCb);

  void setAllCardsCollapsed(bool collapsed);
  void focusEraForPlatform(garage::GaragePlatform plat);
  bool loadT7BinFromPath(const std::wstring &path);

  float renderTab(Gdiplus::Graphics &g,
                  float contentX,
                  float startY,
                  float contentW,
                  float scale,
                  const SidCustomFonts &fonts,
                  bool dongleConnected,
                  SidRegisterHitFn regHit);

private:
  void notify(const std::wstring &msg, Gdiplus::ARGB col);
  void actionLoadT7BinDialog();
  void actionToggleT7OpenSid();
  void actionCycleT7PresetRow(int slotIdx);
  void actionSaveT7BinDialog();
  void actionSend0711MiuPreview();
  void actionApply0306BridgeConfig();

  HWND                      m_hwnd    = nullptr;
  DongleSession            *m_session = nullptr;
  garage::GarageController *m_garage  = nullptr;
  SidSetStatusFn            m_setStatus;
  SidModalGuardFn           m_modalGuard;

  mutable std::mutex        m_mtx;
  bool                      m_collapse0711Miu  = true;
  bool                      m_collapse0306Hpd  = true;
  bool                      m_collapseT7OpenSid= true;

  // 2007-2011 08_MIU Cluster I-Bus SID Telemetry Config
  bool                      m_miuMetricUnits   = false; // false = PSI / °F, true = Bar / °C
  bool                      m_miuFields[6]     = {true, true, true, true, false, false}; // Boost, Coolant, ATF, Volts, Torque, E85%
  int                       m_miuGreetingPreset= 0;

  // 2003-2006 ICM1/2 & No-ICM SID-HPD + CIM 0x710 5 Hz Bridge Config
  bool                      m_hpdNoIcmMode     = false;
  bool                      m_hpdShowBoostPsi  = true;
  bool                      m_hpdShowAtfTemp   = true;
  bool                      m_hpdShowVoltsRpm  = true;

  // 1998-2010 OG 9-5 & 1998-2002 OG 9-3 Trionic 7 512 KB OpenSID state
  std::vector<uint8_t>      m_t7Bin;
  T7BinInspection           m_t7Info{};
  std::wstring              m_t7Path;
  int                       m_t7RowPresetIdx[6]= {0, 1, 2, 3, 4, 5}; // Mreq, Mair, Pinl, Amul, Knk, Teng
};

} // namespace sid_custom
} // namespace gd_studio
