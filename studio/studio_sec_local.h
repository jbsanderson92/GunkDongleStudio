/*
 * GunkDongleStudio(TM) v2.2 - Offline Local-Install Security Vault
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * STRICT ARCHITECTURAL & LEGAL GUARANTEES:
 *   - ZERO embedded OEM binaries or hardcoded 9,984-byte step tables.
 *   - ZERO LoadLibrary calls on any OEM DLL (100% passive CreateFileW / ReadFile).
 *   - ZERO external key-calculator plugins, ZERO network access, ZERO manual key entry.
 *   - NEVER logs, formats, or displays raw $27 seed or key bytes anywhere in UI or disk.
 *   - Passively extracts 3x256x13 (9,984 B) 11-opcode step tables + optional 32 MB
 *     Tech2 card SAS/channel records from local user-installed TIS2000 / GlobalTIS /
 *     Tech2Win files (including clean-room in-memory ZIP/DEFLATE .jar extraction) and
 *     caches a machine-salted obfuscated vault at:
 *       %LOCALAPPDATA%\GunkDongleStudio\Vault\sec_vault.bin
 */
#pragma once

#include "studio_backend.h"

#include <cstdint>
#include <string>

namespace gd_studio {
namespace sec_local {

static constexpr uint16_t kAlgoAw55Tcm        = 0x032FU; // Saab 9-3 / 9-5 AW55-50SN SH7055 TCM
static constexpr uint16_t kAlgoAf40Tcm        = 0xFF02U; // AF40-6 TCM built-in 68k
static constexpr uint16_t kAlgoTrionic8Ecm    = 0xFF01U; // Trionic 8 ECM built-in 68k
static constexpr uint16_t kAlgoCim            = 0x0365U; // Saab 9-3 CIM (3x256 step table)
static constexpr uint16_t kAlgoCimSaabNative  = 0xFF31U; // Saab 9-3 CIM native $27 01 math fallback
static constexpr uint16_t kAlgoTrionic8Lvl01  = 0xFF11U; // Trionic 8 $27 01 Main level
static constexpr uint16_t kAlgoTrionic8LvlFB  = 0xFF12U; // Trionic 8 $27 FB Cal/Diag level
static constexpr uint16_t kAlgoTrionic8LvlFD  = 0xFF13U; // Trionic 8 $27 FD Full Flash & MCP level
static constexpr uint16_t kAlgoTrionic7M0     = 0xFF21U; // Trionic 7 $27 05 / $27 01 (1998-2010 variant 0)
static constexpr uint16_t kAlgoTrionic7M1     = 0xFF22U; // Trionic 7 $27 05 / $27 01 (1998-2010 variant 1)
static constexpr uint16_t kAlgoOg95Twice      = 0x0041U; // OG 9-5 TWICE step-table SecurityAccess

struct SecVaultSummary {
  bool         ready             = false;
  bool         has_step_tables   = false; // 3x256x13 (9,984 B) multi-VIN step tables
  bool         has_sas_record    = false; // 714 B authorized Tech2 SAS record
  bool         has_68k_const     = false; // Extracted 0xFF01 68k constant
  uint16_t     channel_count     = 0;
  uint8_t      sas_solved_count  = 0;
  std::wstring vault_path;
  std::wstring status_badge;
  std::wstring detail_text;
};

// Structural 11-opcode detector for contiguous 3 x 256 x 13 (9,984 B) step tables
bool findContiguousStepTables9984(const uint8_t *buf, size_t len, size_t &outOffset);

// Resolves %LOCALAPPDATA%\GunkSuite\vault_originals\security\sec_vault_original.bin (primary self-contained original backup)
std::wstring getVaultOriginalsSecurityFilePath(bool createDirs = false);

// Persists current active runtime vault into vault_originals\security\sec_vault_original.bin (or custom path)
bool saveVaultBackupToFile(const std::wstring &dstPath);

// Resolves %LOCALAPPDATA%\GunkDongleStudio\Vault\sec_vault.bin (creating directories if createDirs=true)
std::wstring getLocalVaultFilePath(bool createDirs = false);

// Resolves %LOCALAPPDATA%\GunkDongleStudio\Backups (creating directories if createDirs=true)
std::wstring getLocalBackupsDir(bool createDirs = false);

// Loads cached machine-bound vault or passively auto-discovers local TIS2000 / GlobalTIS / Tech2Win install
bool ensureLocalVaultReady(bool allowAutoDiscover = true, std::wstring *outMsg = nullptr);

// Forces a fresh passive scan of standard local Windows TIS / GlobalTIS / Tech2Win directories
bool autoDiscoverLocalInstall(std::wstring *outMsg = nullptr);

// Passively ingests a specific user-selected dllsecurity.dll, .jar archive, 33,554,432 B Tech2 .bin, or .ssa
bool ingestLocalSourcePath(const std::wstring &fileOrDirPath, std::wstring *outMsg = nullptr);

// Opens Win32 Explorer file picker (GetOpenFileNameW) for [Locate Installed TIS / Tech2Win...]
bool locateInstalledTisInteractive(HWND hwndOwner, std::wstring &outMsg);

// Returns current vault readiness summary (never contains raw seeds, keys, or table bytes)
SecVaultSummary queryVaultSummary();

// Builds transient SCV1 raw-pipe payload in RAM for USB-UART provisioning of GunkDiag handheld internal sec_nvs flash.
// Caller MUST SecureZeroMemory() the buffer immediately after serial transmission; never write unsalted to disk.
bool exportRawPipeVaultForHandheld(std::vector<uint8_t> &outPipeBlob, std::wstring *outErr = nullptr);

// Looks up GMLAN $27 algorithm ID for a given physical request/response CAN ID pair
uint16_t lookupChannelAlgo(uint16_t reqCanId, uint16_t respCanId, uint8_t reqLevel = 0x01U);

// Computes 16-bit $27 key internally in RAM without logging or exposing seed/key hex
bool computeSeedKey16Internal(uint16_t seed, uint16_t algoId, uint16_t &outKey,
                              std::wstring *outErrReason = nullptr);

struct SecZipExtractedEntry {
  std::wstring         entryName;
  std::vector<uint8_t> bytes;
};

// Passively unpacks STORED (method 0) and DEFLATE (method 8) entries from a local .zip archive in RAM
bool extractZipArchiveEntries(const std::wstring &zipPath,
                              std::vector<SecZipExtractedEntry> &outEntries,
                              std::wstring *outErr = nullptr);

// Performs full $27 SecurityAccess handshake over DongleSession hardware ISO-TP
// (includes automatic 2000 ms backoff retries on NRC 0x37 RequiredTimeDelayNotExpired,
//  and wipes transient seed/key bytes from stack before returning).
bool unlockModule27(DongleSession &session,
                    uint8_t bus,
                    uint32_t txId,
                    uint32_t rxId,
                    uint16_t algoId,
                    uint8_t reqLevel,
                    uint8_t maxNrc37Retries,
                    const std::atomic<bool> *abortFlag,
                    std::function<void(const std::wstring &)> onStageNote,
                    std::wstring &outErr);

// Post-Flash Transient U-Code Sweep ($20 ReturnToNormal + 1,500 ms bus settle, gated on RPM == 0):
// Sweeps neighbor P-Bus (500k) and I-Bus (33.3k) modules after any ECU flash, clears $28-induced
// transient U2105..U2145 lost-comm history codes ($14), and verifies zero active $A9 81 DTCs.
bool sweepPostFlashTransientUCodes(DongleSession &session,
                                   uint32_t settleMs = 1500U,
                                   std::wstring *outSummary = nullptr);

} // namespace sec_local
} // namespace gd_studio
