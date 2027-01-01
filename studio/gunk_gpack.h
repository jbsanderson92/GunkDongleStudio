/*
 * GunkSuite(TM) v3.0.0 — Portable Multi-Year Onboard Calibration Container (.gpack)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * CLEAN-ROOM PORTABLE CONTAINER ENGINE (Windows x64 Suite & ESP32-P4 GunkDiag):
 *   - ZERO embedded copyrighted OEM ROMs or .gbf bytes in this module.
 *   - Indexed multi-year container ('GPK1') holding deduplicated RAM flash loaders,
 *     1-hop XOR-delta + RFC-1951 raw-Deflate compressed calibration blobs, per-blob
 *     IEEE CRC-32 + SHA-256 digests, and a CRC-32/SHA-256 sealed manifest.
 *   - Covers MY 2003-2011 Saab 9-3 (9440) and MY 2006-2010 Cadillac BLS (9460)
 *     body/chassis modules (03_CIM, 04_UEC, 05_REC, 16_ACC, 06_BCM, Doors, 08_MIU/IPC),
 *     serving BOTH [1] Latest Factory Stock Updates/Restores AND [2] Gunk Custom Upgrades.
 *   - Integrates directly with GD_CMD_FAST_CAR_SCAN (READ CAR) to flag modules with
 *     an available Newer Factory Stock Update or Gunk Custom Upgrade onboard.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

#include "gunk_mod_option_block.h"
#include "gunk_virtual_tis.h"
#include "gunkdong_cobs_proto.h"

namespace gunk_gpack {

static constexpr uint32_t kGpackMagic          = 0x314B5047UL; // "GPK1" little-endian
static constexpr uint16_t kGpackVersion        = 0x0001U;
static constexpr uint16_t kGpackNoBlob         = 0xFFFFU;
static constexpr uint32_t kGpackMaxBlobs       = 256UL;
static constexpr uint32_t kGpackMaxCals        = 256UL;
static constexpr uint32_t kGpackMaxSingleBlob  = 1572864UL;    // 1.5 MB sanity bound per blob

// GpackHeader::flags
static constexpr uint16_t GPACK_HDR_HAS_9440   = (1U << 0);
static constexpr uint16_t GPACK_HDR_HAS_9460   = (1U << 1);

// GpackBlobDesc::codec
enum GpackBlobCodec : uint8_t {
  GPACK_CODEC_STORE        = 0U, // Uncompressed raw bytes
  GPACK_CODEC_DEFLATE_RAW  = 1U, // RFC-1951 raw deflate
  GPACK_CODEC_XOR_DEFLATE  = 2U, // 1-hop prefix-XOR against base_blob_idx + RFC-1951 raw deflate
};

// GpackBlobDesc::role
enum GpackBlobRole : uint8_t {
  GPACK_ROLE_APP_GBF       = 0U,
  GPACK_ROLE_LOADER_GBF    = 1U,
};

// GpackCalEntry::platform_mask
static constexpr uint8_t GPACK_PLAT_9440       = 0x01U; // Saab 9-3NG (YS3F)
static constexpr uint8_t GPACK_PLAT_9460       = 0x02U; // Cadillac BLS (YSCB / 1G6B)
static constexpr uint8_t GPACK_PLAT_BOTH       = 0x03U;

// GpackCalEntry::era_mask
static constexpr uint8_t GPACK_ERA_A_03_05     = 0x01U; // 2003-2005
static constexpr uint8_t GPACK_ERA_B_06_09     = 0x02U; // 2006-2009 / pre-facelift
static constexpr uint8_t GPACK_ERA_C_07_11     = 0x04U; // 2007-2011 facelift / 2010-2011
static constexpr uint8_t GPACK_ERA_ALL         = 0x07U;

// GpackCalEntry::body_mask
static constexpr uint8_t GPACK_BODY_SEDAN_WAG  = 0x01U;
static constexpr uint8_t GPACK_BODY_CONVERT    = 0x02U;
static constexpr uint8_t GPACK_BODY_ALL        = 0x03U;

// GpackCalEntry::caps_flags
static constexpr uint8_t GPACK_CAP_FACTORY_STOCK = 0x01U; // Latest Factory Stock Update / Restore
static constexpr uint8_t GPACK_CAP_GUNK_CUSTOM   = 0x02U; // Synthesizes verified Gunk Custom Upgrade

#pragma pack(push, 1)
struct GpackHeader {
  uint32_t magic;            // 0x314B5047 ("GPK1")
  uint16_t version;          // 1
  uint16_t flags;            // GPACK_HDR_*
  uint16_t blob_count;       // Number of GpackBlobDesc entries
  uint16_t cal_count;        // Number of GpackCalEntry entries
  uint32_t blob_table_off;   // Offset of GpackBlobDesc[blob_count]
  uint32_t cal_table_off;    // Offset of GpackCalEntry[cal_count]
  uint32_t data_pool_off;    // Offset of compressed blob stream
  uint32_t total_file_bytes; // Exact total .gpack byte length
  uint32_t manifest_crc32;   // IEEE CRC-32 over header[0..27] + blob table + cal table
  uint8_t  pool_sha256[32];  // SHA-256 over [data_pool_off .. total_file_bytes)
};

struct GpackBlobDesc {
  uint32_t comp_offset;      // Relative to GpackHeader::data_pool_off
  uint32_t comp_size;        // Compressed byte length in pool
  uint32_t uncomp_size;      // Uncompressed raw .gbf byte length
  uint32_t uncomp_crc32;     // IEEE CRC-32 of uncompressed raw .gbf
  uint8_t  uncomp_sha256[32];// Full SHA-256 of uncompressed raw .gbf
  uint16_t base_blob_idx;    // kGpackNoBlob (0xFFFF) unless GPACK_CODEC_XOR_DEFLATE
  uint8_t  codec;            // GpackBlobCodec
  uint8_t  role;             // GpackBlobRole
};

struct GpackCalEntry {
  uint8_t  fmod_idx;         // GdFastModIndex (GD_FMOD_CIM..GD_FMOD_PDM)
  uint8_t  sub_unit;         // 0=Primary, 1=RLDM (0x24A), 2=RRDM (0x24B)
  uint8_t  platform_mask;    // GPACK_PLAT_*
  uint8_t  era_mask;         // GPACK_ERA_*
  uint16_t my_min;           // Inclusive min model year (2003..2011)
  uint16_t my_max;           // Inclusive max model year (2003..2014)
  uint8_t  body_mask;        // GPACK_BODY_*
  uint8_t  caps_flags;       // GPACK_CAP_FACTORY_STOCK | GPACK_CAP_GUNK_CUSTOM
  uint16_t loader_blob_idx;  // Shared RAM flash loader blob index
  uint16_t app_blob_idx;     // Target calibration GBF blob index
  uint16_t primary_algo27;   // Default $27 algorithm (e.g. 0x0365, 0xFF00, 0x0342, 0x0339)
  uint16_t chunk_bytes;      // Transfer chunk size (256 CIM, 240 UEC/REC, 512 ACC/BCM/MIU/Doors)
  uint32_t target_sw_pn;     // Canonical target calibration SW part number (e.g. 12842079)
  char     alpha_code[4];    // NUL-padded suffix (e.g. "AA", "BA", "AE", "BE", "CA")
  uint32_t arch_tag_addr;    // Primary region base address (e.g. 0x0D0000, 0x004000, 0x0E0000, 0x0C0000, 0xFC0000)
  uint32_t compat_hw_pns[8]; // Compatible $1A HW / family part numbers (0-terminated)
  uint32_t older_sw_pns[4];  // Known superseded older factory SW part numbers (0-terminated)
  char     label[24];        // Compact mechanic-friendly calibration label
  uint16_t rsv_align16;      // Explicit 4-byte alignment padding (total 104 B)
};
#pragma pack(pop)

static_assert(sizeof(GpackHeader) == 64, "GpackHeader must be 64 bytes");
static_assert(sizeof(GpackBlobDesc) == 52, "GpackBlobDesc must be 52 bytes");
static_assert(sizeof(GpackCalEntry) == 104, "GpackCalEntry must be 104 bytes");

// ============================================================================
// Self-Contained RFC-1951 Raw Deflate & Gzip Unwrapper (Zero External Deps)
// ============================================================================
bool gpackInflateRaw(const uint8_t *src, size_t srcLen, std::vector<uint8_t> &outRaw, size_t expectedHint = 0U);
bool gpackDeflateRaw(const uint8_t *src, size_t srcLen, std::vector<uint8_t> &outDeflate);
bool gpackUnwrapGbfOrGzip(const uint8_t *fileBytes, size_t fileLen, std::vector<uint8_t> &outRawGbf);

// ============================================================================
// Memory-Backed (Zero-Copy XIP) & File-Backed (Streaming SPIFFS/Disk) Reader
// ============================================================================
class GpackReader {
public:
  using ReadAtFn = std::function<bool(uint32_t offset, uint8_t *dst, size_t len)>;

  GpackReader() = default;

  bool openMemory(const uint8_t *roData, size_t len, bool verifyPoolSha256 = false, std::string *outErr = nullptr);
  bool openCustom(uint32_t totalBytes, ReadAtFn reader, const char *sourceLabel = "custom",
                  bool verifyPoolSha256 = false, std::string *outErr = nullptr);
  bool openStdioFile(const char *pathUtf8, bool verifyPoolSha256 = false, std::string *outErr = nullptr);

  void        close();
  bool        isOpen() const { return m_open; }
  const char *sourceLabel() const { return m_sourceLabel.c_str(); }
  uint32_t    totalFileBytes() const { return m_hdr.total_file_bytes; }

  const GpackHeader                  &header() const { return m_hdr; }
  const std::vector<GpackBlobDesc>   &blobs() const { return m_blobs; }
  const std::vector<GpackCalEntry>   &cals() const { return m_cals; }

  // Full streaming SHA-256 audit of data_pool against GpackHeader::pool_sha256
  bool verifyFullPoolIntegrity(std::string *outErr = nullptr) const;

  // Extracts & verifies (CRC-32 + SHA-256) a single blob (automatically resolving 1-hop XOR delta)
  bool extractBlob(uint16_t blobIdx, std::vector<uint8_t> &outRaw, std::string *outErr = nullptr) const;

  // Finds best matching calibration entry for a module given live car scan context
  int findMatchingCalForModule(uint8_t fmodIdx,
                               uint8_t platformCode, // 1=9440, 2=9460
                               uint16_t modelYear,   // 2003..2014
                               bool isConvertible,
                               uint32_t liveHwPn,
                               uint32_t liveSwPn,
                               uint8_t subUnit = 0U) const;

  // Extracts loader + stock/Gunk-patched calibration ready for BLKX stage-to-flash
  bool resolveModuleCalibration(int calIdx,
                                gunk_vtis::GunkSpsCalMode mode,
                                const gd_studio::GunkModOptionBlock *optOverride,
                                std::vector<uint8_t> &outLoaderGbf,
                                std::vector<uint8_t> &outTargetAppGbf,
                                gunk_vtis::ResolvedSpsCalibration *outCimOrIbusCal,
                                std::string *outErr = nullptr) const;

private:
  bool extractBlobDepth(uint16_t blobIdx, uint8_t depth, std::vector<uint8_t> &outRaw, std::string *outErr) const;

  bool                       m_open = false;
  GpackHeader                m_hdr{};
  std::vector<GpackBlobDesc> m_blobs;
  std::vector<GpackCalEntry> m_cals;
  const uint8_t             *m_memBase = nullptr;
  size_t                     m_memLen  = 0U;
  ReadAtFn                   m_readAt;
  std::string                m_sourceLabel;
};

// ============================================================================
// READ CAR (GD_CMD_FAST_CAR_SCAN) Onboard Update & Gunk Upgrade Readiness
// ============================================================================
struct GpackModuleMatchStatus {
  bool     online                  = false;
  bool     currently_gunked        = false;
  bool     onboard_cal_found       = false;
  bool     stock_update_available  = false; // Live module has older factory SW than onboard .gpack!
  bool     stock_already_latest    = false; // Live module already matches latest factory target_sw_pn
  bool     gunk_upgrade_available  = false; // Onboard .gpack can install Gunk Custom Upgrade right now!
  bool     restore_stock_available = false; // Currently Gunked & onboard .gpack can restore Factory Stock!
  int      matched_cal_idx         = -1;
  uint32_t live_hw_pn              = 0UL;
  uint32_t live_sw_pn              = 0UL;
  uint32_t target_sw_pn            = 0UL;
  char     target_alpha[4]         = {};
  char     mechanic_badge[28]      = {};    // e.g. "STOCK UPDATE READY", "UPGRADE READY", "CUSTOM (STOCK OK)"
};

struct GpackCarReadinessReport {
  bool                   pack_loaded              = false;
  uint8_t                stock_updates_ready_cnt  = 0U;
  uint8_t                gunk_upgrades_ready_cnt  = 0U;
  uint8_t                restores_ready_cnt       = 0U;
  GpackModuleMatchStatus mods[GD_FMOD_COUNT]{};
  std::string            headline;
};

GpackCarReadinessReport evaluateCarAgainstGpack(const GpackReader &pack,
                                                const GdFastCarScanRsp &scan);

// ============================================================================
// Clean-Room .gpack Compiler (Builds gunk_my03_11.gpack From User's Local TIS Folder)
// ============================================================================
struct GpackBuildInputCal {
  GpackCalEntry        meta{};
  std::vector<uint8_t> raw_loader_gbf;
  std::vector<uint8_t> raw_app_gbf;
};

bool buildGpackContainerBuffer(const std::vector<GpackBuildInputCal> &inputs,
                               bool enableXorDeltaDedup,
                               std::vector<uint8_t> &outGpackBytes,
                               std::string *outSummary = nullptr,
                               std::string *outErr = nullptr);

// Scans a local TIS / SPS unpacked or gzipped directory tree on Windows/Host and compiles .gpack
bool compileGpackFromLocalTisDirectory(const std::string &rootDirUtf8,
                                       std::vector<uint8_t> &outGpackBytes,
                                       std::string *outSummary = nullptr,
                                       std::string *outErr = nullptr);

} // namespace gunk_gpack
