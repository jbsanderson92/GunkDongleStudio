/*
 * GunkDongleStudio(TM) & Gunk68K(TM) v3.0.0 - Smart 32 MB 68K Card Auto-Finder &
 * Mandatory 1-Click Offline Workspace Preparation Gate
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Enforces mandatory pre-launch workspace integrity before Gunk68K can run
 * (whether clicked from DongleSuite93BLS.exe OR double-clicked in Explorer):
 *   1. 32 MB (33,554,432 B) .cow-backed working clone gunk_tech2_work.bin + .cow overlay
 *   2. Multi-year Virtual-TIS calibration index / container gunk_my03_11.gpack (SHA-256 verified)
 *   3. Offline Security Access tables (sec_vault.bin, deterministic $27 self-test verified)
 */
#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace gd_studio {
namespace workspace_prep {

struct Found68kCardCandidate {
  std::wstring path;
  uint32_t     reset_ssp     = 0U;
  uint32_t     reset_pc      = 0U;
  bool         has_candi_sig = false;
  bool         has_cis_sig   = false;
  std::wstring summary;
};

struct WorkspaceAuditReport {
  bool         ready              = false;
  bool         work_card_ok       = false;
  bool         cow_overlay_ok     = false;
  bool         gpack_ok           = false;
  bool         sec_vault_ok       = false;
  bool         manifest_sha_ok    = false;
  uint32_t     gpack_cal_count    = 0U;
  uint32_t     gpack_size_bytes   = 0U;
  std::wstring work_card_path;
  std::wstring cow_path;
  std::wstring gpack_path;
  std::wstring eprom_path;
  std::string  work_card_sha256;
  std::string  gpack_sha256;
  std::wstring missing_reason;
};

// Validates exact 33,554,432-byte (32 MB) 68EC020 PCMCIA card image by size + 68K SSP/PC/CANdi/CIS signature
// (regardless of filename). Never mutates the inspected file.
bool verify32Mb68kPcmciaFile(const std::wstring &filePath, Found68kCardCandidate *outInfo = nullptr);
bool verify32Mb68kPcmciaHeaderBytes(const uint8_t *head64,
                                    uint64_t fileSize,
                                    const uint8_t *candiHdr80OrNull,
                                    Found68kCardCandidate *outInfo = nullptr);

// Scans Suite directory, %LOCALAPPDATA%\GunkSuite, Desktop, Downloads, Documents, and mounted USB/SD volumes
std::vector<Found68kCardCandidate> autoFind32Mb68kCardImages(const std::wstring &extraSearchDir = L"");
std::vector<std::wstring> autoFindLocalCalibrationFolders(const std::wstring &extraSearchDir = L"");
std::wstring autoFind256KbEpromImage(const std::wstring &hintDir = L"");

// Audits %LOCALAPPDATA%\GunkSuite (or portable_data\) workspace files and verifies SHA-256 / CRC checksums.
WorkspaceAuditReport verifyGunk68kWorkspaceReady(const std::wstring &overrideRootDir = L"");

// Headless deterministic workspace builder (used by both the 1-Click Wizard and automated C++17 tests).
bool prepareGunk68kWorkspaceHeadless(
    const std::wstring &src32MbCardPath,
    const std::wstring &srcCalibrationFolder,
    const std::wstring &optSrc256KbEpromPath,
    const std::wstring &optSrcSecurityLibOrDir,
    const std::wstring &overrideWorkspaceRootDir,
    const std::function<void(int pct, const std::wstring &step)> &progressCb,
    WorkspaceAuditReport &outAudit,
    std::wstring &outError);

// Interactive Dark-DWM Owner-Drawn 1-Click "Prepare Gunk68K & Offline Calibration Workspace" Setup Wizard.
// Returns true ONLY if the workspace is built and passes full checksum verification.
bool ensureGunk68kWorkspaceOrRunWizard(HWND hParent, float dpiScale = 1.0f);

} // namespace workspace_prep
} // namespace gd_studio
