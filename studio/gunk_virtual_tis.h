/*
 * GunkSuite(TM) - Shared Portable Offline Virtual TIS, Auto-SAS & Standalone Programmer Engine
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * CLEAN-ROOM PORTABLE MODULE (Windows x64 Studio + Gunk68K.exe & ESP32-P4 GunkDiag):
 *   - ZERO embedded copyrighted GM/Saab ROMs, tech2.bin bytes, .gbf blobs, or step tables.
 *   - Non-destructive 32 MB (33,554,432 B) tech2.bin validation, working clone creation,
 *     and 4 KB Copy-on-Write (.cow) sector delta overlay (source SHA-256 never changes).
 *   - Zero-click automatic Offline Security Access (SAS) via PCMCIA 0x00FE0000 (714 B)
 *     overlay and emulated RS-232 (MC68681 / QSM SCI / 16550) Virtual TIS serial framing.
 *   - Standalone Programmer: live $1A VIN + HW/SW/Cal gather across P-Bus & I-Bus, strict
 *     Cross-Flash Shield (allow 2006-2009 12803037/12803038 -> 12842079AA; block 2003-2005
 *     & 2010+ 12821667 downgrade), Stock vs Gunk-Enhanced calibration builder, mandatory
 *     512 B 93LC66A pre-flash backup, and direct GDJ2 BLKX 4 MB blkx_stage hardware flash.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "gunk_mod_option_block.h"
#include "gunkdong_blkx_proto.h"
#include "gunkdong_cobs_proto.h"

namespace gunk_vtis {

static constexpr uint32_t kTech2CardExactBytes = 33554432UL; // 32 MiB linear PCMCIA flash
static constexpr uint32_t kTech2CardMinBytes   = 8388608UL;  // 8 MiB minimum PCMCIA card
static constexpr uint32_t kTech2EpromBytes     = 262144UL;   // 256 KiB boot flash
static constexpr uint32_t kTech2SsaOffset      = 0x00FE0000UL;
static constexpr uint32_t kTech2SsaSectorBytes = 0x00010000UL;
static constexpr size_t   kTech2SsaRecordBytes = 714U;
static constexpr uint32_t kCowPageBytes        = 4096UL;
static constexpr uint32_t kCowFileMagic        = 0x574F4347UL; // "GCOW" little-endian
static constexpr uint16_t kCowFileVersion      = 0x0001U;

// ============================================================================
// Portable Cryptographic / Checksum Primitives (IEEE CRC-32, CCITT-16, SHA-256)
// ============================================================================
uint32_t crc32Ieee(const uint8_t *data, size_t len, uint32_t seed = 0UL);
uint16_t crc16CcittFalse(const uint8_t *data, size_t len);
uint16_t crc16Mcrf4xx(const uint8_t *data, size_t len, uint16_t init = 0xFFFFU);
void     sha256Compute(const uint8_t *data, size_t len, uint8_t out32[32]);
void     sha256Hex(const uint8_t *data, size_t len, char outHex65[65]);

bool verifyCim12842079ThreeBankCrc(const uint8_t *app179712, size_t len);
void updateCim12842079ThreeBankCrc(uint8_t *app179712, size_t len);

// ============================================================================
// 1. Non-Destructive 32 MB tech2.bin Working Clone & Copy-on-Write (.cow) Card
// ============================================================================
struct Tech2CardValidation {
  bool        valid            = false;
  uint64_t    file_size        = 0ULL;
  bool        exact_32mb       = false;
  bool        has_valid_header = false;
  bool        has_post_auth    = false;
  uint8_t     ssa_seeds_total  = 0U;
  uint8_t     ssa_seeds_solved = 0U;
  char        card_vin[18]     = {};
  std::string reason;
};

Tech2CardValidation validateTech2CardBuffer(const uint8_t *head64,
                                            const uint8_t *ssa714OrNull,
                                            uint64_t totalBytes,
                                            bool requireExact32Mb = true);

Tech2CardValidation validateTech2CardFile(const char *srcPathUtf8,
                                          bool requireExact32Mb = true);

// Copies srcPathUtf8 -> dstWorkPathUtf8 strictly read-only on srcPathUtf8 (never modifies src!).
// Initializes or preserves dstCowPathUtf8 Copy-on-Write delta file.
bool ensureWorkingTech2CloneFile(const char *srcPathUtf8,
                                 const char *dstWorkPathUtf8,
                                 const char *dstCowPathUtf8,
                                 bool forceRecopyBase,
                                 std::string *outErr = nullptr);

class GunkTech2CowCard {
public:
  using BaseReadFn = std::function<bool(uint32_t offset, uint8_t *dst, size_t len)>;

  GunkTech2CowCard() = default;
  ~GunkTech2CowCard();

  GunkTech2CowCard(const GunkTech2CowCard &) = delete;
  GunkTech2CowCard &operator=(const GunkTech2CowCard &) = delete;

  // Attach to a read-only memory image (e.g. 32 MB synthetic image in E2E tests)
  bool openMemoryReadOnly(const uint8_t *roBase, uint32_t sizeBytes, const char *optCowPathUtf8 = nullptr);

  // Attach to a working clone file (opened read-only for base reads; all writes stay in .cow overlay!)
  bool openWorkingFile(const char *workBinPathUtf8, const char *cowPathUtf8 = nullptr, std::string *outErr = nullptr);

  // Attach via custom base reader callback (e.g. SD_MMC paged reader on ESP32-P4)
  bool openCustomReader(uint32_t sizeBytes, BaseReadFn reader, const char *cowPathUtf8 = nullptr);

  void     close();
  bool     isOpen() const { return m_open; }
  uint32_t sizeBytes() const { return m_sizeBytes; }
  size_t   dirtyPageCount() const { return m_cowPages.size(); }

  bool readBytes(uint32_t offset, uint8_t *dst, size_t len) const;
  uint8_t read8(uint32_t offset) const;
  uint16_t readBe16(uint32_t offset) const;
  uint32_t readBe32(uint32_t offset) const;

  // All writes go strictly to the Copy-on-Write overlay (base image is NEVER mutated!)
  bool writeBytes(uint32_t offset, const uint8_t *src, size_t len);
  void writeCfiFlashByte(uint32_t cardOffset, uint8_t val);
  void writeCfiFlashWord(uint32_t cardOffset, uint16_t wordBe);
  uint8_t readPcmciaWindowByte(uint32_t cardOffset) const;

  // Instant (<1 ms) card reset: drops .cow delta pages and rewrites clean empty .cow file
  bool resetCowOverlay(std::string *outErr = nullptr);

  // Persists dirty .cow delta pages to m_cowPath (and optionally syncs SSA sector to work clone ONLY)
  bool saveCowOverlay(std::string *outErr = nullptr);
  bool loadCowOverlay(std::string *outErr = nullptr);

private:
  bool readBasePage(uint32_t pageIdx, uint8_t outPage[kCowPageBytes]) const;

  bool                                             m_open        = false;
  uint32_t                                         m_sizeBytes   = 0U;
  const uint8_t                                   *m_roMem       = nullptr;
  void                                            *m_workFp      = nullptr; // FILE*
  BaseReadFn                                       m_baseReader;
  std::string                                      m_workPath;
  std::string                                      m_cowPath;
  std::map<uint32_t, std::array<uint8_t, 4096>>    m_cowPages;

  // Emulated Intel/Sharp PCMCIA CFI flash state for 0x00FE0000..0x00FEFFFF writes
  bool     m_cfiHasPendingByte = false;
  uint32_t m_cfiPendByteOff    = 0U;
  uint8_t  m_cfiPendHi         = 0U;
  bool     m_cfiProgArmed      = false;
  uint32_t m_cfiProgOff        = 0U;
  bool     m_cfiEraseArmed     = false;
  bool     m_cfiStatusMode     = false;
  bool     m_cfiIdMode         = false;
  uint8_t  m_cfiStatusReg      = 0x80U;
};

// ============================================================================
// 2. Zero-Click Automatic Offline Security Access (SAS)
// ============================================================================
using SeedKeySolverFn = std::function<bool(uint16_t algoId, uint16_t seed, uint16_t &outKey)>;
using VinSecCodesFn   = std::function<bool(const char vin17[17], char outImmo4[4], char outInfo4[4])>;

struct SasGrantSummary {
  bool        granted         = false;
  uint8_t     seeds_total     = 0U;
  uint8_t     seeds_solved    = 0U;
  uint8_t     free_shots_left = 0U;
  char        vin[18]         = {};
  char        tis_serial[11]  = {};
  std::string detail;
};

SasGrantSummary inspectSsaRecord714(const uint8_t ssa714[kTech2SsaRecordBytes]);

// Authorizes a 714-byte SSA record in-place to POST_AUTH (0xB1 0x00, 16/16 shots).
// If the card is virgin/INIT_AUTH (0 seeds) and populateDefaultSaabSeeds==true, populates
// canonical Saab 9-3 / 9-5 module seed tuples and solves every key via keySolver so Tech 2
// immediately sees an active, non-hollow POST_AUTH Security Access grant!
bool authorizeOfflineSsa714(uint8_t ssa714[kTech2SsaRecordBytes],
                            const char *liveVin17OrNull,
                            const SeedKeySolverFn &keySolver,
                            const VinSecCodesFn &vinCodesOpt,
                            bool populateDefaultSaabSeeds,
                            SasGrantSummary &outSummary);

bool autoGrantSasOnCowCard(GunkTech2CowCard &cowCard,
                           const char *liveVin17OrNull,
                           const SeedKeySolverFn &keySolver,
                           const VinSecCodesFn &vinCodesOpt,
                           SasGrantSummary &outSummary);

// ============================================================================
// 3. Standalone Programmer Catalog, Cross-Flash Shield & Direct BLKX Stage-to-Flash
// ============================================================================
enum class GunkSpsCalMode : uint8_t {
  FACTORY_STOCK = 1, // [1] Latest Factory Stock .gbf
  GUNK_ENHANCED = 2  // [2] Gunk Enhanced .gbf (staged options + 3-bank MCRF4XX CRCs)
};

struct SpsTargetDef {
  const char *tag;        // e.g. "03_CIM"
  const char *name;       // e.g. "Column Integration Module"
  uint8_t     bus;        // 0 = P-Bus 500k, 1 = I-Bus 33.3k
  uint16_t    tx_id;      // physical request CAN ID
  uint16_t    rx_id;      // physical response CAN ID
  uint16_t    default_algo;
};

const SpsTargetDef *getSaab93SpsTargets(size_t &outCount);
const SpsTargetDef *findSaab93SpsTarget(const char *tagOrNull, uint8_t bus, uint16_t txId);

struct LiveEcuSpsInfo {
  bool     online         = false;
  char     tag[16]        = {};
  uint8_t  bus            = 0U;
  uint16_t tx_id          = 0U;
  uint16_t rx_id          = 0U;
  char     vin[18]        = {};
  uint16_t model_year     = 0U;
  uint32_t hw_pn          = 0U; // $1A 0xCB
  uint32_t sw_pn          = 0U; // $1A 0xC1
  uint32_t cal_pn         = 0U; // $1A 0xC2
  uint32_t base_pn        = 0U; // $1A 0xCC
  bool     ign_key_on     = false;
  bool     already_gunked = false;
  gd_studio::GunkModOptionBlock live_opt{};
};

struct CrossFlashVerdict {
  bool        allowed     = false;
  uint32_t    target_pn   = 0U;
  std::string reason;
};

// Enforces strict hardware/year compatibility for 03_CIM -> 12842079AA:
//   - Allows 2006-2009 12803037 / 12803038 / 12842079
//   - Blocks 2003-2005 (12787851/52, 12802313/14, 12805099, etc. or VIN MY 2003..2005)
//   - Blocks 2010+ downgrade from 12821667 / 12821667BA
CrossFlashVerdict evaluateCimCrossFlashShield(const LiveEcuSpsInfo &info);

struct ResolvedSpsCalibration {
  bool                 ready          = false;
  GunkSpsCalMode       mode           = GunkSpsCalMode::FACTORY_STOCK;
  std::string          target_tag;
  uint32_t             target_app_pn  = 0U;
  std::string          alpha_code;
  uint32_t             loader_addr    = 0U;
  std::vector<uint8_t> loader_payload; // e.g. 867 B MOD749 M16C RAM driver
  uint32_t             app_base_addr  = 0U;
  std::vector<uint8_t> app_payload;    // e.g. 179,712 B 12842079AA image
  uint32_t             app_crc32      = 0U;
  uint8_t              app_sha256[32] = {};
  bool                 three_bank_ok  = false;
  std::string          source_desc;
  std::string          error;
};

// Extracts GM v0x21 GBF blocks into a flat memory image or raw stream
bool extractMod749Loader867FromGbf(const uint8_t *gbf, size_t gbfLen, std::vector<uint8_t> &out867);
bool extractCim12842079Stock179kFromGbf(const uint8_t *gbf, size_t gbfLen, std::vector<uint8_t> &out179712);

// Resolves 03_CIM calibration (12842079AA + MOD749) from raw GBF buffers or local search directories
bool buildCim12842079SpsCalibration(const uint8_t *mod749Gbf, size_t mod749GbfLen,
                                    const uint8_t *app12842079Gbf, size_t appGbfLen,
                                    GunkSpsCalMode mode,
                                    const gd_studio::GunkModOptionBlock *optOverride,
                                    ResolvedSpsCalibration &outCal);

bool resolveCim12842079FromDirectories(const std::vector<std::string> &searchDirsUtf8,
                                       GunkSpsCalMode mode,
                                       const gd_studio::GunkModOptionBlock *optOverride,
                                       ResolvedSpsCalibration &outCal);

// Portable ISO-TP & BLKX callbacks for Standalone Programmer gather + flash handoff
using IsotpTransceiveFn = std::function<bool(uint8_t bus,
                                             uint16_t txId,
                                             uint16_t rxId,
                                             const uint8_t *txPdu,
                                             uint16_t txLen,
                                             std::vector<uint8_t> &rxOut,
                                             uint8_t *outNrc,
                                             uint32_t timeoutMs)>;

using SleepMsFn         = std::function<void(uint32_t ms)>;
using SaveCimBackupFn   = std::function<bool(const uint8_t raw512[512], const char *vin17, std::string &outPathOrNote)>;
using BlkxStageExecFn   = std::function<bool(uint8_t jobKind,
                                             const uint8_t *gdj2Img,
                                             uint32_t gdj2Len,
                                             uint32_t imgCrc32,
                                             const uint8_t imgSha256[32],
                                             std::string &outErr)>;
using SpsProgressFn     = std::function<void(int pct, const char *stageText)>;

bool gatherLiveEcuSpsInfo(const SpsTargetDef &target,
                          const IsotpTransceiveFn &isotp,
                          LiveEcuSpsInfo &outInfo);

// Reads 512 B 93LC66A shadow EEPROM over $23 with >=12 ms P3_client pacing, 1 retry on timeout,
// and strict header + 275-byte shadow validation (never accepts blank/partial buffers).
bool readValidatedCim512BackupOver23(const IsotpTransceiveFn &isotp,
                                     const SleepMsFn &sleepFn,
                                     uint8_t out512[512],
                                     std::string *outErr = nullptr,
                                     const SeedKeySolverFn &keySolver = nullptr);

// Builds a complete GDJ2 32-bit blkx_stage job image for 03_CIM (12842079AA + MOD749):
//   - [FE 01 28 00...] functional $28 on 0x101 (never raw [01/02 ...])
//   - Physical 0x245 $A5 01 -> 0xE5 -> physical 0x245 $A5 03 + 350 ms bootblock settle
//   - Bootblock $27 01/02 (algo 0x0365, zero $10 session pollution)
//   - MOD749 867 B upload ($34 0x0C0000 -> $36 00/80)
//   - GDJ_OP_COMMIT_POINT
//   - App $34 erase (0x0D0000, len 0x02BE00, 45s P2* multi-0x78 survival)
//   - 702 x 256 B $36 blocks (0x0D0000..0x0FBDFF)
//   - GDJ_OP_VERIFY_A2 ($A2 == 0xE2 0x00)
//   - GDJ_OP_RESTORE (3x [FE 01 20...] + physical $20)
bool buildCim12842079Gdj2Image(const ResolvedSpsCalibration &cal,
                               bool benchOverride,
                               uint16_t minVbatMv,
                               std::vector<uint8_t> &outGdj2,
                               uint32_t &outCrc32,
                               uint8_t outSha256[32]);

struct SpsProgramResult {
  bool        ok            = false;
  bool        blocked_guard = false;
  bool        backup_saved  = false;
  uint32_t    staged_crc32  = 0U;
  uint8_t     staged_sha256[32] = {};
  std::string backup_note;
  std::string message;
};

SpsProgramResult executeOfflineSpsCimProgram(const IsotpTransceiveFn &isotp,
                                             const SleepMsFn &sleepFn,
                                             const SaveCimBackupFn &saveBackupFn,
                                             const BlkxStageExecFn &blkxExecFn,
                                             const std::function<void(bool)> &pause68kBusFn,
                                             const std::function<void()> &sweepUCodesFn,
                                             const ResolvedSpsCalibration &cal,
                                             bool benchOverride,
                                             uint16_t minVbatMv,
                                             const SpsProgressFn &progressFn = nullptr,
                                             const SeedKeySolverFn &keySolver = nullptr);

SpsProgramResult executeOfflineSpsIbusGbfProgram(const SpsTargetDef &target,
                                                 const IsotpTransceiveFn &isotp,
                                                 const BlkxStageExecFn &blkxExecFn,
                                                 const std::function<void(bool)> &pause68kBusFn,
                                                 const std::function<void()> &sweepUCodesFn,
                                                 const ResolvedSpsCalibration &cal,
                                                 uint16_t chunkBytes,
                                                 uint16_t altAlgo,
                                                 bool postAeF0,
                                                 bool benchOverride,
                                                 uint16_t minVbatMv,
                                                 const SpsProgressFn &progressFn = nullptr);

// ============================================================================
// 4. Portable Host GDJ2 COBS Client (Used by Windows Studio, Gunk68K & E2E Tests)
// ============================================================================
using CobsRpcExchangeFn = std::function<bool(uint8_t cmd,
                                             const void *payload,
                                             uint16_t payloadLen,
                                             uint8_t &outRspCmd,
                                             std::vector<uint8_t> &outRsp,
                                             uint32_t timeoutMs)>;

using PopBlkxSeedEvtFn = std::function<bool(GdBlkxJobSeedEvt &outEvt)>;

struct HostStageRunStats {
  bool     ok             = false;
  uint8_t  final_status   = 0xFFU;
  uint8_t  final_state    = 0U;
  uint8_t  fail_step      = 0U;
  uint8_t  last_nrc       = 0U;
  uint32_t chunks_sent    = 0U;
  uint32_t bytes_staged   = 0U;
  uint32_t seeds_solved   = 0U;
  bool     committed      = false;
  std::string error;
};

// Streams a GDJ2 image into GunkDong's 4 MB blkx_stage partition (1024 B USB chunks or
// 480 B 8-chunk BLE sliding window), verifies on-chip CRC-32 + SHA-256 commit BEFORE
// any CAN TX, relays $27 keys from GD_EVT_BLKX_JOB_SEED, and monitors autonomous C6 execution.
bool runHostBlkxStageJobV2(const CobsRpcExchangeFn &rpc,
                           const PopBlkxSeedEvtFn &popSeedEvt,
                           bool isBleLink,
                           uint8_t jobKind,
                           const uint8_t *gdj2Img,
                           uint32_t gdj2Len,
                           bool benchOverride,
                           uint16_t minVbatMv,
                           const SeedKeySolverFn &keySolver,
                           const SleepMsFn &sleepFn,
                           const SpsProgressFn &progressFn,
                           HostStageRunStats &outStats);

// ============================================================================
// 5. Emulated RS-232 (MC68681 / QSM SCI / 16550) Virtual TIS Serial Responder
// ============================================================================
// Framing:
//   [0x5A ('Z'), 0xA5, cmd, len_hi, len_lo, payload[len], crc16_hi, crc16_lo]
//   Commands:
//     0x01 = VTIS_CMD_PING            -> 0x81 "GUNK_VTIS_READY"
//     0x02 = VTIS_CMD_SAS_GRANT       -> 0x82 [714 B POST_AUTH SSA sector]
//     0x03 = VTIS_CMD_SPS_REQ_INFO    -> 0x83 [LiveEcuSpsInfo + CrossFlashVerdict + matched PN]
//     0x04 = VTIS_CMD_SPS_PROGRAM_ECU -> 0x84 [status, "Programming Complete" / error]
//   Also auto-responds to legacy Tech 2 TIS2000 ASCII/hex poll bytes (0x05 ENQ -> 0x06 ACK).
enum VtisSerialCmd : uint8_t {
  VTIS_CMD_PING            = 0x01U,
  VTIS_CMD_SAS_GRANT       = 0x02U,
  VTIS_CMD_SPS_REQ_INFO    = 0x03U,
  VTIS_CMD_SPS_PROGRAM_ECU = 0x04U,

  VTIS_RSP_PING            = 0x81U,
  VTIS_RSP_SAS_GRANT       = 0x82U,
  VTIS_RSP_SPS_REQ_INFO    = 0x83U,
  VTIS_RSP_SPS_PROGRAM_ECU = 0x84U,
  VTIS_RSP_ERROR           = 0xFFU,
};

class GunkVirtualTisEngine {
public:
  GunkVirtualTisEngine() = default;

  void attachCowCard(GunkTech2CowCard *card) { m_cowCard = card; }
  void setKeySolver(SeedKeySolverFn fn) { m_keySolver = std::move(fn); }
  void setVinSecLookup(VinSecCodesFn fn) { m_vinLookup = std::move(fn); }
  void setSpsCallbacks(IsotpTransceiveFn isotp,
                       SleepMsFn sleepFn,
                       SaveCimBackupFn backupFn,
                       BlkxStageExecFn blkxFn,
                       std::function<void(bool)> pauseVmFn = nullptr,
                       std::function<void()> sweepFn = nullptr);
  void setCalibrationResolver(std::function<bool(const char *tag, GunkSpsCalMode mode, ResolvedSpsCalibration &out)> fn) {
    m_calResolver = std::move(fn);
  }

  // Zero-click hook: call whenever $1A 0x90 live VIN is observed on CAN with ignition ON!
  bool onLiveVehicleVinObserved(const char *vin17, bool ignKeyOn, SasGrantSummary *outSum = nullptr);

  // Feed 1 byte transmitted by Tech 2 68332 RS-232 UART / QSM SCI
  void feedTech2SerialTxByte(uint8_t txByte);
  void feedTech2SerialTxBuf(const uint8_t *buf, size_t len);

  // Pop 1 response byte queued back to Tech 2 68332 RS-232 UART / QSM SCI
  bool hasSerialRxForTech2() const { return m_rxReadPos < m_rxQueue.size(); }
  bool popSerialRxForTech2(uint8_t &outByte);
  void drainSerialRxForTech2(std::vector<uint8_t> &outBytes);

  // Helper to build a framed VTIS request packet (used by Gunk68K bridge & E2E tests)
  static std::vector<uint8_t> buildFramedPacket(uint8_t cmd, const uint8_t *payload, uint16_t len);
  static bool parseFramedPacket(const std::vector<uint8_t> &wire, uint8_t &outCmd, std::vector<uint8_t> &outPayload);

private:
  void handleFramedCommand(uint8_t cmd, const uint8_t *payload, uint16_t len);
  void queueFramedResponse(uint8_t rspCmd, const uint8_t *payload, uint16_t len);

  GunkTech2CowCard         *m_cowCard   = nullptr;
  SeedKeySolverFn           m_keySolver;
  VinSecCodesFn             m_vinLookup;
  IsotpTransceiveFn         m_isotp;
  SleepMsFn                 m_sleep;
  SaveCimBackupFn           m_saveBackup;
  BlkxStageExecFn           m_blkxExec;
  std::function<void(bool)> m_pauseVm;
  std::function<void()>     m_sweepUCodes;
  std::function<bool(const char *, GunkSpsCalMode, ResolvedSpsCalibration &)> m_calResolver;

  char                 m_lastVin[18] = {};
  std::vector<uint8_t> m_txAccum;
  std::vector<uint8_t> m_rxQueue;
  size_t               m_rxReadPos   = 0U;
};

// ============================================================================
// 6. v3.0.0 Mechanic Language, Non-CIM GBF BLKX Builder, MIU Guard & Forensic SRS
// ============================================================================

// Returns plain shop-mechanic title (or appends compact hex tag when techHexView==true)
std::string formatMechanicModuleTitle(const char *tag, bool techHexView = false);

struct GmRegTableRegion {
  uint32_t addr = 0U;
  uint32_t len  = 0U;
};

struct ParsedGmRegTableGbf {
  bool                          valid          = false;
  uint8_t                       n_reg          = 0U;
  uint32_t                      hdr_len        = 0U;
  uint32_t                      payload_len    = 0U;
  uint32_t                      total_unpadded = 0U;
  std::vector<GmRegTableRegion> regions;
  std::string                   error;
};

bool parseGmRegTableGbf(const uint8_t *gbf, size_t gbfLen, ParsedGmRegTableGbf &outParsed);

// Explicit 08_MIU (Gauge Cluster 0x246) odometer write-protection:
// Blocks any flash region overlapping HCS12 odometer EEPROM (0x0000..0x3FFF) or bootloaders
// and blocks $3B writes to protected odometer / immobilizer DIDs (0x4A, 0x91, 0xE0).
bool isAllowedMiuWriteDid3B(uint8_t did);
bool verifyMiuOdometerWriteProtection(const ParsedGmRegTableGbf &parsed, std::string *outErr = nullptr);

// Cross-flash hardware shield for non-CIM I-Bus modules (04_UEC, 05_REC, 16_ACC, 06_BCM, 08_MIU, 17_DDM, 18_PDM)
CrossFlashVerdict evaluateIbusModuleCrossFlashShield(const char *targetTag,
                                                     uint32_t expectedAppPn,
                                                     const LiveEcuSpsInfo &liveInfo);

// Builds a complete GDJ2 32-bit blkx_stage job image for any SW-CAN I-Bus GM_GBF_REG_TABLE module:
//   - 160 ms 12V HVWU wake -> 33.333 kbps
//   - [FE 01 3E] + [FE 01 28] on 0x101 -> physical $A5 01 / $A5 03 -> $27 (primary + optional altAlgo)
//   - GDJ_OP_COMMIT_POINT (autonomous C6 completion on +12V across USB cord yank or BLE drop!)
//   - Driver GBF ($34 + Packet #1 $36 80 0x00000000 <hdr> + GDJ_OP_UPLOAD32_GBF_STREAM + 250 ms settle)
//   - App GBF ($34 45s multi-0x78 erase + Packet #1 $36 80 0x00000000 <hdr> + GDJ_OP_UPLOAD32_GBF_STREAM)
//   - GDJ_OP_VERIFY_A2 ($A2 == 0xE2 0x00) + optional $AE F0 + GDJ_OP_RESTORE (33.3k + 3x [FE 01 20] + $20)
bool buildIbusGbfGdj2Image(uint16_t txId,
                           uint16_t chunkBytes,
                           uint16_t primaryAlgo,
                           uint16_t altAlgo,
                           bool postAeF0,
                           const uint8_t *drvGbf,
                           size_t drvGbfLen,
                           const uint8_t *appGbf,
                           size_t appGbfLen,
                           bool benchOverride,
                           uint16_t minVbatMv,
                           std::vector<uint8_t> &outGdj2,
                           uint32_t &outCrc32,
                           uint8_t outSha256[32],
                           std::string *outErr = nullptr);

// Forensic Airbag & Seatbelt SRS (SDM 0x250 / 0x257 / 0x24C) Classification & GMW3110 $04 Clear
enum class SdmLoopState : uint8_t {
  NOT_EQUIPPED = 0,
  GOOD         = 1, // 1.8 - 3.6 Ohms
  MARGINAL     = 2, // 1.3 - 1.8 or 3.6 - 4.5 Ohms
  OPEN_CIRCUIT = 3, // > 4.5 Ohms (open plug / clockspring)
  SHORTED_WIRE = 4  // < 1.3 Ohms (shorted wire / shunt bar)
};

struct SdmSquibSpec {
  uint8_t     index;
  uint16_t    pid22_primary;  // $22 00 21..2A
  uint16_t    pid22_alt;      // $22 25 01..0A
  const char *mechanic_name;
  const char *saab93_location_hint;
};

const SdmSquibSpec *getSaab93SdmSquibSpecs(size_t &outCount);
SdmLoopState        classifySdmLoopRawByte(uint8_t rawByte, bool gotResponse, float &outOhms);
std::string         formatSdmLoopValueText(SdmLoopState state, float ohms, const char *locationHint = nullptr);
const char         *describeSaab93SdmDtcPlain(uint16_t rawDtc16, uint8_t symptomByte = 0U);

struct SdmClearResult {
  bool        cleared_all   = false;
  bool        used_sid_04   = false;
  bool        used_sid_14   = false;
  bool        crash_latched = false;
  uint8_t     remaining_dtcs = 0U;
  std::string mechanic_note;
};

// Executes GMW3110 Service $04 ([04] -> 0x44) as primary clear on SDM 0x250, falling back to
// $14 FF 00 / $14 FF FF FF / $14 ONLY if SDM replies 7F 04 11 (serviceNotSupported).
bool sendSdmClearRequestGmw3110(uint16_t sdmTxId,
                                const IsotpTransceiveFn &isotp,
                                bool &outUsed04,
                                bool &outUsed14);

// ============================================================================
// 7. v3.0 Carbon Master: Live-Car Gate, Sub-250ms Fast Scan & DID 0xF8 Auto-Sync,
//    Multi-Year 2003-2011 9440 + 9460 Calibrations, CIM Crank, Cluster Info HUD & Key Wizards
// ============================================================================
static constexpr const char *kLiveCarGateBlockMsg = "CONNECT TO VEHICLE OBD PORT & TURN KEY ON";

struct LiveVehicleGateReq {
  uint8_t  target_bus       = 0U;      // 0 = P-Bus 500k, 1 = I-Bus 33.3k
  uint16_t target_tx_id     = 0x245U;
  uint16_t target_rx_id     = 0x645U;
  bool     require_ign_on   = true;
  bool     require_car_read = true;    // requires active READ CAR vehicle profile loaded
  bool     is_flash_op      = false;   // true -> >= 10,700 mV; false -> >= 10,500 mV
  uint16_t custom_min_mv    = 0U;
};

struct LiveVehicleGateState {
  bool     link_active        = false; // Active USB or BLE dongle link
  uint16_t live_vbat_mv       = 0U;    // Live OBD VBAT (0 mV on desk -> HARD BLOCKED!)
  bool     ign_on_hint        = false; // Live P-Bus/0x060 ignition hint
  uint16_t live_rpm           = 0U;
  uint16_t live_speed_kph10   = 0U;
  bool     car_profile_loaded = false; // Active READ CAR vehicle profile loaded
  char     profile_vin[18]    = {};
};

struct LiveVehicleGateVerdict {
  bool        ok            = false;
  uint16_t    measured_mv   = 0U;
  bool        ecu_responded = false;
  bool        ign_verified  = false;
  std::string ui_message;
};

// Centralized Step-0 & Pre-Commit Live-Vehicle Connection Gate shared by GunkDiag & Windows Suite:
// Requires (a) active USB/BLE link, (b) live OBD VBAT >= 10,500 mV (10,700 mV for flash),
// (c) live CAN response ($1A / $3E) from target ECU right now, and (d) active READ CAR profile.
LiveVehicleGateVerdict evaluateLiveVehicleReady(const LiveVehicleGateReq &req,
                                                const LiveVehicleGateState &state,
                                                const IsotpTransceiveFn &isotp);

// Multi-Era (2003-2011 9440 & 2006-2010 9460 BLS) Cross-Flash Shield & Calibration Builder:
//   - Era A (2003-2005 9440): 12805099AD, 12804200AA, 12805566AB
//   - Era B (2006-2009 9440 / early 9460): 12842079AA
//   - Era C (2010-2011 9440 & 9460 BLS): 12821667BA
uint8_t classifyVehiclePlatformFromVin(const char *vin17); // 1 = 9440 Saab 9-3, 2 = 9460 Cadillac BLS
uint8_t classifyCimHardwareEra(const LiveEcuSpsInfo &info, uint32_t *outCanonicalTargetPn = nullptr);

CrossFlashVerdict evaluateMultiYearCimCrossFlashShield(const LiveEcuSpsInfo &info, uint32_t targetCalPn);

bool buildMultiEraCimSpsCalibration(const uint8_t *mod749Gbf, size_t mod749GbfLen,
                                    const uint8_t *appCimGbf, size_t appGbfLen,
                                    GunkSpsCalMode mode,
                                    const gd_studio::GunkModOptionBlock *optOverride,
                                    ResolvedSpsCalibration &outCal);

// Two-Stage Ultra-Fast READ CAR + On-CIM DID 0xF8 Gunked Sweep & Auto-Heal:
//   - Stage 1 (<25 ms on 500k P-Bus): reads 03_CIM $1A 90/CB/C1/10/45/F7/F8 in one burst
//   - Stage 2 (~200 ms pipelined P+I-Bus): verifies live UEC/REC/ACC/BCM/MIU/DDM/PDM/ECM/TCM
//   - Auto-Sync: whenever live module state != 03_CIM DID 0xF8 (or swapped CIM / post-upgrade),
//     automatically unlocks 03_CIM (when Gunked) and writes updated 24B $3B 0xF8 to M16C Data Flash!
struct FastCarManifestResult {
  bool                        ok                   = false;
  GdFastCarScanRsp            scan{};
  gd_studio::GunkCarRegistry  resolved_reg{};
  bool                        auto_synced_f8       = false;
  char                        decoded_engine[24]   = {};
  char                        decoded_body[24]     = {};
  std::string                 summary;
};

bool syncCimGunkRegistryF8OverCan(const IsotpTransceiveFn &isotp,
                                  const SeedKeySolverFn &keySolver,
                                  const SleepMsFn &sleepFn,
                                  const gd_studio::GunkCarRegistry &reg,
                                  std::string *outErr = nullptr);

FastCarManifestResult gunkFastReadCarAndManifest(const CobsRpcExchangeFn &optCobsFastScanRpc,
                                                 const IsotpTransceiveFn &isotp,
                                                 const SeedKeySolverFn &keySolver,
                                                 const SleepMsFn &sleepFn,
                                                 uint16_t liveVbatMv,
                                                 bool runStage2LiveVerify = true,
                                                 bool autoSyncBackToCimF8 = true);

// CIM-Native Push-to-Start ([ Start Engine ] Button -> Authenticated $27 + $3B 0xFB on 0x245)
struct CimPushStartResult {
  bool        ok          = false;
  uint8_t     crank_state = 0U;
  uint8_t     reject_code = 0U;
  std::string message;
};

CimPushStartResult executeCimStartEngineCommand(const LiveVehicleGateState &gateState,
                                                const IsotpTransceiveFn &isotp,
                                                const SeedKeySolverFn &keySolver,
                                                const SleepMsFn &sleepFn);

// 2007-2011 9440 & 9460 Facelift IPC ($3B Feature Unlocks + SW-CAN Cluster Info HUD Text Formatter)
bool formatClusterInfoHudLine20(const GdClusterHudCfg &cfg,
                                uint16_t vbatMv,
                                int16_t coolantC,
                                int16_t ambientC,
                                uint16_t rpm,
                                char outLine21[21]);

bool executeFaceliftIpcFeatureUnlock(const LiveVehicleGateState &gateState,
                                     const IsotpTransceiveFn &isotp,
                                     const SeedKeySolverFn &keySolver,
                                     const SleepMsFn &sleepFn,
                                     bool enableTurboBoostGauge,
                                     bool enableShiftIndicator,
                                     uint8_t speedWarnMode,
                                     std::string &outMsg);

// Zero-Hex-Code Guided Key Wizards (Shared 1:1 by Handheld & Windows Suite):
//   - Wizard A: Add New Blank Key (Step 1: Verify Key #1 ON + 512B Backup + Hold ISM Gate Unlocked & Inhibit Crank;
//                                  Step 2: User swaps NEW Key #2 to ON -> Verify Blank Transport Key -> Program & Verify)
//   - Wizard B: Share Existing Key Across 2-5 Cars (Step 1: Copy Key From Donor Car over CAN;
//                                                   Step 2: Target Car Key #1 ON -> Backup -> Hold ISM Gate & Inhibit Crank ->
//                                                           Swap Donor Key #2 to ON -> Verify Live Coil IDE -> Write $3B F9/FA + Sync $3B F8)
struct GuidedKeyWizardResult {
  bool                             ok             = false;
  bool                             backup_saved   = false;
  bool                             ism_gate_held  = false;
  uint8_t                          assigned_slot  = 0U; // 2..5
  uint8_t                          detected_ide[4]= {};
  gd_studio::SavedSharedKeyProfile saved_donor{};
  std::string                      backup_note;
  std::string                      ui_prompt;
  std::string                      error;
};

GuidedKeyWizardResult executeAddBlankKeyStep1PrepareSwap(const LiveVehicleGateState &gateState,
                                                         const IsotpTransceiveFn &isotp,
                                                         const SeedKeySolverFn &keySolver,
                                                         const SleepMsFn &sleepFn,
                                                         const SaveCimBackupFn &saveBackupFn);

GuidedKeyWizardResult executeAddBlankKeyStep2ProgramNewKey(const LiveVehicleGateState &gateState,
                                                           const IsotpTransceiveFn &isotp,
                                                           const SeedKeySolverFn &keySolver,
                                                           const SleepMsFn &sleepFn,
                                                           const uint8_t optPin4[4],
                                                           bool hasPin4);

GuidedKeyWizardResult executeShareKeyStep1CopyFromDonorCar(const LiveVehicleGateState &gateState,
                                                           const IsotpTransceiveFn &isotp,
                                                           const SeedKeySolverFn &keySolver,
                                                           const SleepMsFn &sleepFn);

GuidedKeyWizardResult executeShareKeyStep2PrepareTargetSwap(const LiveVehicleGateState &gateState,
                                                            const IsotpTransceiveFn &isotp,
                                                            const SeedKeySolverFn &keySolver,
                                                            const SleepMsFn &sleepFn,
                                                            const SaveCimBackupFn &saveBackupFn,
                                                            const gd_studio::SavedSharedKeyProfile &donorKey);

GuidedKeyWizardResult executeShareKeyStep3CommitSwappedDonorKey(const LiveVehicleGateState &gateState,
                                                                const IsotpTransceiveFn &isotp,
                                                                const SeedKeySolverFn &keySolver,
                                                                const SleepMsFn &sleepFn,
                                                                const gd_studio::SavedSharedKeyProfile &donorKey,
                                                                uint8_t preferredSlot2To5 = 0U);

// ============================================================================
// 8. Brick-Proof Dual-OTA Firmware Image Validator & Host COBS Updater
// ============================================================================
using CobsSendNoReplyFn = std::function<bool(uint8_t cmd,
                                             const void *payload,
                                             uint16_t payloadLen)>;

struct HostFwOtaStats {
  bool        ok            = false;
  uint8_t     final_status  = 0xFFU;
  uint8_t     final_state   = 0U;
  uint8_t     prev_slot     = 0xFFU;
  uint8_t     target_slot   = 0xFFU;
  uint32_t    slot_capacity = 0UL;
  uint32_t    chunks_sent   = 0UL;
  uint32_t    bytes_staged  = 0UL;
  uint32_t    image_crc32   = 0UL;
  uint8_t     image_sha256[32]{};
  std::string error;
};

// Validates ESP-IDF .ino.bin / Update.bin header (magic 0xE9, segment count 1..16,
// target MCU chip_id [0x000D=ESP32-C6, 0x0012=ESP32-P4], and trailing 32-byte SHA-256).
bool validateEspFirmwareImage(const uint8_t *fwBytes,
                              size_t fwLen,
                              uint16_t expectedChipId,
                              std::string *outErr = nullptr);

// Streams an ESP32-C6 firmware image over USB-C (1024 B chunks) or BLE 5.0 (480 B 8-chunk
// sliding window) into GunkDong's inactive OTA slot (ota_0 <-> ota_1), verifies full NOR
// readback CRC-32 + SHA-256 + esp_ota_end() BEFORE switching boot slots.
bool runHostDongleFwOtaCobs(const CobsRpcExchangeFn &rpc,
                            const CobsSendNoReplyFn &sendNoReply,
                            bool isBleLink,
                            uint16_t bleMtu,
                            const uint8_t *fwBytes,
                            uint32_t fwLen,
                            uint8_t commitFlags,
                            const SpsProgressFn &progressFn,
                            HostFwOtaStats &outStats);

#if defined(_WIN32)
// Windows portable_data\ (beside .exe), GUNKSUITE_ROOT override, or %LOCALAPPDATA%\GunkSuite directory helpers
std::wstring getWindowsExeDirW();
bool         isWindowsPortableModeActive(std::wstring *outPortableDir = nullptr);
std::wstring getWindowsGunkSuiteRootDir(bool createDirs = true);
std::wstring getWindowsVaultOriginalsDir(bool createDirs = true);
std::wstring getWindowsVaultOriginalsCardDir(bool createDirs = true);
std::wstring getWindowsVaultOriginalsCalDir(bool createDirs = true);
std::wstring getWindowsVaultOriginalsSecDir(bool createDirs = true);
std::wstring getWindowsWorkingTech2Dir(bool createDirs = true);
std::wstring getWindowsWorkingTech2BinPath(bool createDirs = true);
std::wstring getWindowsWorkingTech2CowPath(bool createDirs = true);
std::wstring getWindowsWorkingTech2Boot256kPath(bool createDirs = true);
std::wstring getWindowsGunkSuiteVaultDir(bool createDirs = true);
std::wstring getWindowsGunkSuiteSpsCacheDir(bool createDirs = true);
std::wstring getWindowsGunkSuiteBackupsDir(bool createDirs = true);
std::wstring getWindowsGunkSuiteFirmwareDir(bool createDirs = true);
bool         buildPortableSuiteZip(const std::wstring &outZipPath,
                                   bool cleanShareable,
                                   std::wstring &outSummary);
std::string  wideToUtf8Str(const std::wstring &w);
std::wstring utf8ToWideStr(const std::string &s);
#endif

} // namespace gunk_vtis
