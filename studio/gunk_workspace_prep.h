/*
 * GunkDongleStudio(TM) & Gunk68K(TM) v3.0.0 - Smart First-Launch Importer,
 * Immutable Original Backup Vault (%LOCALAPPDATA%\GunkSuite\vault_originals\),
 * 32 MB 68K Card Validator & Automatic ESP32-P4 sec_nvs / .gpack Provisioner
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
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
  uint32_t     reset_ssp       = 0U;
  uint32_t     reset_pc        = 0U;
  bool         has_candi_sig   = false;
  bool         has_cis_sig     = false;
  bool         has_t2_hdr      = false;
  bool         byte_swapped_16 = false;
  bool         has_intact_psos = false;
  int          quality_score   = 0;
  std::wstring summary;
};

struct WorkspaceAuditReport {
  bool         ready              = false;
  bool         boot_ready         = false;
  bool         card_only_mode     = false;
  bool         work_card_ok       = false;
  bool         cow_overlay_ok     = false;
  bool         gpack_ok           = false;
  bool         sec_vault_ok       = false;
  bool         manifest_sha_ok    = false;
  bool         vault_originals_ok = false;
  bool         boot256k_ok        = false;
  uint32_t     gpack_cal_count    = 0U;
  uint32_t     gpack_size_bytes   = 0U;
  uint32_t     raw_cal_count      = 0U;
  std::wstring work_card_path;
  std::wstring cow_path;
  std::wstring gpack_path;
  std::wstring eprom_path;
  std::wstring orig_card_path;
  std::wstring orig_boot256k_path;
  std::wstring orig_gpack_path;
  std::wstring orig_raw_cals_dir;
  std::wstring orig_sec_vault_path;
  std::wstring orig_manifest_path;
  std::string  work_card_sha256;
  std::string  orig_card_sha256;
  std::string  orig_boot256k_sha256;
  std::string  gpack_sha256;
  std::string  sec_vault_sha256;
  std::wstring status_banner;
  std::wstring missing_reason;
};

// Validates exact 33,554,432-byte (32 MB) 68EC020 / MC68332 PCMCIA card image
// (supports linear-flash CIS tuples, byte-swapped 16-bit words, T2 / opsys.dwn / POST headers,
//  68K vector tables, and embedded bus co-processor sub-ROMs). Never mutates the inspected file.
bool verify32Mb68kPcmciaFile(const std::wstring &filePath, Found68kCardCandidate *outInfo = nullptr);
bool verify32Mb68kPcmciaHeaderBytes(const uint8_t *head64,
                                    uint64_t fileSize,
                                    const uint8_t *candiHdr80OrNull,
                                    Found68kCardCandidate *outInfo = nullptr);

// Validates an exact 262,144-byte (256 KB) MC68332 boot flash image (scores real POST boot ROMs highest).
bool verify256KbBootRomFile(const std::wstring &filePath, int *outQualityScore = nullptr);

// Recursive auto-discovery across %LOCALAPPDATA%\GunkSuite, Suite dir, Desktop, Documents, Downloads,
// local calibration folders, and removable USB/SD volumes.
std::vector<Found68kCardCandidate> autoFind32Mb68kCardImages(const std::wstring &extraSearchDir = L"");
std::vector<std::wstring> autoFindLocalCalibrationFolders(const std::wstring &extraSearchDir = L"");
std::wstring autoFind256KbEpromImage(const std::wstring &hintDir = L"");
std::wstring autoFindSecuritySourceFile(const std::wstring &extraSearchDir = L"");

// Audits %LOCALAPPDATA%\GunkSuite\vault_originals\ + tech2_work\ workspace files and SHA-256 digests.
// Purely read-only (never creates directories or writes files during verification).
// Set verifyFull32MbSha256=true for deterministic full-file 32 MB SHA-256 verification.
WorkspaceAuditReport verifyGunk68kWorkspaceReady(const std::wstring &overrideRootDir = L"",
                                                 bool verifyFull32MbSha256 = false);

// Read-only 5-second TTL cached workspace audit safe for 60 Hz WM_PAINT / UI rendering.
WorkspaceAuditReport getCachedGunk68kWorkspaceAudit(bool forceRefresh = false);
void invalidateGunk68kWorkspaceCache();

// Auto-heals missing tech2_work\ working clones from vault_originals\ outside of WM_PAINT.
void ensureGunk68kWorkingFilesFromOriginals(const std::wstring &overrideRootDir = L"");

// Headless deterministic workspace & vault_originals/ builder:
//   - Copies untouched backups into vault_originals/card/, vault_originals/calibrations/, vault_originals/security/
//   - Seals SHA-256 digests in vault_originals/manifest.json
//   - Generates tech2_work/gunk_tech2_work.bin + .cow overlay strictly from vault_originals/
bool prepareGunk68kWorkspaceHeadless(
    const std::wstring &src32MbCardPath,
    const std::wstring &srcCalibrationFolderOrFile,
    const std::wstring &optSrc256KbEpromPath,
    const std::wstring &optSrcSecurityLibOrDir,
    const std::wstring &overrideWorkspaceRootDir,
    const std::function<void(int pct, const std::wstring &step)> &progressCb,
    WorkspaceAuditReport &outAudit,
    std::wstring &outError);

// Rebuilds tech2_work\gunk_tech2_work.bin and clears .cow mutations strictly from
// vault_originals\card\card32m_original.bin with ZERO external file access!
bool restoreWorkingCardFromOriginalVault(std::wstring *outStatusMsg = nullptr,
                                         const std::wstring &overrideWorkspaceRootDir = L"");

// Smart First-Launch Flow (Fast Path -> Silent Auto-Scan & Backup -> Optional 1-Screen Raw-File Import Dialog):
//   - If forceManageDialog==true, opens the "First-Time File Import & Backup" / Manage Backup Vault dialog directly.
bool runSmartFirstLaunchVaultFlow(HWND hParent,
                                  float dpiScale,
                                  bool allowInteractiveDialog,
                                  bool forceManageDialog,
                                  std::wstring *outBannerOrToast = nullptr,
                                  bool *outDidFreshAutoImport = nullptr);

// Mandatory pre-launch check for Gunk68K (uses Smart First-Launch Flow + Raw-File Import Dialog if needed).
bool ensureGunk68kWorkspaceOrRunWizard(HWND hParent, float dpiScale = 1.0f);

// Automatic ESP32-P4 Handheld sec_nvs (0xFE0000) & SPIFFS .gpack Provisioner straight from vault_originals\:
//   - Checks GDSYNC PING + GDSYNC SEC_TEST (0x0365 0x1234 -> 0xDB24, 0x034F, 0xFF00, 0x0342, 0x0339)
//   - Checks [P4PUSH_STATUS] spiffs_gpack_ok
//   - Pushes missing/unverified sec_nvs and/or gunk_my03_11.gpack over USB serial without touching user NVS/backups.
struct HandheldAutoProvisionReport {
  bool         handheld_detected  = false;
  bool         sec_nvs_verified   = false;
  bool         sec_nvs_pushed     = false;
  bool         gpack_verified     = false;
  bool         gpack_pushed       = false;
  uint16_t     key_0365_1234      = 0U;
  uint16_t     key_034f_1234      = 0U;
  uint16_t     key_ff00_1234      = 0U;
  uint16_t     key_0342_1234      = 0U;
  uint16_t     key_0339_1234      = 0U;
  std::wstring com_port;
  std::wstring summary;
};

HandheldAutoProvisionReport autoProvisionConnectedHandheldFromVault(
    const std::wstring &optExplicitComPort = L"",
    bool pushGpackIfMissing = true,
    const std::function<void(const std::wstring &)> &statusCb = nullptr,
    bool forceSecNvsPush = false);

} // namespace workspace_prep
} // namespace gd_studio
