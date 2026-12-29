/*
 * GunkDongleStudio(TM) v2.4 - Offline GlobalTIS (1998-2011 Saab 9-3 & 9-5) Extractor & Supersession Gate
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * STRICT ARCHITECTURAL & LEGAL GUARANTEES:
 *   - ZERO embedded OEM binaries, .gbf/.utl/.bin files, .jar archives, or GlobalTIS DBs.
 *   - 100% Passive Read-Only extraction from the user's locally installed GlobalTIS directory
 *     into %LOCALAPPDATA%\GunkDongleStudio\Packages\ (NEVER modifies any GlobalTIS file).
 *   - Zero network traffic, zero LoadLibrary on OEM DLLs, zero raw $27 seed/key display.
 */
#pragma once

#include "studio_backend.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace gd_studio {
namespace globaltis_import {

struct SpsHwSupersessionEntry {
  std::string              hw_pn;               // Normalized $1A CB Hardware PN (e.g. "12842079")
  std::string              controller;          // Short controller tag (e.g. "CIM", "ECM", "TCM", "REC")
  uint32_t                 latest_ecuid   = 0;
  uint32_t                 release_date   = 0;  // YYYYMMDD
  std::string              latest_sw_pn;        // Primary latest OEM SW PN
  std::vector<std::string> latest_sw_list;      // All SW PNs in latest ECUID package
  std::wstring             zip_file_name;       // Filename inside %LOCALAPPDATA%\GunkDongleStudio\Packages
  std::string              models;              // e.g. "9-3 (9440)" / "9-5 (9600)"
  uint16_t                 min_year       = 0;
  uint16_t                 max_year       = 0;
};

struct CatalogSummary {
  bool         loaded        = false;
  uint32_t     package_count = 0;
  uint32_t     hw_pn_count   = 0;
  uint32_t     blob_count    = 0;
  uint16_t     min_year      = 1998;
  uint16_t     max_year      = 2011;
  std::wstring catalog_path;
  std::wstring global_tis_root;
};

enum class SpsGateDecision : uint8_t {
  PROCEED_NORMAL              = 0, // Live SW already latest (or catalog/live PN unavailable)
  UPGRADE_LATEST_WITH_GUNKMOD = 1, // 1-Pass Upgrade to Latest Local SPS + Apply Gunk Mod in RAM
  UPGRADE_LATEST_STOCK_ONLY   = 2, // Update to Latest Stock SPS Only
  CANCELLED                   = 3  // User cancelled at gate
};

using ExtractProgressFn = std::function<void(int pct, const std::wstring &stage)>;

// Auto-detects installed GlobalTIS root (e.g. C:\Program Files (x86)\GlobalTIS)
std::wstring detectLocalGlobalTisRoot(const std::wstring &preferredHint = L"");

// Resolves %LOCALAPPDATA%\GunkDongleStudio\Packages\saab_1998_2011_catalog.json
std::wstring getCatalogJsonPath(bool createDirs = false);

// Passively extracts all 1998-2011 Saab 9-3 (9400/9440) & 9-5 (9600/9650) SPS .zip packages,
// builds saab_1998_2011_catalog.json, and caches multi-platform $27 security tables into sec_local.
bool extractAllSaab1998To2011FromGlobalTis(const std::wstring &globalTisRootOrEmpty,
                                           ExtractProgressFn onProgress,
                                           CatalogSummary &outSummary,
                                           std::wstring &outMessage);

// Reloads/queries cached saab_1998_2011_catalog.json summary
CatalogSummary queryCatalogSummary(bool forceReload = false);

// Looks up latest OEM SPS supersession package for a given $1A CB Hardware Part Number
bool lookupLatestSpsForHardwarePn(const std::string &rawHwPn,
                                  SpsHwSupersessionEntry &outEntry);

// Probes live $1A CB (HW PN) & $1A C1 / $1A 95 (SW PN) over hardware ISO-TP (best-effort non-destructive)
bool probeLiveModuleHwAndSwPn(DongleSession &session,
                              uint8_t bus,
                              uint32_t txId,
                              uint32_t rxId,
                              std::string &outHwPn,
                              std::string &outSwPn);

// "Latest OEM SPS Firmware First" Gate across CIM, Gunk Firmware, TCM, and ECM wizards:
// Compares module's live $1A C1 SW PN against saab_1998_2011_catalog.json for its $1A CB HW PN.
SpsGateDecision evaluateLatestOemSpsGate(HWND hwnd,
                                         const std::wstring &moduleTitle,
                                         const std::string &liveHwPn,
                                         const std::string &liveSwPn,
                                         bool canOnePassGunkMod,
                                         std::function<void(bool)> modalGuard,
                                         SpsHwSupersessionEntry &outLatestEntry,
                                         std::wstring &outLatestZipFullPath);

} // namespace globaltis_import
} // namespace gd_studio
