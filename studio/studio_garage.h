/*
 * GunkDongleStudio(TM) v2.4 - "My Garage" Auto-Cache & Read-Only Vehicle/93LC66A Snapshot Viewer
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once

#include "studio_backend.h"
#include "cim_93lc66_codec.h"
#include "cim_nvm_93lc66.h"

#include <objidl.h>
#include <gdiplus.h>

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace gd_studio {
namespace garage {

enum GaragePlatform : uint8_t {
  PLAT_93_03_06   = 0, // 2003-2006 Saab 9-3 (9440 Pre-Facelift, ICM1/2/3, MCP 1.0)
  PLAT_93_07_11   = 1, // 2007-2011 Saab 9-3 (9440 Facelift, MIU SID, MCP 1.1)
  PLAT_OG95_98_10 = 2, // 1998-2010 Saab OG 9-5 (9600, Trionic 7, Pin 8 TWICE/DICE)
  PLAT_OG93_98_02 = 3, // 1998-2002 Saab OG 9-3 (9400, Trionic 7, Pin 8 TWICE/DICE)
  PLAT_NG95_10_11 = 4, // 2010-2011 Saab NG 9-5 (9650 Global-A)
};

struct GarageModuleSnap {
  std::string tag;    // e.g. "03_CIM", "01_ECM", "02_TCM"
  std::string hw_pn;
  std::string sw_pn;
};

struct GarageVehicleRecord {
  std::string                    vin;               // 17-char VIN or template ID
  uint16_t                       model_year   = 2006;
  GaragePlatform                 platform     = PLAT_93_03_06;
  std::string                    model_label  = "9-3 (9440)";
  std::string                    trim_engine  = "2.0T B207 \u2022 MCP 1.0";
  std::string                    gearbox      = "AW55-50SN 5-Speed Auto";
  bool                           icm_present  = true;
  bool                           is_template  = false;
  std::string                    last_seen_utc;
  std::string                    cim_93lc66_backup_path;
  uint32_t                       cim_93lc66_crc32 = 0;
  std::vector<std::string>       golden_backup_paths;
  std::vector<GarageModuleSnap>  modules;
  // Original module coding hex backups for Extra Factory Options 1-click Undo ("BCM_08" -> "A401...")
  std::map<std::string, std::string> original_coding_hex;
};

struct GarageUiFonts {
  Gdiplus::Font *fHdr      = nullptr;
  Gdiplus::Font *fBody     = nullptr;
  Gdiplus::Font *fBodyBold = nullptr;
  Gdiplus::Font *fSub      = nullptr;
  Gdiplus::Font *fSubBold  = nullptr;
};

using GarageRegisterHitFn = std::function<int(const Gdiplus::RectF &rc, std::function<void()> onClick)>;
using GarageNotifyFn      = std::function<void(const std::wstring &msg, Gdiplus::ARGB col)>;

// Resolves %LOCALAPPDATA%\GunkDongleStudio\Garage
std::wstring getGarageDir(bool createDirs = false);

// Decodes a 17-character Saab YS3... VIN into year, platform, model, and engine/trim hints
void decodeSaabVinMetadata(const std::string &vin17,
                           uint16_t &outYear,
                           GaragePlatform &outPlat,
                           std::string &outModel,
                           std::string &outTrimEngine);

class GarageController {
public:
  GarageController();
  ~GarageController() = default;

  void init(HWND hwnd, GarageNotifyFn notifyCb);

  // Fast <0.6s auto-probe on plug-in (500k P-Bus $1A 90 -> fallback Pin 7 / Pin 8 K-Line)
  bool autoProbeConnectedVehicle(DongleSession &session, const GunkDongTelemetryRsp &telem);

  // Reloads all saved <VIN>.json files from %LOCALAPPDATA%\GunkDongleStudio\Garage
  void reloadSavedGarage();

  // Returns active vehicle record (persisted offline across restarts; defaults to 9-3 03-06 template if empty)
  GarageVehicleRecord getActiveVehicle() const;
  GaragePlatform getActivePlatform() const;
  std::wstring getTopBarPillText() const;

  // Selects a saved VIN or an offline platform template
  bool selectSavedVin(const std::string &vin);
  void selectOfflinePlatformTemplate(GaragePlatform plat);

  // Updates backup / coding metadata on active vehicle and saves <VIN>.json immediately
  void recordBackupFileForActiveVin(const std::wstring &backupPath, bool is93Lc66Eeprom = false);
  void saveOriginalCodingHex(const std::string &codingKey, const std::vector<uint8_t> &rawBytes, bool overwriteExisting = false);
  bool loadOriginalCodingHex(const std::string &codingKey, std::vector<uint8_t> &outBytes) const;
  bool hasAnyOriginalCodingBackup() const;

  // Garage Switcher + Read-Only Vehicle & 93LC66A XOR Snapshot Viewer Modal Overlay
  bool isViewerOpen() const { return m_viewerOpen; }
  void setViewerOpen(bool open);
  void toggleViewerOpen() { setViewerOpen(!m_viewerOpen); }

  void renderOverlayModal(Gdiplus::Graphics &g,
                          int clientW,
                          int clientH,
                          float scale,
                          const GarageUiFonts &fonts,
                          GarageRegisterHitFn regHit);

private:
  void saveVehicleJsonLocked(const GarageVehicleRecord &rec);
  bool loadVehicleJsonFile(const std::wstring &path, GarageVehicleRecord &outRec) const;
  void saveLastVinPrefLocked(const std::string &vin) const;
  std::string loadLastVinPrefLocked() const;
  void refreshReadOnly93Lc66SnapshotLocked();

  mutable std::mutex               m_mtx;
  HWND                             m_hwnd = nullptr;
  GarageNotifyFn                   m_notify;
  bool                             m_viewerOpen = false;
  GarageVehicleRecord              m_active;
  std::vector<GarageVehicleRecord> m_savedCars;

  // Read-Only 93LC66A XOR Snapshot state (100% view-only, zero edit/write risk!)
  bool                             m_roEepromValid = false;
  Cim93Lc66::Report                m_roEepromRep{};
  uint32_t                         m_roEepromCrc32 = 0;
  std::wstring                     m_roEepromFileLabel = L"No saved 512B 93LC66A backup found for this VIN yet.";
};

} // namespace garage
} // namespace gd_studio
