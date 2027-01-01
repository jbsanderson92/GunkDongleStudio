/*
 * GunkDongleStudio(TM) v2.4.5 - Zero-DTC, MAUTO Shifter, SDM Airbag & 6-Tab UI Self-Test
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once

#include "cim_12842079_gunk_patches.h"
#include "gunk_boot_crc_guard.h"
#include "gunk_virtual_tis.h"
#include "gunk_fw_patches.h"
#include "gunkdong_blkx_proto.h"
#include "studio_backend.h"
#include "studio_cim.h"
#include "studio_diag_sps.h"
#include "studio_extra_factory.h"
#include "studio_globaltis_import.h"
#include "studio_gunk_fw.h"
#include "studio_local_vault_ui.h"
#include "studio_manual.h"
#include "studio_sec_local.h"
#include "studio_sid_custom.h"
#include "studio_tcm.h"
#include "studio_theme_v246.h"
#include "tcm_aw55_codec.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace gd_studio {
namespace selftest_v24 {

inline bool loadFirstZipEntryMatching(const std::wstring &zipPath,
                                      const wchar_t *subStr,
                                      std::vector<uint8_t> &outBytes) {
  outBytes.clear();
  std::vector<sec_local::SecZipExtractedEntry> entries;
  if (!sec_local::extractZipArchiveEntries(zipPath, entries)) return false;
  for (const auto &e : entries) {
    if (e.entryName.find(subStr) != std::wstring::npos && !e.bytes.empty()) {
      outBytes = e.bytes;
      return true;
    }
  }
  return false;
}

inline bool loadRawFileWin32(const std::wstring &path, std::vector<uint8_t> &outBytes) {
  outBytes.clear();
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  const DWORD sz = GetFileSize(hf, nullptr);
  if (sz == INVALID_FILE_SIZE || sz == 0U || sz > 16UL * 1024UL * 1024UL) {
    CloseHandle(hf);
    return false;
  }
  outBytes.resize(sz);
  DWORD rd = 0;
  const bool ok = (ReadFile(hf, outBytes.data(), sz, &rd, nullptr) != FALSE) && (rd == sz);
  CloseHandle(hf);
  if (!ok) outBytes.clear();
  return ok;
}

inline bool computeFileSha256Hex(const std::wstring &path, char outHex[65]) {
  std::vector<uint8_t> buf;
  if (!loadRawFileWin32(path, buf)) return false;
  uint8_t sha[32]{};
  boot_guard::computeSha256Ind(buf.data(), buf.size(), sha);
  for (int i = 0; i < 32; ++i) std::snprintf(&outHex[i * 2], 3, "%02x", sha[i]);
  outHex[64] = '\0';
  return true;
}

inline int runCoexistenceAndAntiBrickAudit(bool runLiveHardwareIfPresent, const std::wstring &portArg) {
  HANDLE hStdOut = GetStdHandle(STD_OUTPUT_HANDLE);
  bool hasPipeOut = (hStdOut != nullptr && hStdOut != INVALID_HANDLE_VALUE &&
                     GetFileType(hStdOut) != FILE_TYPE_UNKNOWN);
  if (!hasPipeOut) {
    if (AttachConsole(ATTACH_PARENT_PROCESS) || AllocConsole()) {
      FILE *fpOut = nullptr;
      freopen_s(&fpOut, "CONOUT$", "w", stdout);
      freopen_s(&fpOut, "CONOUT$", "w", stderr);
    }
  }
  auto logf = [&](const char *fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    const size_t len = static_cast<size_t>(std::min<int>(n, static_cast<int>(sizeof(line)) - 1));
    if (hasPipeOut) {
      DWORD wr = 0;
      WriteFile(hStdOut, line, static_cast<DWORD>(len), &wr, nullptr);
    } else {
      fwrite(line, 1, len, stdout);
      fflush(stdout);
    }
  };

  int failures = 0;
  int passes   = 0;
  auto check = [&](bool cond, const char *label, const char *detail = "") {
    if (cond) {
      passes++;
      logf("[PASS] %s %s\n", label, detail);
    } else {
      failures++;
      logf("[FAIL] %s %s\n", label, detail);
    }
  };

  logf("======================================================================\n");
  logf(" DongleSuite93BLS v3.0.0 - Anti-Brick, 3-Stage CRC, SRS & Virtual TIS Self-Test\n");
  logf("======================================================================\n");

  const std::wstring catPath = globaltis_import::getCatalogJsonPath(false);
  const size_t sl = catPath.find_last_of(L"\\/");
  const std::wstring pkgDir = (sl != std::wstring::npos) ? catPath.substr(0U, sl) : L"";

  // ---------------------------------------------------------------------------
  // 1. CIM 12842079AA 22-Cave Zero-Overlap, Default-ON Unplugged-SCL, Check A/B/C & 5-ISK
  // ---------------------------------------------------------------------------
  {
    struct Span { const char *name; uint32_t s; uint32_t e; };
    const Span spans[] = {
      {"OptBlock",    cim_patches::kCimCaveOptBlockOff,     cim_patches::kCimCaveOptBlockOff     + 16U},
      {"5IskSlots",   cim_patches::kCimCave5IskSlotsOff,    cim_patches::kCimCave5IskSlotsOff    + 40U},
      {"DtcMask",     cim_patches::kCimCaveDtcMaskOff,      cim_patches::kCimCaveDtcMaskOff      + 14U},
      {"TelemFlg",    cim_patches::kCimCaveTelemFlagOff,    cim_patches::kCimCaveTelemFlagOff    + 1U},
      {"RegF8Seed",   cim_patches::kCimCaveRegF8SeedOff,    cim_patches::kCimCaveRegF8SeedOff    + 24U},
      {"5IskIde",     cim_patches::kCimCave5IskIdeMatchOff, cim_patches::kCimCave5IskIdeMatchOff + sizeof(cim_patches::kCave5IskIdeMatch)},
      {"OptInit",     cim_patches::kCimCaveOptInitOff,      cim_patches::kCimCaveOptInitOff      + sizeof(cim_patches::kCaveBootOptInit)},
      {"5IskTramp",   cim_patches::kCimCave5IskOff,         cim_patches::kCimCave5IskOff         + sizeof(cim_patches::kCave5IskTrampoline)},
      {"Comfort",     cim_patches::kCimCaveComfortOff,      cim_patches::kCimCaveComfortOff      + sizeof(cim_patches::kCaveComfortBlinker)},
      {"1aF7",        cim_patches::kCimCave1aF7Off,         cim_patches::kCimCave1aF7Off         + sizeof(cim_patches::kCave1aF7Handler)},
      {"1aF8",        cim_patches::kCimCave1aF8Off,         cim_patches::kCimCave1aF8Off         + sizeof(cim_patches::kCave1aF8Handler)},
      {"1aF9",        cim_patches::kCimCave1aF9Off,         cim_patches::kCimCave1aF9Off         + sizeof(cim_patches::kCave1aF9Handler)},
      {"3bF7",        cim_patches::kCimCave3bF7Off,         cim_patches::kCimCave3bF7Off         + sizeof(cim_patches::kCave3bF7Handler)},
      {"3bF8",        cim_patches::kCimCave3bF8Off,         cim_patches::kCimCave3bF8Off         + sizeof(cim_patches::kCave3bF8Handler)},
      {"3bF9",        cim_patches::kCimCave3bF9Off,         cim_patches::kCimCave3bF9Off         + sizeof(cim_patches::kCave3bF9Handler)},
      {"1aFa",        cim_patches::kCimCave1aFaOff,         cim_patches::kCimCave1aFaOff         + sizeof(cim_patches::kCave1aFaHandler)},
      {"3bFa",        cim_patches::kCimCave3bFaOff,         cim_patches::kCimCave3bFaOff         + sizeof(cim_patches::kCave3bFaHandler)},
      {"1aFb",        cim_patches::kCimCave1aFbOff,         cim_patches::kCimCave1aFbOff         + sizeof(cim_patches::kCave1aFbHandler)},
      {"3bFb",        cim_patches::kCimCave3bFbOff,         cim_patches::kCimCave3bFbOff         + sizeof(cim_patches::kCave3bFbHandler)},
      {"DataFlash",   cim_patches::kCimCaveDataFlashOff,    cim_patches::kCimCaveDataFlashOff    + sizeof(cim_patches::kCaveM16cDataFlashF8)},
      {"CrankSeq",    cim_patches::kCimCaveCrankSeqOff,     cim_patches::kCimCaveCrankSeqOff     + sizeof(cim_patches::kCaveCimCrankSequencer)},
      {"ColdBoot",    cim_patches::kCimCaveColdBootOff,     cim_patches::kCimCaveColdBootOff     + sizeof(cim_patches::kCaveUnpluggedSclColdBoot)},
      {"Solenoid",    cim_patches::kCimCaveSolenoidOff,     cim_patches::kCimCaveSolenoidOff     + sizeof(cim_patches::kCaveUnpluggedSclSolenoid)},
      {"DtcFilt",     cim_patches::kCimCaveDtcFilterOff,    cim_patches::kCimCaveDtcFilterOff    + sizeof(cim_patches::kCaveDtcAllowFilter)},
      {"NoIcmTelem",  cim_patches::kCimCaveNoIcmTelemOff,   cim_patches::kCimCaveNoIcmTelemOff   + sizeof(cim_patches::kCaveNoIcmTelemetry)},
      {"MautoShift",  cim_patches::kCimCaveMautoShiftOff,   cim_patches::kCimCaveMautoShiftOff   + sizeof(cim_patches::kCaveMautoWheelShifter)},
      {"MautoSid",    cim_patches::kCimCaveMautoSidOff,     cim_patches::kCimCaveMautoSidOff     + sizeof(cim_patches::kCaveMautoRightSidMute)},
      {"TcmMode",     cim_patches::kCimCaveTcmDriveOff,     cim_patches::kCimCaveTcmDriveOff     + sizeof(cim_patches::kCaveTcmDriveMode)},
      {"1aTbl",       cim_patches::kCimCave1aTblOff,        cim_patches::kCimCave1aTblOff        + 54U * 18U},
      {"3bTbl",       cim_patches::kCimCave3bTblOff,        cim_patches::kCimCave3bTblOff        + 47U * 18U},
    };
    bool zeroOverlap = true;
    const size_t nSpans = sizeof(spans) / sizeof(spans[0]);
    for (size_t i = 0; i < nSpans; ++i) {
      if (spans[i].s < cim_patches::kCimCaveTotalSpanOff || spans[i].e > cim_patches::kCimCaveTotalSpanEnd) {
        zeroOverlap = false;
      }
      for (size_t j = i + 1U; j < nSpans; ++j) {
        if (spans[i].s < spans[j].e && spans[j].s < spans[i].e) {
          zeroOverlap = false;
        }
      }
    }
    check(zeroOverlap, "CIM 12842079AA 30 Code-Cave & DID Table Intervals (0x0F0090..0x0F1760): Zero Byte Overlaps");

    // Verify Unplugged-SCL is ON BY DEFAULT in GunkModOptionBlock
    const GunkModOptionBlock defOpt = makeDefaultCimOptionBlock();
    const bool defSclOn = isCimUnpluggedSclEnabled(defOpt) &&
                          ((defOpt.flags & kCimOptFlagUnpluggedScl) == kCimOptFlagUnpluggedScl) &&
                          ((defOpt.param3 & kCimOptP3HasUnpluggedSclBit) == kCimOptP3HasUnpluggedSclBit) &&
                          ((defOpt.nv_packed & 0x81U) == 0x01U);
    check(defSclOn, "CIM Unplugged-SCL Delete Default ON (flags|=0x20, nv_packed bit0=1, zero post-flash setup)");

    // Check A (open SCL Pin 10/11 bits & transient 0x0E53 bit 0) + Check B (sleeping TCM at LOCK) + Check C (0% duty)
    uint8_t sol0E35 = 0x00U, sync0D53 = 0x00U;
    // Check A + B: 0x0E53 = 0x07 (bit 0 transient timeout SET + 0x06 active), open Pin 10/11 setting bit 7 & bit 0
    // on 0x0E44 (0x89 -> &0x78 == 0x08) and 0x0E45 (0xF1 -> &0x78 == 0x70), Automatic car (0x1328 = 0x01),
    // SLEEPING 02_TCM at LOCK (0x1053 = 0x02 P-Bus asleep, 0x08D4 = 0x00, 0x1124 = 0x00, 0x08FB = 0x00, 0x08F3 = 0x00):
    const bool unlock1stInsert = evalCimUnpluggedSclSolenoid(
        true, /*canSleep1053=*/0x02U, /*ismUart0E53=*/0x07U,
        /*ismSw0E44=*/0x89U, /*ismSw0E45=*/0xF1U,
        /*sclAuth0D55=*/1U, /*sclReject0D56=*/0U,
        /*speedInv0DC2=*/0x03U, /*speedRaw0D9F=*/0U,
        /*transCfg1328=*/0x01U, /*ignStatus08D4=*/0x00U,
        /*pbusNodes1124=*/0x00U, /*tcmTimeout08FB=*/0x00U, /*tcmPn08F3=*/0x00U,
        sol0E35, sync0D53);
    const bool solAsserted = unlock1stInsert && ((sol0E35 & 0x80U) == 0x80U) && (sync0D53 == 1U);

    // Awake TCM reporting Drive (0x08F3 & 0x80 == 0, 0x1053=0, 0x08D4=0x80, 0x1124=0x60, 0x08FB=0x00) MUST block unlock:
    uint8_t solAwakeDrive = 0x80U;
    const bool blockedInDrive = !evalCimUnpluggedSclSolenoid(
        true, 0x00U, 0x06U, 0x08U, 0x70U, 1U, 0U, 0x00U, 0U,
        0x01U, 0x80U, 0x60U, 0x00U, /*tcmPn08F3=*/0x00U, solAwakeDrive, sync0D53) &&
        ((solAwakeDrive & 0x80U) == 0U);

    // Check C: Turning key to ON (0x0E44 & 0x78 == 0x20) or CAN sleep (0x1053 == 0x03) drops coil duty to 0%!
    uint8_t solOn = 0x80U, solSleep = 0x80U;
    (void)evalCimUnpluggedSclSolenoid(true, 0x00U, 0x06U, 0x20U, 0x58U, 1U, 0U, 0x00U, 0U,
                                      0x01U, 0x80U, 0x60U, 0x00U, 0x80U, solOn, sync0D53);
    (void)evalCimUnpluggedSclSolenoid(true, 0x03U, 0x06U, 0x08U, 0x70U, 1U, 0U, 0x00U, 0U,
                                      0x01U, 0x00U, 0x00U, 0x00U, 0x00U, solSleep, sync0D53);
    check(solAsserted && blockedInDrive && ((solOn & 0x80U) == 0U) && ((solSleep & 0x80U) == 0U),
          "CIM Unplugged-SCL Check A (0x0E53/Pin10-11) + Check B (Sleeping TCM @ LOCK) + Check C (0% Coil Duty)");

    // 5-ISK (32-bit Key IDE + 48-bit ISK) Secondary Slot Matching Proof (Key #1 untouched)
    const uint8_t stockKeys[5][4] = {{0xAAU, 0xBBU, 0xCCU, 0xDDU}, {}, {}, {}, {}};
    const uint8_t carAIsk[6]      = {0x11U, 0x22U, 0x33U, 0x44U, 0x55U, 0x66U};
    Cim5IskSlot gunkSlots[4];
    initEmptyCim5IskSlots(gunkSlots);
    const uint8_t carBKeyIdeBe[4] = {0x96U, 0x42U, 0xA1U, 0x2FU};
    const uint8_t carBIsk[6]      = {0xA1U, 0xB2U, 0xC3U, 0xD4U, 0xE5U, 0xF6U};
    memcpy(gunkSlots[0].ide, carBKeyIdeBe, 4U);
    memcpy(gunkSlots[0].isk, carBIsk, 6U);
    const uint8_t coilCarALe[4]   = {0xDDU, 0xCCU, 0xBBU, 0xAAU};
    const uint8_t coilCarBLe[4]   = {0x2FU, 0xA1U, 0x42U, 0x96U};
    const uint8_t coilUnkLe[4]    = {0x77U, 0x88U, 0x99U, 0x21U};
    uint8_t mSlotA = 0, mSlotB = 0, mSlotU = 0;
    uint8_t wIskA[6]{}, wIskB[6]{}, wIskU[6]{};
    bool secA = false, secB = false, secU = false;
    const bool ok5Isk =
        evalCim5IskMatch(coilCarALe, stockKeys, 1U, carAIsk, gunkSlots, mSlotA, wIskA, secA) &&
        (mSlotA == 1U && !secA && memcmp(wIskA, carAIsk, 6U) == 0) &&
        evalCim5IskMatch(coilCarBLe, stockKeys, 1U, carAIsk, gunkSlots, mSlotB, wIskB, secB) &&
        (mSlotB == 2U && secB && memcmp(wIskB, carBIsk, 6U) == 0) &&
        !evalCim5IskMatch(coilUnkLe, stockKeys, 1U, carAIsk, gunkSlots, mSlotU, wIskU, secU);
    check(ok5Isk, "CIM 5-ISK Multi-Car Key Sharing: 32-Bit IDE + 48-Bit ISK Slot #2..#5 Match (Key #1 Untouched)");

    uint8_t allow14[14]{};
    cim_patches::buildCimDtcAllowMask14(true, true, allow14);
    auto bitSet = [&](uint8_t idx) -> bool { return (allow14[idx >> 3U] & (1U << (idx & 7U))) != 0U; };
    // v2.4.6 Zero-DTC Proof:
    //   Real key/ISM (B1440 #12..#16, B3055 #35, B3056 #36, U1501 #42..#43), Key 1 Low Battery (B3109 #67),
    //   real CAN Bus-Off (U2100 #72/#73), and ignition contacts (B1368/B1383 #74..#76) MUST remain UNMASKED (1).
    //   All 33 Unplugged-SCL entries (#44..#48, #77..#104) MUST be masked (0).
    const bool dtcOk = bitSet(12U) && bitSet(35U) && bitSet(36U) && bitSet(42U) && bitSet(67U) &&
                       bitSet(72U) && bitSet(73U) && bitSet(74U) && bitSet(75U) && bitSet(76U) &&
                       !bitSet(44U) && !bitSet(48U) && !bitSet(77U) && !bitSet(94U) && !bitSet(104U);
    check(dtcOk, "CIM v2.4.6 DTC Mask (33 SCL entries masked; B3109 #67, U2100 #72-73, B1368 #74-76 & B3055/U1501 active)");

    std::vector<uint8_t> cimGbf, cim179k;
    uint8_t hdr20[20]{};
    bool hadHdr = false;
    bool loadedCim = !pkgDir.empty() &&
        loadFirstZipEntryMatching(pkgDir + L"\\SAAB_CIM_ECU6187_12842079_2006-2011.zip", L"01_MOD6186", cimGbf) &&
        cim_patches::extractCimApp179kFromGbfOrBin(cimGbf, cim179k, hdr20, hadHdr);
    if (!loadedCim) {
      wchar_t desk[MAX_PATH]{};
      if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, desk))) {
        std::wstring p = std::wstring(desk) + L"\\ICM2 1-1\\latest SPS module dump\\03_CIM\\ECU_6187_Standard_All\\01_MOD6186_12842079AA.gbf";
        HANDLE hf = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (hf != INVALID_HANDLE_VALUE) {
          DWORD sz = GetFileSize(hf, nullptr), rd = 0;
          cimGbf.resize(sz);
          if (ReadFile(hf, cimGbf.data(), sz, &rd, nullptr) && rd == sz) {
            loadedCim = cim_patches::extractCimApp179kFromGbfOrBin(cimGbf, cim179k, hdr20, hadHdr);
          }
          CloseHandle(hf);
        }
      }
    }
    if (loadedCim) {
      // Deterministic Canonical Default Gunk CIM Build + SHA-256 Parity Proof
      std::vector<uint8_t> defOut1, defOut2;
      uint16_t defCrcs[3]{};
      std::wstring defErr;
      const bool defBuildOk =
          cim_patches::buildDefaultGunkCim12842079(cim179k.data(), cim179k.size(), defOut1, defCrcs, defErr) &&
          cim_patches::buildDefaultGunkCim12842079(defOut1.data(), defOut1.size(), defOut2, defCrcs, defErr) &&
          (defOut1 == defOut2) &&
          ((defOut1[cim_patches::kCimCaveOptBlockOff + 4U] & kCimOptFlagUnpluggedScl) == kCimOptFlagUnpluggedScl);
      uint8_t sha32[32]{};
      boot_guard::computeSha256Ind(defOut1.data(), defOut1.size(), sha32);
      char shaHex[65]{};
      for (int i = 0; i < 32; ++i) snprintf(&shaHex[i * 2], 3, "%02x", sha32[i]);
      char crcDetail[160]{};
      snprintf(crcDetail, sizeof(crcDetail),
               "(CRCs=%04X/%04X/%04X SHA256=%s)",
               defCrcs[0], defCrcs[1], defCrcs[2], shaHex);
      check(defBuildOk, "CIM Canonical Default Gunk Build (Unplugged-SCL ON) + Idempotent SHA-256 Parity", crcDetail);

      bool all32Ok = true;
      Cim5IskSlot donorSlots[4];
      initEmptyCim5IskSlots(donorSlots);
      const uint8_t sampleIde[4] = {0x96U, 0x42U, 0xA1U, 0x2FU};
      const uint8_t sampleIsk[6] = {0x4DU, 0x49U, 0x4BU, 0x52U, 0x12U, 0x34U};
      memcpy(donorSlots[0].ide, sampleIde, 4U);
      memcpy(donorSlots[0].isk, sampleIsk, 6U);

      std::vector<uint8_t> cur = cim179k;
      for (uint32_t mask = 0; mask < 32U; ++mask) {
        std::vector<uint8_t> out;
        uint16_t crcs[3]{};
        std::wstring err;
        const bool ok = cim_patches::buildPatchedCim12842079Slots(
            cur.data(), cur.size(),
            (mask & 1U) != 0U, (mask & 2U) != 0U, 4U, 0U, true,
            (mask & 4U) != 0U, donorSlots, out, crcs, err,
            (mask & 8U) != 0U, (mask & 16U) != 0U,
            CIM_WBTN_SEEK_UP, CIM_WBTN_SEEK_DN, CIM_MAUTO_MUTE_MGATE_AUTO);
        uint16_t st[3]{}, cl[3]{};
        if (!ok || !cim_fw_verify_3bank_crc(out.data(), out.size(), st, cl)) {
          all32Ok = false;
          break;
        }
        cur = std::move(out);
      }
      std::vector<uint8_t> restored;
      uint16_t rcrc[3]{};
      std::wstring rerr;
      const bool restOk = cim_patches::buildPatchedCim12842079Slots(
                              cur.data(), cur.size(), false, false, 3U, 0U, true, false, nullptr,
                              restored, rcrc, rerr, false, false) &&
                          (cim_nvm_crc32_ieee(restored.data(), restored.size()) == CIM_STOCK_APP_CRC32);
      std::vector<uint8_t> corrupt = cim179k;
      corrupt[0x10579U] ^= 0x55U;
      std::vector<uint8_t> dummyOut;
      const bool failClosedOk = !cim_patches::buildPatchedCim12842079Slots(
          corrupt.data(), corrupt.size(), true, true, 3U, 0U, true, false, nullptr, dummyOut, rcrc, rerr, true, true);
      check(all32Ok && restOk && failClosedOk,
            "CIM 12842079AA All 32 Patch Combos + 3-Bank MCRF4XX CRCs + Stock Round-Trip + Fail-Closed");
    }
  }

  // ---------------------------------------------------------------------------
  // 2. Pickable Steering-Wheel MAUTO Shifter Mutual-Exclusion (Zero P0826) Proof
  // ---------------------------------------------------------------------------
  {
    const uint8_t f290SeekUp[5] = {0x00U, 0x00U, 0x00U, CIM_WBTN_SEEK_UP, 0x00U};
    const uint8_t decId = decodeCimWheelBtnFrom290(f290SeekUp, 5U);

    const auto optM = makeDefaultCimOptionBlock(
        true, 3U, 0U, true, true, CIM_WBTN_SEEK_UP, CIM_WBTN_SEEK_DN, CIM_MAUTO_MUTE_MGATE_AUTO);

    // Case A: D-Gate (mGateActive == false) -> radio/SID passes through un-muted, 0x00 shift!
    uint8_t d290[5] = {0x00U, 0x00U, 0x00U, CIM_WBTN_SEEK_UP, 0x00U};
    uint8_t d381 = 0x00U;
    evalCimMautoIntercept(optM, true, false, d290, d381);

    // Case B: M-Gate (mGateActive == true), SEEK>> pressed -> 0x290 muted + Sentronic Upshift (0x40)!
    uint8_t u290[5] = {0x00U, 0x00U, 0x00U, CIM_WBTN_SEEK_UP, 0x00U};
    uint8_t u381 = 0x00U;
    evalCimMautoIntercept(optM, true, true, u290, u381);

    // Case C: M-Gate, <<SEEK pressed -> 0x290 muted + Sentronic Downshift (0x20)!
    uint8_t n290[5] = {0x00U, 0x00U, 0x00U, CIM_WBTN_SEEK_DN, 0x00U};
    uint8_t n381 = 0x00U;
    evalCimMautoIntercept(optM, true, true, n290, n381);

    // Case D: CRITICAL P0826 GUARD — Left wheel button (SEEK>> = Up) + Right SID pad (SID_DN = Down)
    //         pressed simultaneously in M-Gate -> BOTH 0x290 fields muted AND Sentronic forced to 0x00!
    const auto optCross = makeDefaultCimOptionBlock(
        true, 3U, 0U, true, true, CIM_WBTN_SEEK_UP, CIM_WBTN_SID_DN, CIM_MAUTO_MUTE_MGATE_AUTO);
    uint8_t b290[5] = {0x00U, 0x4BU, 0x00U, CIM_WBTN_SEEK_UP, 0x00U}; // b1=0x4B (Cruise 0x40 | SID_DN 0x0B)
    uint8_t b381 = 0x00U;
    evalCimMautoIntercept(optCross, true, true, b290, b381);

    // Case E: Right-side SID button (SID_UP = 0x8D) + No-ICM Full-Time Mute in D-Gate
    const auto optNoIcm = makeDefaultCimOptionBlock(
        true, 3U, 0U, true, true, CIM_WBTN_SID_UP, CIM_WBTN_SID_DN, CIM_MAUTO_MUTE_ALWAYS, true);
    uint8_t s290[5] = {0x00U, 0x2DU, 0x00U, 0x00U, 0x00U};
    uint8_t s381 = 0x00U;
    evalCimMautoIntercept(optNoIcm, true, false, s290, s381);

    const bool mautoOk =
        (decId == CIM_WBTN_SEEK_UP) &&
        (d290[3] == CIM_WBTN_SEEK_UP && d381 == 0x00U) &&
        (u290[3] == 0x00U && u381 == 0x40U) &&
        (n290[3] == 0x00U && n381 == 0x20U) &&
        (b290[3] == 0x00U && b290[1] == 0x40U && b381 == 0x00U) &&
        (s290[1] == 0x20U && s381 == 0x00U);
    check(mautoOk, "CIM Steering-Wheel MAUTO Shifter Remap: M-Gate 0x290 Mute + P0826 Mutual-Exclusion (Up&&Down->0x00)");
  }

  // ---------------------------------------------------------------------------
  // 3. 93LC66A Dual-Bank XOR + 24/24 MCRF4XX CRCs + Permanent Key #1 Lock
  // ---------------------------------------------------------------------------
  {
    uint8_t basePlain[512]{};
    const uint8_t zeroXor32[32]{};
    uint8_t rec01[28]{};
    memcpy(rec01, "YS3FH49Y461012345", 17U);
    (void)cim_nvm_write_record(basePlain, CIM_NVM_REC_ID_01, rec01, 28U);

    uint8_t rec08[35]{};
    const uint8_t nativeIsk[6] = {0x91U, 0xA2U, 0xB3U, 0xC4U, 0xD5U, 0xE6U};
    const uint8_t key1Uid[4]   = {0xAAU, 0xBBU, 0xCCU, 0xDDU};
    const uint8_t key2Uid[4]   = {0x11U, 0x22U, 0x33U, 0x44U};
    memcpy(&rec08[0], nativeIsk, 6U);
    memcpy(&rec08[6], key1Uid, 4U);
    memcpy(&rec08[10], key2Uid, 4U);
    rec08[26] = 2U;
    (void)cim_nvm_write_record(basePlain, CIM_NVM_REC_ID_08, rec08, 35U);
    (void)cim_nvm_repack_image(basePlain, zeroXor32, nullptr, true, basePlain);

    uint8_t xorKey32[32];
    for (size_t i = 0; i < 32U; ++i) xorKey32[i] = static_cast<uint8_t>(0x3CU ^ (i * 7U));
    uint8_t chipRaw[512]{};
    (void)cim_nvm_repack_image(basePlain, xorKey32, basePlain, true, chipRaw);

    uint8_t decPlain[512]{}, scratch[512]{};
    Cim93Lc66::Report rep{};
    const bool decOk = Cim93Lc66::inspectAndDecode(chipRaw, decPlain, scratch, rep) &&
                       (rep.validCrcs24 == 24U) &&
                       (memcmp(rep.keyIds[0], key1Uid, 4U) == 0);

    uint8_t editPlain[512];
    memcpy(editPlain, decPlain, 512U);
    uint8_t r8Edit[35]{}, r8Base[35]{};
    uint8_t lEdit = 0, lBase = 0;
    (void)cim_nvm_read_record(editPlain, CIM_NVM_REC_ID_08, r8Edit, sizeof(r8Edit), &lEdit);
    (void)cim_nvm_read_record(basePlain, CIM_NVM_REC_ID_08, r8Base, sizeof(r8Base), &lBase);
    memset(&r8Edit[0], 0x00, 14U);
    memcpy(&r8Edit[0], &r8Base[0], 10U);
    r8Edit[26] = 1U;
    (void)cim_nvm_write_record(editPlain, CIM_NVM_REC_ID_08, r8Edit, lEdit);
    (void)cim_nvm_repack_image(editPlain, zeroXor32, nullptr, true, editPlain);
    Cim93Lc66::Report repAfter{};
    const bool key1Locked = Cim93Lc66::inspectAndDecode(editPlain, decPlain, scratch, repAfter) &&
                            (repAfter.validCrcs24 == 24U) &&
                            (memcmp(repAfter.keyIds[0], key1Uid, 4U) == 0) &&
                            (memcmp(repAfter.keyIds[1], "\x00\x00\x00\x00", 4U) == 0);

    uint8_t bad512[512];
    memset(bad512, 0x5AU, sizeof(bad512));
    uint8_t outIsk[6]{};
    std::wstring iErr;
    const bool rejBad = !cim_patches::extractNativeIsk6From512Backup(bad512, 512U, outIsk, nullptr, nullptr, lBase, iErr);
    check(decOk && key1Locked && rejBad,
          "93LC66A Dual-Bank 32B-XOR Round-Trip (24/24 CRCs) + Key #1 Immutability + Fail-Closed");
  }

  // ---------------------------------------------------------------------------
  // 4. AW55-50SN 64 KB OEM+ Presets (No Stage 1) + 4 Safety Clamps + Fail-Closed
  // ---------------------------------------------------------------------------
  {
    std::vector<uint8_t> base64(TCM_AW55_CAL_SIZE, 0U);
    base64[0] = 0x12U; base64[1] = 0x34U; base64[2] = 0x56U; base64[3] = 0x78U;
    memcpy(&base64[TCM_OFF_HW_PN_ASCII],  "55353878        ", 16U);
    memcpy(&base64[TCM_OFF_OS_PN_ASCII],  "55560822        ", 16U);
    memcpy(&base64[TCM_OFF_CAL_PN_ASCII], "55560820        ", 16U);
    memcpy(&base64[TCM_OFF_CAL_ALPHA],    "AA", 2U);
    const uint16_t gr[8] = {3000, 4685, 2941, 2941, 1923, 1923, 1301, 1000};
    for (int i = 0; i < 8; ++i) {
      base64[TCM_OFF_GEAR_RATIOS + i * 2]     = static_cast<uint8_t>(gr[i] >> 8);
      base64[TCM_OFF_GEAR_RATIOS + i * 2 + 1] = static_cast<uint8_t>(gr[i] & 0xFFU);
    }
    base64[TCM_OFF_FINAL_DRIVE] = 0x09U; base64[TCM_OFF_FINAL_DRIVE + 1] = 0x88U;
    const uint32_t fams[] = {TCM_OFF_SHIFT_NORM_A, TCM_OFF_SHIFT_NORM_B, TCM_OFF_SHIFT_SPORT_0,
                             TCM_OFF_SHIFT_SPORT_1, TCM_OFF_SHIFT_SPORT_2, TCM_OFF_SHIFT_SPORT_3,
                             TCM_OFF_SHIFT_AUX_WINTER};
    for (uint32_t fo : fams) {
      for (uint32_t c = 0; c < 8U; ++c) {
        const bool isDown = (c >= 4U);
        const uint32_t gIdx = isDown ? (7U - c) : c;
        uint8_t *p = &base64[fo + c * TCM_CURVE_BYTES];
        for (uint32_t pt = 0; pt < 6U; ++pt) {
          const uint16_t x = static_cast<uint16_t>(pt * 200U);
          const uint16_t y = static_cast<uint16_t>((isDown ? 260U : 380U) + gIdx * 240U + pt * 55U);
          p[pt * 4 + 0] = static_cast<uint8_t>(x >> 8); p[pt * 4 + 1] = static_cast<uint8_t>(x & 0xFFU);
          p[pt * 4 + 2] = static_cast<uint8_t>(y >> 8); p[pt * 4 + 3] = static_cast<uint8_t>(y & 0xFFU);
        }
        p[24] = 0xFFU; p[25] = 0x00U; p[26] = 0xFFU; p[27] = 0xFFU;
      }
    }
    for (uint32_t c = 0; c < 10U; ++c) {
      const bool isUnl = (c >= 5U);
      const uint32_t gIdx = isUnl ? (c - 5U) : c;
      uint8_t *p = &base64[TCM_OFF_TCC_PRIMARY + c * TCM_CURVE_BYTES];
      for (uint32_t pt = 0; pt < 5U; ++pt) {
        const uint16_t x = static_cast<uint16_t>(pt * 250U);
        const uint16_t y = (gIdx < 2U) ? 5300U : static_cast<uint16_t>((isUnl ? 600U : 700U) + gIdx * 220U + pt * 40U);
        p[pt * 4 + 0] = static_cast<uint8_t>(x >> 8); p[pt * 4 + 1] = static_cast<uint8_t>(x & 0xFFU);
        p[pt * 4 + 2] = static_cast<uint8_t>(y >> 8); p[pt * 4 + 3] = static_cast<uint8_t>(y & 0xFFU);
      }
      p[20] = 0xFFU; p[21] = 0x00U; p[22] = 0xFFU; p[23] = 0xFFU;
    }

    TcmCalHeaderInfo tInfo{};
    const bool inspOk = tcmInspectCal64k(base64.data(), tInfo);
    std::vector<uint8_t> work64 = base64;
    TcmModParams tp{};
    tcmInitStockParams(tp, base64.data());
    tcmApplyPresetParams(TCM_PRESET_SPORT_STG1, tp, base64.data());
    const bool oemSafeCaps = (tp.torqueCapHighNm <= 360U && tp.maxRpmCap <= 6250U);
    TcmRebuildStats st{};
    const bool rebOk = inspOk && oemSafeCaps && tcmRebuildWorkCalibration(base64.data(), work64.data(), tInfo, tp, nullptr, st);
    const bool clampOk = rebOk && tcmVerifyFamilySafetyClamps(base64.data(), work64.data(), tp.maxRpmCap, nullptr, true);

    std::vector<uint8_t> bad64 = base64;
    bad64[0] = 0x00U;
    TcmCalHeaderInfo badInfo{};
    const bool rejBadTcm = !tcmParseCalibrationImage(bad64.data(), bad64.size(), work64.data(), badInfo);
    check(inspOk && oemSafeCaps && rebOk && clampOk && rejBadTcm,
          "AW55-50SN 64 KB OEM+ Presets (No Stage 1) + SH7055 Checksum Delta + 4 Safety Clamps");
  }

  // ---------------------------------------------------------------------------
  // 5. 05_REC (5-Byte 0xB4D2 Hook), 04_UEC & 16_ACC (0x16 JSR + $23A3 2-Stage Engine)
  // ---------------------------------------------------------------------------
  {
    std::wstring deskPath;
    wchar_t deskBuf[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, deskBuf))) {
      deskPath = deskBuf;
    }

    // 5a. 05_REC 5-byte 0xB4D2..0xB4D6 instruction boundary + balanced PUSH/POP + -> 0xB4D7 return proof
    {
      std::vector<uint8_t> recCave;
      gunk_fw::rec_78k0::buildRecChmslCave(gunk_fw::rec_78k0::kStockOut_B4D2, recCave);
      const bool hookIs5B =
          (sizeof(gunk_fw::rec_78k0::kStockOut_B4D2) == 5U) &&
          (sizeof(gunk_fw::rec_78k0::kPatchOut_B4D2) == 5U) &&
          (gunk_fw::rec_78k0::kPatchOut_B4D2[0] == 0x9BU) &&
          (gunk_fw::rec_78k0::kPatchOut_B4D2[1] == 0x10U) &&
          (gunk_fw::rec_78k0::kPatchOut_B4D2[2] == 0xC3U) &&
          (gunk_fw::rec_78k0::kPatchOut_B4D2[3] == 0x00U) &&
          (gunk_fw::rec_78k0::kPatchOut_B4D2[4] == 0x00U);
      const bool caveHeadTailOk =
          (recCave.size() >= 16U) &&
          (memcmp(recCave.data(), gunk_fw::rec_78k0::kStockOut_B4D2, 5U) == 0) &&
          (recCave[5] == 0xB1U) && // PUSH AX
          (recCave[recCave.size() - 4U] == 0xB0U) && // POP AX
          (recCave[recCave.size() - 3U] == 0x9BU) && // BR !0xB4D7
          (recCave[recCave.size() - 2U] == 0xD7U) &&
          (recCave[recCave.size() - 1U] == 0xB4U);
      check(hookIs5B && caveHeadTailOk,
            "05_REC (12772126AE) 5-Byte 0xB4D2..0xB4D6 Hook (BR !0xC310; NOP; NOP) + Balanced PUSH/POP -> 0xB4D7");
    }

    // 5b. 16_ACC HCS12 0x16 JSR (zero 0xBD/0x39), $23A3 Coolant (zero $23A5), Option Round-Trip & 2-Stage Sim
    {
      // HCS12 CPU12 instruction-stream verifier: proves every emitted instruction decodes cleanly to
      // exact cave end AND contains ZERO 68HC11 0xBD (JSR) or 0x39 (RTS/PSHC) opcodes!
      auto verifyHcs12CodeStream = [](const uint8_t *p, size_t startOff, size_t totalLen) -> bool {
        size_t pc = startOff;
        while (pc < totalLen) {
          const uint8_t op = p[pc];
          if (op == 0xBDU || op == 0x39U) return false; // Illegal/68HC11 opcode!
          size_t ilen = 0U;
          if (op == 0x09U || op == 0x0AU || op == 0x12U || (op >= 0x30U && op <= 0x37U) ||
              op == 0x3DU || (op >= 0x53U && op <= 0x58U) || op == 0x87U || op == 0xA7U || op == 0xC7U) {
            ilen = 1U;
          } else if (op == 0x14U || (op >= 0x20U && op <= 0x2FU) || op == 0x6AU || op == 0x6CU ||
                     op == 0x84U || op == 0x85U || op == 0x86U || op == 0xA6U || op == 0xB7U ||
                     op == 0xC0U || op == 0xC1U || op == 0xC4U || op == 0xC5U || op == 0xC6U || op == 0xE1U) {
            ilen = 2U;
          } else if (op == 0xE6U || op == 0xECU) {
            if (pc + 1U >= totalLen) return false;
            ilen = (p[pc + 1U] == 0xE2U) ? 4U : 2U;
          } else if (op == 0x16U || op == 0x72U || op == 0x73U || (op >= 0x79U && op <= 0x7CU) ||
                     op == 0x8CU || op == 0xB6U || op == 0xC3U || op == 0xCCU || op == 0xCEU ||
                     op == 0xF1U || op == 0xF5U || op == 0xF6U || op == 0xF7U ||
                     op == 0xFAU || op == 0xFBU || op == 0xFCU) {
            ilen = 3U;
          } else if (op == 0x1CU || op == 0x1DU || op == 0x4AU) {
            ilen = 4U;
          } else if (op == 0x1EU || op == 0x1FU) {
            ilen = 5U;
          } else if (op == 0x18U) {
            if (pc + 1U >= totalLen) return false;
            const uint8_t op2 = p[pc + 1U];
            if (op2 == 0x11U)                         ilen = 2U;
            else if (op2 >= 0x20U && op2 <= 0x2FU)    ilen = 4U;
            else if (op2 == 0x0DU)                    ilen = 5U;
            else if (op2 == 0x0CU)                    ilen = 6U;
            else return false;
          } else {
            return false;
          }
          if (pc + ilen > totalLen) return false;
          pc += ilen;
        }
        return pc == totalLen;
      };

      std::vector<uint8_t> cSeats3, cGate5, cEng5, cStg6, cWin8;
      const bool ok3 = gunk_fw::acc_hcs12::buildAccSeats3BFA0(cSeats3);
      gunk_fw::acc_hcs12::buildAccGate5BE80(cGate5);
      const bool ok5 = gunk_fw::acc_hcs12::buildAccEngine5BEA8(cEng5);
      const bool ok6 = gunk_fw::acc_hcs12::buildAccStageApplier6BEC0(cStg6);
      const bool ok8 = gunk_fw::acc_hcs12::buildAccWinTx79E70(cWin8);

      size_t wtOff = 0U;
      for (size_t i = 36U; i + 5U <= 0xB0U && i + 5U <= cWin8.size(); ++i) {
        if (cWin8[i] == 0x00U && cWin8[i + 1U] == 0x03U && cWin8[i + 2U] == 0x08U &&
            cWin8[i + 3U] == 0x0FU && cWin8[i + 4U] == 0x22U) {
          wtOff = i;
          break;
        }
      }

      const bool jsr0x16Ok =
          (wtOff > 36U) &&
          (gunk_fw::acc_hcs12::kPatch19C54[0] == 0x16U) &&
          (gunk_fw::acc_hcs12::kPatch2A1DE[0] == 0x16U) &&
          verifyHcs12CodeStream(gunk_fw::acc_hcs12::kPatch19C54,      0U, sizeof(gunk_fw::acc_hcs12::kPatch19C54)) &&
          verifyHcs12CodeStream(gunk_fw::acc_hcs12::kStub1BFA8,       0U, sizeof(gunk_fw::acc_hcs12::kStub1BFA8)) &&
          verifyHcs12CodeStream(gunk_fw::acc_hcs12::kPatch2A1DE,      0U, sizeof(gunk_fw::acc_hcs12::kPatch2A1DE)) &&
          verifyHcs12CodeStream(gunk_fw::acc_hcs12::kStub2BFD0,       0U, sizeof(gunk_fw::acc_hcs12::kStub2BFD0)) &&
          verifyHcs12CodeStream(gunk_fw::acc_hcs12::kSubPanelSig2BFD8,0U, sizeof(gunk_fw::acc_hcs12::kSubPanelSig2BFD8)) &&
          verifyHcs12CodeStream(gunk_fw::acc_hcs12::kPatch4839E,      0U, sizeof(gunk_fw::acc_hcs12::kPatch4839E)) &&
          verifyHcs12CodeStream(cSeats3.data(), 0U,   cSeats3.size()) &&
          verifyHcs12CodeStream(cGate5.data(),  0U,   cGate5.size()) &&
          verifyHcs12CodeStream(cEng5.data(),   0U,   cEng5.size()) &&
          verifyHcs12CodeStream(cStg6.data(),   22U,  cStg6.size()) &&
          verifyHcs12CodeStream(cWin8.data(),   36U,  wtOff) &&
          verifyHcs12CodeStream(cWin8.data(),   0xB0U, cWin8.size());

      // Verify cEng5 reads $23A3 (F6 23 A3 = LDAB $23A3) and NEVER touches $23A5!
      bool sawLdab23A3 = false;
      bool sawAny23A5  = false;
      for (size_t i = 0; i + 2U < cEng5.size(); ++i) {
        if (cEng5[i] == 0xF6U && cEng5[i + 1U] == 0x23U && cEng5[i + 2U] == 0xA3U) sawLdab23A3 = true;
      }
      for (size_t i = 0; i + 1U < cEng5.size(); ++i) {
        if (cEng5[i] == 0x23U && cEng5[i + 1U] == 0xA5U) sawAny23A5 = true;
      }
      // Verify cWin8 encodes exact 9440 door IDs (0x243<<5=0x4860, 0x248<<5=0x4900, 0x24A<<5=0x4940, 0x24B<<5=0x4960)
      const uint8_t kExpDoorSh5[8] = {0x48U, 0x60U, 0x49U, 0x00U, 0x49U, 0x40U, 0x49U, 0x60U};
      const bool doorIdsOk = (cWin8.size() >= 36U) && (memcmp(&cWin8[4], kExpDoorSh5, 8U) == 0);

      check(ok3 && ok5 && ok6 && ok8 && jsr0x16Ok && sawLdab23A3 && !sawAny23A5 && doorIdsOk &&
            (cSeats3.size() <= (0x4000U - 0x3FA0U)) && (cEng5.size() <= (0x4000U - 0x3EA0U)) &&
            (cStg6.size() <= (0x4000U - 0x3EC0U)) && (cWin8.size() <= (0x0200U - 0x0070U)),
            "16_ACC (12758248CA) HCS12 0x16 JSR (Zero 0xBD/0x39) + $23A3 0x170 Coolant + 0x243/248/24A/24B Door IDs");

      // Full Stage-1 / Stage-2 Acc2StageConfig round-trip + °F/°C sync + 2-Stage state machine simulation
      Acc2StageConfig cfgIn{};
      cfgIn.masterEnable            = true;
      cfgIn.enableStage1Cold        = true;
      cfgIn.enableStage2Warm        = true;
      cfgIn.parkedOnlyWindows       = false; // <15 mph
      cfgIn.touchToCancel           = true;
      cfgIn.skipStage1IfAlreadyWarm = true;
      cfgIn.autoPassSeatSrs070      = true;
      cfgIn.stage1TempCode          = 28U;   // 28.0C / 82F
      cfgIn.stage1Fan               = 2U;    // 30%
      cfgIn.stage1Airflow           = ACC_AIR_DEFROST;
      cfgIn.stage1Ac                = 0U;    // OFF/ECON
      cfgIn.stage1Recirc            = 1U;    // Recirc
      cfgIn.stage1RearDefrost       = 1U;    // ON
      cfgIn.stage1SeatHeat          = 3U;    // 3 Bars
      cfgIn.coolantTargetC          = 65U;   // 65C / 150F -> param0 = 105
      cfgIn.stage2TempCode          = 14U;   // 21.0C / 70F
      cfgIn.stage2Fan               = 6U;    // 80%
      cfgIn.stage2Airflow           = ACC_AIR_VENT_FLOOR;
      cfgIn.stage2Ac                = 1U;    // ON
      cfgIn.stage2Recirc            = 0U;    // Fresh
      cfgIn.stage2RearDefrost       = 0U;    // OFF
      cfgIn.stage2SeatHeat          = 2U;    // 1 Bar
      cfgIn.winMode                 = ACC_WIN_VENT_25;
      cfgIn.winDoorMask             = 0x0FU; // All 4 doors
      cfgIn.postStartDelayTicks     = 30U;

      const GunkModOptionBlock encBlk = encodeAcc2StageOptionBlock(cfgIn);
      GunkModOptionBlock valBlk{};
      const bool validBlk = validateGunkOptionBlock(reinterpret_cast<const uint8_t *>(&encBlk), 16U, &valBlk);
      const Acc2StageConfig cfgOut = decodeAcc2StageOptionBlock(valBlk);
      const bool roundTripOk = validBlk && (cfgOut == cfgIn) && (encBlk.param0 == 105U);

      // Simulate cold start -> +3.0s Stage 1 -> coolant hits 65C ($23A3 = 105) -> Stage 2 + 25% windows + dual 02 AE 00 release
      Acc2StageSimState sim{};
      for (int t = 0; t <= 31; ++t) {
        evalAcc2StageEngineTick(encBlk, 0x04U, 0x88U, 0U, 0U, 1150U, 0U, 0x00U, 55U /*15C*/, false, true, sim);
      }
      const bool stg1Applied = (sim.phase == 2U) && (sim.accOn32B4 == 1U) && (sim.fan32BD == 2U) &&
                               (sim.air32CD == 1U) && (sim.seatLeft32D3 == 3U) && (sim.seatRight32D4 == 3U) &&
                               ((sim.rdef32D5 & 1U) == 1U);
      // Warm up coolant to $23A3 = 105 (65C)
      evalAcc2StageEngineTick(encBlk, 0x04U, 0x88U, 0U, 0U, 950U, 100U /*10.0 km/h < 15 mph*/, 0x00U, 105U, false, true, sim);
      const bool stg2Applied = (sim.phase == 3U) && (sim.fan32BD == 6U) && (sim.air32CD == 6U) &&
                               (sim.seatLeft32D3 == 1U) && ((sim.rdef32D5 & 1U) == 0U) &&
                               (sim.winState == 1U) && (sim.txRollDownCnt == 4U) && (sim.lastRollByte3 == 0x20U);
      for (int t = 0; t < 10; ++t) {
        evalAcc2StageEngineTick(encBlk, 0x04U, 0x88U, 0U, 0U, 950U, 100U, 0x00U, 106U, false, true, sim);
      }
      const bool dualReleaseOk = (sim.winState == 0U) && (sim.txKeepAlive3E >= 4U) && (sim.txReleaseCnt == 8U);

      // Verify Front-Panel Touch-to-Cancel disarms ACC Start immediately
      Acc2StageSimState simTouch{};
      for (int t = 0; t < 10; ++t) {
        evalAcc2StageEngineTick(encBlk, 0x04U, 0x88U, 0U, 0U, 1100U, 0U, 0x00U, 55U, false, false, simTouch);
      }
      simTouch.tempLeft32B5 = 3; // User turns physical temperature knob!
      evalAcc2StageEngineTick(encBlk, 0x04U, 0x88U, 0U, 0U, 1100U, 0U, 0x00U, 55U, false, false, simTouch);
      const bool touchCancelOk = (simTouch.phase == 3U);

      check(roundTripOk && stg1Applied && stg2Applied && dualReleaseOk && touchCancelOk,
            "16_ACC 2-Stage Option Round-Trip + Cold->Warm $23A3 Transition + Touch-Cancel + Dual 02 AE 00 Release");
    }

    // 5c. Full GBF Binary Patching + Stage-A/Stage-B CRCs + Stock Normalization (pkgDir or Desktop SPS dump fallback)
    std::vector<uint8_t> recIn, recMod, recRest;
    std::wstring err;
    const bool haveRec =
        (!pkgDir.empty() && loadFirstZipEntryMatching(pkgDir + L"\\SAAB_REC_ECU4759_12772126_2004-2011.zip", L"01_MOD", recIn)) ||
        (!deskPath.empty() && loadRawFileWin32(deskPath + L"\\ICM2 1-1\\latest SPS module dump\\05_REC\\ECU_4759_Standard_All\\01_MOD4758_12772126AE.GBF", recIn));
    if (haveRec) {
      const auto opt = gunk_fw::makeRecOptionBlock(true, 3U, 0U, 6U, GUNK_BULB_SMART_LED, GUNK_BULB_SMART_LED, GUNK_VREG_BULB_SAVER_12V6);
      const bool ok1 = gunk_fw::buildPatchedRec12772126Ae(recIn, false, opt, recMod, err) &&
                       (recMod[20U + gunk_fw::rec_78k0::kRomOffOutHook + 5U] == 0x8EU) && // 0xB4D7 untouched!
                       gunk_fw::buildPatchedRec12772126Ae(recMod, true, opt, recRest, err) &&
                       (recRest == recIn);
      // Verify legacy 6-byte 0xB4D2..0xB4D7 buffer ALSO normalizes cleanly back to exact stock CRC32!
      std::vector<uint8_t> legacy6 = recMod;
      legacy6[20U + gunk_fw::rec_78k0::kRomOffOutHook + 5U] = 0x00U;
      gunk_fw::updateNec78k0InternalRomChecksum(legacy6.data() + 20U);
      gunk_fw::updateGbfDifferentialChecksum(recIn.data(), legacy6.data(), legacy6.size());
      std::vector<uint8_t> legacyRest;
      const bool okLeg = gunk_fw::buildPatchedRec12772126Ae(legacy6, true, opt, legacyRest, err) &&
                         (legacyRest == recIn);
      std::vector<uint8_t> bad = recIn;
      bad[20U + gunk_fw::rec_78k0::kRomOff1aHook] ^= 0xFFU;
      const bool rej = !gunk_fw::buildPatchedRec12772126Ae(bad, false, opt, recMod, err);
      check(ok1 && okLeg && rej,
            "05_REC (12772126AE) 0x2900 & GBF CRCs + 0xB4D7 (0x8E) Preserved + Legacy 6B Normalization");
    }

    std::vector<uint8_t> uecIn, uecMod, uecRest;
    const bool haveUec =
        (!pkgDir.empty() && loadFirstZipEntryMatching(pkgDir + L"\\SAAB_UEC_ECU5401_12783250_2006-2011.zip", L"01_MOD", uecIn)) ||
        (!deskPath.empty() && loadRawFileWin32(deskPath + L"\\ICM2 1-1\\latest SPS module dump\\04_UEC\\ECU_5401_Standard_All\\01_MOD5402_12783250BE.gbf", uecIn));
    if (haveUec) {
      const auto opt = gunk_fw::makeUecOptionBlock(true, 28U, true, 25U, true, GUNK_BULB_SMART_LED, GUNK_BULB_SMART_LED, GUNK_BULB_SMART_LED, GUNK_VREG_BULB_SAVER_12V6);
      const bool ok1 = gunk_fw::buildPatchedUec12783250Be(uecIn, false, opt, uecMod, err) &&
                       gunk_fw::buildPatchedUec12783250Be(uecMod, true, opt, uecRest, err) &&
                       (uecRest == uecIn);
      std::vector<uint8_t> bad = uecIn;
      bad[20U + gunk_fw::uec_78k0::kRomOffOutHook] ^= 0xFFU;
      const bool rej = !gunk_fw::buildPatchedUec12783250Be(bad, false, opt, uecMod, err);
      check(ok1 && rej, "04_UEC (12783250BE) Upstream 0xAF33 Cornering (0 B3867) + 3-Mode Smart LED (!0xFD6A)");
    }

    std::vector<uint8_t> accIn, accMod, accRest;
    const bool haveAcc =
        (!pkgDir.empty() && loadFirstZipEntryMatching(pkgDir + L"\\SAAB_ACC_ECU1526_12758248_2003-2006.zip", L"12758248CA", accIn)) ||
        (!deskPath.empty() && loadRawFileWin32(deskPath + L"\\ICM2 1-1\\latest SPS module dump\\16_ACC\\ECU_1526_Standard_All\\01_MOD2022_12758248CA.gbf", accIn));
    if (haveAcc) {
      Acc2StageConfig acfg{};
      acfg.winMode = ACC_WIN_CRACK_10;
      const auto opt = gunk_fw::makeAccOptionBlock(acfg);
      const bool ok1 = gunk_fw::buildPatchedAcc12758248Ca(accIn, false, opt, accMod, err) &&
                       (accMod.size() == gunk_fw::kAcc12758248CaGbfBytes) &&
                       gunk_fw::buildPatchedAcc12758248Ca(accMod, true, opt, accRest, err) &&
                       (accRest == accIn);
      std::vector<uint8_t> bad = accIn;
      bad[200U] ^= 0xFFU;
      const bool rej = !gunk_fw::buildPatchedAcc12758248Ca(bad, false, opt, accMod, err);
      check(ok1 && rej, "16_ACC (12758248CA) 2-Stage GBF + Stage-B CRCs + 9-Bank Alignment + Stock Round-Trip");
    }

    // 5d. 6-File Studio <-> Handheld SHA-256 100% Byte-Parity Verification (when sibling repo is present)
    {
      wchar_t exePath[MAX_PATH]{};
      GetModuleFileNameW(nullptr, exePath, MAX_PATH);
      std::wstring studioDir = exePath;
      const size_t s1 = studioDir.find_last_of(L"\\/");
      if (s1 != std::wstring::npos) studioDir.resize(s1);
      const size_t s2 = studioDir.find_last_of(L"\\/");
      if (s2 != std::wstring::npos) studioDir = studioDir.substr(0U, s2) + L"\\studio";

      std::wstring hhFwDir;
      if (!deskPath.empty()) {
        WIN32_FIND_DATAW fd{};
        HANDLE hFind = FindFirstFileW((deskPath + L"\\GunkDiag*").c_str(), &fd);
        if (hFind != INVALID_HANDLE_VALUE) {
          do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U) {
              const std::wstring cand = deskPath + L"\\" + fd.cFileName + L"\\firmware\\GunkDiag";
              if (GetFileAttributesW((cand + L"\\gunk_fw_patches.h").c_str()) != INVALID_FILE_ATTRIBUTES) {
                hhFwDir = cand;
                break;
              }
            }
          } while (FindNextFileW(hFind, &fd));
          FindClose(hFind);
        }
      }

      if (!hhFwDir.empty() && GetFileAttributesW((studioDir + L"\\gunk_fw_patches.h").c_str()) != INVALID_FILE_ATTRIBUTES) {
        struct SharedPair { const wchar_t *stRel; const wchar_t *hhRel; const char *label; };
        static constexpr SharedPair kShared6[6] = {
          {L"\\gunk_fw_patches.h",         L"\\gunk_fw_patches.h",              "gunk_fw_patches.h"},
          {L"\\gunk_boot_crc_guard.h",     L"\\gunk_boot_crc_guard.h",          "gunk_boot_crc_guard.h"},
          {L"\\gunk_mod_option_block.h",   L"\\gunk_mod_option_block.h",        "gunk_mod_option_block.h"},
          {L"\\cim_12842079_gunk_patches.h",L"\\cim_12842079_gunk_patches.h",   "cim_12842079_gunk_patches.h"},
          {L"\\tcm_aw55_codec.h",          L"\\tcm_mod\\tcm_aw55_codec.h",      "tcm_aw55_codec.h"},
          {L"\\tcm_aw55_codec.cpp",        L"\\tcm_mod\\tcm_aw55_codec.cpp",    "tcm_aw55_codec.cpp"},
        };
        bool all6Match = true;
        for (int i = 0; i < 6; ++i) {
          char hSt[65]{}, hHh[65]{};
          const bool ok = computeFileSha256Hex(studioDir + kShared6[i].stRel, hSt) &&
                          computeFileSha256Hex(hhFwDir + kShared6[i].hhRel, hHh) &&
                          (strcmp(hSt, hHh) == 0);
          if (!ok) {
            all6Match = false;
            logf("  [MISMATCH] %s: Studio=%s vs Handheld=%s\n", kShared6[i].label, hSt, hHh);
          }
        }
        check(all6Match, "6 Shared Firmware/Codec Files: 100% Byte-Identical SHA-256 Parity (Studio == Handheld)");
      }
    }
  }

  // ---------------------------------------------------------------------------
  // 6. Airbag / SRS (SDM 0x250) Squib Ohms Classifier & B0051 Crash-Lockout Proof
  // ---------------------------------------------------------------------------
  {
    const bool ohmsOk =
        (diag_sps::classifySdmSquibOhms(2.40f) == diag_sps::SDM_OHM_NOMINAL) &&
        (diag_sps::classifySdmSquibOhms(6.10f) == diag_sps::SDM_OHM_OPEN) &&
        (diag_sps::classifySdmSquibOhms(0.75f) == diag_sps::SDM_OHM_SHORT);

    DtcEntry crashDtc{};
    crashDtc.dtc_raw = 0x8051U;
    strncpy(crashDtc.code, "B0051", sizeof(crashDtc.code) - 1U);
    std::vector<DtcEntry> crashList{crashDtc};

    DtcEntry nonCrashDtc{};
    nonCrashDtc.dtc_raw = 0x8026U;
    strncpy(nonCrashDtc.code, "B0026", sizeof(nonCrashDtc.code) - 1U);
    std::vector<DtcEntry> nonCrashList{nonCrashDtc};

    bool latched = false;
    std::wstring why;
    const bool blockedCrash = !diag_sps::canClearSdmNonCrashDtcs(0U, true, crashList, &latched, &why) && latched;
    const bool blockedRpm   = !diag_sps::canClearSdmNonCrashDtcs(850U, true, nonCrashList, &latched, &why);
    const bool allowedClean = diag_sps::canClearSdmNonCrashDtcs(0U, true, nonCrashList, &latched, &why) && !latched;

    check(ohmsOk && blockedCrash && blockedRpm && allowedClean,
          "Airbag / SRS (SDM 0x250): Squib Ohms Bands (1.8-3.6 Nominal) + B0051 Crash Lockout + RPM==0 Gate");
  }

  // ---------------------------------------------------------------------------
  // 7. Offscreen 6-Tab + Crash-Proof Manual (All 12 Chapters + DPI + Null Guard) Render
  // ---------------------------------------------------------------------------
  {
    Gdiplus::GdiplusStartupInput gdiIn;
    ULONG_PTR gdiTok = 0;
    bool uiSweepOk = (Gdiplus::GdiplusStartup(&gdiTok, &gdiIn, nullptr) == Gdiplus::Ok);
    if (uiSweepOk) {
      {
        Gdiplus::Bitmap bmp(1380, 960, PixelFormat32bppARGB);
        Gdiplus::Graphics g(&bmp);
        std::unique_ptr<Gdiplus::FontFamily> fam(Gdiplus::FontFamily::GenericSansSerif()->Clone());
        Gdiplus::Font fHdr(fam.get(), 22.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font fBody(fam.get(), 18.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fBodyB(fam.get(), 18.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font fSub(fam.get(), 15.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fSubB(fam.get(), 15.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

        // 7a. Manual Tab Crash-Fix Stress Test across all 12 chapters, 100%/150% DPI & null fonts
        manual_ui::ManualGuideController man;
        man.init(nullptr, nullptr);
        manual_ui::ManualUiFonts mf{&fHdr, &fBody, &fBodyB, &fSub, &fSubB};
        for (int ch = -2; ch < manual_ui::MAN_CH_COUNT + 2; ++ch) {
          man.openToChapter(ch);
          const float h1 = man.renderTab(g, 20.0f, 20.0f, 1300.0f, 1.0f, mf, nullptr);
          const float h2 = man.renderTab(g, 20.0f, 20.0f, 1300.0f, 1.5f, mf, nullptr);
          if (h1 <= 50.0f || h2 <= 50.0f) uiSweepOk = false;
        }
        man.setAllChaptersCollapsed(false);
        if (man.renderTab(g, 20.0f, 20.0f, 1300.0f, 1.0f, mf, nullptr) <= 200.0f) uiSweepOk = false;
        manual_ui::ManualUiFonts nullMf{};
        (void)man.renderTab(g, 20.0f, 20.0f, 1300.0f, 1.0f, nullMf, nullptr); // Null-font guard proof!

        // 7b. Render all 6 Primary Tabs offscreen (Gunk Modules, Extra Factory, TCM, CIM, Diagnostics, Setup/Handheld)
        DongleSession dummySess;
        GunkHelloInfoRsp dummyHello{};
        GunkDongTelemetryRsp dummyTelem{};
        auto noopHit = [](const Gdiplus::RectF &, std::function<void()>) { return 1; };

        cim_suite::CimSuiteController cimC;
        cimC.init(nullptr, &dummySess, nullptr, nullptr);
        gunk_fw::GunkFirmwareController gfwC;
        gfwC.init(nullptr, &dummySess, &cimC, nullptr, nullptr);
        gfwC.setBenchMode(true);
        extra_factory::ExtraFactoryController extC;
        extC.init(nullptr, &dummySess, &gfwC, nullptr, nullptr);
        tcm_suite::TcmSuiteController tcmC;
        tcmC.init(nullptr, &dummySess, nullptr, nullptr);
        diag_sps::DiagSpsController diagC;
        diagC.init(nullptr, &dummySess, nullptr, nullptr);
        local_vault_ui::LocalVaultUiController vltC;

        const int savedTheme = theme_v246::activeStudioThemeIndex();
        float hTab1 = 0.0f, hTab2Min = 99999.0f, hTab3 = 0.0f, hTab4 = 0.0f, hTab5 = 0.0f, hTab6 = 0.0f;
        for (int th = 0; th < (int)theme_v246::STUDIO_THEME_COUNT; ++th) {
          theme_v246::setStudioTheme(th, false);
          hTab1 = gfwC.renderTab(g, 20.0f, 20.0f, 1300.0f, 1.0f, {&fHdr, &fBody, &fBodyB, &fSub, &fSubB}, dummyHello, dummyTelem, false, noopHit);
          if (th == 0) {
            for (int m = 0; m < 5; ++m) {
              extC.setSelectedModule(m);
              hTab2Min = std::min(hTab2Min, extC.renderTab(g, 20.0f, 20.0f, 1300.0f, 1.0f, {&fHdr, &fBody, &fBodyB, &fSub, &fSubB}, false, noopHit));
            }
            hTab3 = tcmC.renderTab(g, 20.0f, 20.0f, 1300.0f, 1.0f, {&fHdr, &fBody, &fBodyB, &fSub, &fSubB}, dummyHello, dummyTelem, false, noopHit);
            hTab4 = cimC.renderTab(g, 20.0f, 20.0f, 1300.0f, 1.0f, {&fHdr, &fBody, &fBodyB, &fSub, &fSubB}, dummyHello, dummyTelem, false, noopHit);
            hTab5 = diagC.renderTab(g, 20.0f, 20.0f, 1300.0f, 1.0f, {&fHdr, &fBody, &fBodyB, &fSub, &fSubB}, dummyHello, dummyTelem, false, noopHit);
          }
          vltC.setAllCardsCollapsed(false);
          hTab6 = vltC.renderTab(g, 20.0f, 20.0f, 1300.0f, 1.0f, {&fHdr, &fBody, &fBodyB, &fSub, &fSubB}, noopHit);
          if (hTab1 <= 50.0f || hTab6 <= 50.0f) uiSweepOk = false;
        }
        theme_v246::setStudioTheme(savedTheme, false);

        diagC.shutdown();
        extC.shutdown();
        gfwC.shutdown();
        cimC.shutdown();
        tcmC.shutdown();

        if (hTab1 <= 50.0f || hTab2Min <= 50.0f || hTab3 <= 50.0f ||
            hTab4 <= 50.0f || hTab5 <= 50.0f || hTab6 <= 50.0f) {
          uiSweepOk = false;
        }
      }
      Gdiplus::GdiplusShutdown(gdiTok);
    }
    check(uiSweepOk, "Offscreen 6-Tab UI Across All 5 Cockpit Themes + All 12 Manual Chapters Zero-Crash Render");
  }

  // ---------------------------------------------------------------------------
  // 8. v2.4.6 Hard Bootloader Whitelist, Stage-A/B/C Gates & Sport/Winter Proof
  // ---------------------------------------------------------------------------
  {
    using namespace boot_guard;
    char why[160]{};
    const bool wlOk =
        // 02_TCM: 64 KB CAL allowed, primary boot 0x000000..0x00FFFF & OS blocked in CAL mode
        verifyNoBootloaderOverlap(GUNK_GUARD_ECU_TCM, 0x070000U, 0x010000U, GUNK_GUARD_MODE_TCM_CAL_ONLY, why, sizeof(why)) &&
        !verifyNoBootloaderOverlap(GUNK_GUARD_ECU_TCM, 0x000000U, 0x010000U, GUNK_GUARD_MODE_STOCK_SPS, why, sizeof(why)) &&
        !verifyNoBootloaderOverlap(GUNK_GUARD_ECU_TCM, 0x010000U, 0x010000U, GUNK_GUARD_MODE_TCM_CAL_ONLY, why, sizeof(why)) &&
        // 03_CIM: SRAM driver 0x000400..0x002BFF + App 0x0D0000..0x0FBDFF allowed; 0x0FC000..0x0FFFFF boot blocked!
        verifyNoBootloaderOverlap(GUNK_GUARD_ECU_CIM, 0x000400U, 0x002200U, GUNK_GUARD_MODE_RAM_LOADER, why, sizeof(why)) &&
        verifyNoBootloaderOverlap(GUNK_GUARD_ECU_CIM, 0x0D0000U, 0x02BE00U, GUNK_GUARD_MODE_APP_PATCH, why, sizeof(why)) &&
        !verifyNoBootloaderOverlap(GUNK_GUARD_ECU_CIM, 0x0FC000U, 0x004000U, GUNK_GUARD_MODE_STOCK_SPS, why, sizeof(why)) &&
        !verifyNoBootloaderOverlap(GUNK_GUARD_ECU_CIM, 0x0D0000U, 0x030000U, GUNK_GUARD_MODE_APP_PATCH, why, sizeof(why)) &&
        // 05_REC & 04_UEC: App 0x2900..0xEC5F allowed; 0x0000..0x28FF & 0xF800..0xFFFF blocked!
        verifyNoBootloaderOverlap(GUNK_GUARD_ECU_REC, 0x002900U, 0x00C360U, GUNK_GUARD_MODE_APP_PATCH, why, sizeof(why)) &&
        !verifyNoBootloaderOverlap(GUNK_GUARD_ECU_REC, 0x000000U, 0x002900U, GUNK_GUARD_MODE_STOCK_SPS, why, sizeof(why)) &&
        !verifyNoBootloaderOverlap(GUNK_GUARD_ECU_UEC, 0x00F800U, 0x000800U, GUNK_GUARD_MODE_STOCK_SPS, why, sizeof(why)) &&
        // 16_ACC: Banked PPAGE allowed; unbanked 0xF000..0xFFFF & EEPROM 0x080A..0x0BE6 blocked!
        verifyNoBootloaderOverlap(GUNK_GUARD_ECU_ACC, 0x388000U, 0x004000U, GUNK_GUARD_MODE_APP_PATCH, why, sizeof(why)) &&
        verifyNoBootloaderOverlap(GUNK_GUARD_ECU_ACC, 0x000FE0U, 16U, GUNK_GUARD_MODE_OPTION_DID, why, sizeof(why)) &&
        !verifyNoBootloaderOverlap(GUNK_GUARD_ECU_ACC, 0x00F000U, 0x001000U, GUNK_GUARD_MODE_STOCK_SPS, why, sizeof(why)) &&
        !verifyNoBootloaderOverlap(GUNK_GUARD_ECU_ACC, 0x3FC000U, 0x004000U, GUNK_GUARD_MODE_STOCK_SPS, why, sizeof(why)) &&
        !verifyNoBootloaderOverlap(GUNK_GUARD_ECU_ACC, 0x00080AU, 32U, GUNK_GUARD_MODE_STOCK_SPS, why, sizeof(why));
    check(wlOk, "v2.4.6 Hard Bootloader Address Whitelist (TCM, CIM, REC, UEC, ACC Primary Bootloaders 100% Blocked)");

    const uint8_t a2Good[2] = {0xE2U, 0x00U};
    const uint8_t a2Bad1[2] = {0xE2U, 0x04U};
    const uint8_t a2Bad2[1] = {0x00U};
    const bool a2Ok = verifyStageCGmlanA2(a2Good, 2U, why, sizeof(why)) &&
                      !verifyStageCGmlanA2(a2Bad1, 2U, why, sizeof(why)) &&
                      !verifyStageCGmlanA2(a2Bad2, 1U, why, sizeof(why));
    check(a2Ok, "v2.4.6 Stage-C Hardware $A2 ReportProgrammingState (0xE2 0x00 Required Before $20 Reboot)");

    // PyGhidra Sport (0x380 b1 bit 2 = 0x04) & Winter (0x380 b1 bits 1..0 = 0x02) Mutual-Exclusion Proof
    uint8_t b380_1 = 0x00U, b380_5 = 0x00U;
    evalCimTcmDriveMode380(CIM_TCM_BTN_FOG_2X_SPORT_3X_WINT, 1U, false, b380_1, b380_5);
    const bool spOk = ((b380_1 & 0x07U) == 0x04U) && ((b380_5 & 0x01U) == 0x01U);
    evalCimTcmDriveMode380(CIM_TCM_BTN_FOG_2X_SPORT_3X_WINT, 2U, false, b380_1, b380_5);
    const bool wnOk = ((b380_1 & 0x07U) == 0x02U) && ((b380_5 & 0x01U) == 0x01U);
    evalCimTcmDriveMode380(CIM_TCM_BTN_FOG_2X_SPORT_3X_WINT, 2U, true, b380_1, b380_5); // M-gate cancels Sport/Winter
    const bool mgCancelOk = ((b380_1 & 0x07U) == 0x00U);
    check(spOk && wnOk && mgCancelOk,
          "v2.4.6 PyGhidra CIM -> AW55 TCM 0x380 Sport (0x04) & Winter (0x02) + M-Gate Auto-Cancel");
  }

  // ---------------------------------------------------------------------------
  // 9. v2.4.8 Virtual TIS (.COW 32 MB Isolation, Auto-SAS & Standalone Programmer Shield)
  // ---------------------------------------------------------------------------
  {
    std::vector<uint8_t> synth32m(gunk_vtis::kTech2CardExactBytes, 0xFFU);
    memcpy(synth32m.data(), "TECH2_SYNTHETIC_32MB_CARD", 25U);
    char sha0[65]{}, sha1[65]{};
    gunk_vtis::sha256Hex(synth32m.data(), synth32m.size(), sha0);

    gunk_vtis::GunkTech2CowCard cow;
    const bool cowOpen = cow.openMemoryReadOnly(synth32m.data(), (uint32_t)synth32m.size());
    gunk_vtis::SasGrantSummary sasSum{};
    const bool sasOk = cowOpen && gunk_vtis::autoGrantSasOnCowCard(
        cow, "YS3FH49Y661012345",
        [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
          outKey = (uint16_t)(((seed ^ algo) + 0x4321U) | 1U);
          return true;
        },
        nullptr, sasSum);
    gunk_vtis::sha256Hex(synth32m.data(), synth32m.size(), sha1);

    gunk_vtis::LiveEcuSpsInfo c2006{}, c2004{}, c2010{};
    c2006.online = true; c2006.model_year = 2006U; c2006.hw_pn = 12803038UL; c2006.sw_pn = 12771440UL;
    c2004.online = true; c2004.model_year = 2004U; c2004.hw_pn = 12802314UL; c2004.sw_pn = 12805099UL;
    c2010.online = true; c2010.model_year = 2010U; c2010.hw_pn = 12803038UL; c2010.sw_pn = 12821667UL;

    const bool shieldOk = gunk_vtis::evaluateCimCrossFlashShield(c2006).allowed &&
                          !gunk_vtis::evaluateCimCrossFlashShield(c2004).allowed &&
                          !gunk_vtis::evaluateCimCrossFlashShield(c2010).allowed;
    check(sasOk && sasSum.granted && strcmp(sha0, sha1) == 0 && shieldOk,
          "v2.4.8 Virtual TIS 32 MB .COW Source SHA-256 Zero-Mutation, Auto-SAS & Standalone Programmer Cross-Flash Shield");
  }

  // ---------------------------------------------------------------------------
  // 10. v3.0 Carbon Master: Live-Car Gate, DID 0xF8 M16C Data Flash, Multi-Era & Crank
  // ---------------------------------------------------------------------------
  {
    // (a) Unplugged desk (0 mV) MUST block requireLiveVehicleReady!
    gunk_vtis::LiveVehicleGateReq greq{};
    gunk_vtis::LiveVehicleGateState desk{};
    desk.link_active        = true;
    desk.live_vbat_mv       = 0U;
    desk.car_profile_loaded = true;
    strcpy(desk.profile_vin, "YS3FH49Y661012345");
    const auto deskVerdict = gunk_vtis::evaluateLiveVehicleReady(
        greq, desk,
        [](uint8_t, uint16_t, uint16_t, const uint8_t *, uint16_t, std::vector<uint8_t> &rx, uint8_t *, uint32_t) {
          rx = { 0x5AU, 0xCBU, 0x00U, 0xC3U, 0x5BU, 0xCEA & 0xFF };
          return true;
        });
    check(!deskVerdict.ok && deskVerdict.ui_message == gunk_vtis::kLiveCarGateBlockMsg,
          "v3.0 Live-Vehicle Gate Blocks 0V Unplugged Desk ('CONNECT TO VEHICLE OBD PORT & TURN KEY ON')");

    // (b) DID 0xF8 24B M16C Data Flash 140-write wear-leveling wrap (zero 93LC66A mutation)
    CimM16cDataFlash4k df;
    bool dfOk = true;
    for (uint16_t w = 1U; w <= 140U; ++w) {
      GunkCarRegistry reg{};
      reg.platformEra  = 0x21U;
      reg.gunkedMask16 = (uint16_t)(kGunkRegBitCim | ((w & 1U) ? kGunkRegBitUec : kGunkRegBitRec));
      finalizeGunkCarRegistry(reg, "YS3FH49Y661012345");
      dfOk = dfOk && df.appendWearLeveled(reg);
    }
    GunkCarRegistry latest{};
    dfOk = dfOk && df.loadLatest(latest) &&
           isGunkCarRegistryMatchingVin(latest, "YS3FH49Y661012345") &&
           !isGunkCarRegistryMatchingVin(latest, "YSCBC49Y881099999") &&
           (df.blockEraseCount[0] + df.blockEraseCount[1] >= 1U);
    check(dfOk, "v3.0 DID 0xF8 (24 B) M16C Internal Data Flash Wear-Leveled Persistence & Swapped-CIM VIN Guard");

    // (c) Multi-Year (2003-2011 9440 + 9460 BLS) Era Isolation + Cluster Info HUD + CIM Crank Cutoff
    gunk_vtis::LiveEcuSpsInfo e2004{}, e2010{};
    e2004.online = true; e2004.model_year = 2004U; e2004.hw_pn = 12802314UL; e2004.sw_pn = 12805099UL;
    e2010.online = true; e2010.model_year = 2010U; e2010.hw_pn = 12803038UL; e2010.sw_pn = 12821667UL;
    const bool eraOk =
        gunk_vtis::evaluateMultiYearCimCrossFlashShield(e2004, 12805099UL).allowed &&
        !gunk_vtis::evaluateMultiYearCimCrossFlashShield(e2004, 12821667UL).allowed &&
        gunk_vtis::evaluateMultiYearCimCrossFlashShield(e2010, 12821667UL).allowed &&
        !gunk_vtis::evaluateMultiYearCimCrossFlashShield(e2010, 12805099UL).allowed;

    GdClusterHudCfg hud{};
    hud.hud_enable       = 1U;
    hud.active_page      = GD_CHUD_PAGE_BOOST_VAC;
    hud.live_boost_kpa10 = 1150;
    char line21[21]{};
    const bool hudOk = gunk_vtis::formatClusterInfoHudLine20(hud, 14100U, 89, 18, 2200U, line21) &&
                       (strstr(line21, "BOOST") != nullptr);

    CimCrankRuntimeState crt{};
    const GunkModOptionBlock copt = makeDefaultCimOptionBlock();
    evalCimNativeCrankStep(copt, 100U, true, true, 0U, 0U, true, 12400U, true, false, crt);
    const bool started = (crt.state == GUNK_CRANK_ACTIVE_ST && crt.pbusCrankStActive && crt.pbusLoadShed54);
    evalCimNativeCrankStep(copt, 300U, true, true, 820U, 0U, true, 13800U, false, false, crt);
    const bool cutoff = (crt.state == GUNK_CRANK_RUNNING_CUTOFF && !crt.pbusCrankStActive);
    check(eraOk && hudOk && started && cutoff,
          "v3.0 Multi-Era 2003-2011/9460 Shield, Cluster Info HUD & CIM-Native Crank Sequencer");
  }

  // ---------------------------------------------------------------------------
  // 11. v3.0 Mission 2: Multi-Year .gpack Container + READ CAR Flags + Dual-OTA
  // ---------------------------------------------------------------------------
  {
    // (a) Build clean-room synthetic .gpack with Deflate + 1-hop XOR-delta deduplication,
    //     verify GPK1 manifest + pool SHA-256, tamper 1 bit, and test READ CAR detection!
    auto makeMiniGbf = [](uint32_t addr, const std::vector<uint8_t> &body) {
      std::vector<uint8_t> g(20U + body.size(), 0U);
      g[2] = 0x21U; g[11] = 0x01U;
      g[12] = (uint8_t)((addr >> 24U) & 0xFFU);
      g[13] = (uint8_t)((addr >> 16U) & 0xFFU);
      g[14] = (uint8_t)((addr >> 8U) & 0xFFU);
      g[15] = (uint8_t)(addr & 0xFFU);
      const uint32_t sz = (uint32_t)body.size();
      g[16] = (uint8_t)((sz >> 24U) & 0xFFU);
      g[17] = (uint8_t)((sz >> 16U) & 0xFFU);
      g[18] = (uint8_t)((sz >> 8U) & 0xFFU);
      g[19] = (uint8_t)(sz & 0xFFU);
      std::memcpy(g.data() + 20U, body.data(), body.size());
      return g;
    };

    std::vector<uint8_t> ldrPay(512U, 0x5AU);
    std::vector<uint8_t> appA(4096U), appB(4096U);
    for (size_t i = 0U; i < 4096U; ++i) {
      appA[i] = (uint8_t)((i * 37U + 11U) & 0xFFU);
      appB[i] = appA[i];
    }
    appB[128] ^= 0x3CU; // Sibling variant for 1-hop XOR-delta test!

    std::vector<gunk_gpack::GpackBuildInputCal> inCals(2);
    inCals[0].meta.fmod_idx      = GD_FMOD_BCM;
    inCals[0].meta.platform_mask = gunk_gpack::GPACK_PLAT_9440;
    inCals[0].meta.era_mask      = gunk_gpack::GPACK_ERA_B_06_09;
    inCals[0].meta.my_min        = 2006U;
    inCals[0].meta.my_max        = 2009U;
    inCals[0].meta.body_mask     = gunk_gpack::GPACK_BODY_ALL;
    inCals[0].meta.caps_flags    = gunk_gpack::GPACK_CAP_FACTORY_STOCK;
    inCals[0].meta.primary_algo27= 0x0342U;
    inCals[0].meta.chunk_bytes   = 240U;
    inCals[0].meta.target_sw_pn  = 12779986UL;
    std::strcpy(inCals[0].meta.alpha_code, "AA");
    inCals[0].meta.arch_tag_addr = 0x008000UL;
    inCals[0].meta.compat_hw_pns[0] = 12769700UL;
    inCals[0].meta.older_sw_pns[0]  = 12761000UL;
    std::strcpy(inCals[0].meta.label, "BCM 06-09 12779986AA");
    inCals[0].raw_loader_gbf = makeMiniGbf(0x000400UL, ldrPay);
    inCals[0].raw_app_gbf    = makeMiniGbf(0x008000UL, appA);

    inCals[1] = inCals[0];
    inCals[1].meta.platform_mask = gunk_gpack::GPACK_PLAT_9460;
    inCals[1].meta.target_sw_pn  = 12779987UL;
    inCals[1].meta.compat_hw_pns[0] = 12769701UL;
    std::strcpy(inCals[1].meta.label, "BCM BLS 12779987AA");
    inCals[1].raw_app_gbf = makeMiniGbf(0x008000UL, appB);

    std::vector<uint8_t> gpackBuf;
    const bool builtOk = gunk_gpack::buildGpackContainerBuffer(inCals, true, gpackBuf);
    gunk_gpack::GpackReader gr;
    std::vector<uint8_t> extB;
    const bool readOk = builtOk &&
                        gr.openMemory(gpackBuf.data(), gpackBuf.size(), true) &&
                        gr.blobs().size() == 3U && // 1 shared loader + 2 apps!
                        gr.extractBlob(gr.cals()[1].app_blob_idx, extB) &&
                        (extB == inCals[1].raw_app_gbf);

    std::vector<uint8_t> tampered = gpackBuf;
    if (!tampered.empty()) tampered.back() ^= 0x01U;
    gunk_gpack::GpackReader badGr;
    const bool tamperBlocked = !badGr.openMemory(tampered.data(), tampered.size(), true);

    GdFastCarScanRsp scan{};
    scan.status             = GD_STATUS_OK;
    scan.cim_online         = 1U;
    scan.model_year         = 2006U;
    scan.platform_code      = 1U;
    scan.live_online_mask16 = (1U << GD_FMOD_BCM);
    std::strcpy(scan.vin, "YS3FH49Y661012345");
    scan.mods[GD_FMOD_BCM].hw_pn = 12769700UL;
    scan.mods[GD_FMOD_BCM].sw_pn = 12761000UL; // Outdated factory SW!
    scan.mods[GD_FMOD_BCM].flags = GD_FMOD_FLG_ONLINE;
    const auto rep = gunk_gpack::evaluateCarAgainstGpack(gr, scan);
    check(readOk && tamperBlocked && rep.pack_loaded &&
              rep.mods[GD_FMOD_BCM].stock_update_available &&
              rep.mods[GD_FMOD_BCM].target_sw_pn == 12779986UL,
          "v3.0 SD-Free .gpack ('GPK1') XOR-Delta Dedup, SHA-256 Tamper Reject & READ CAR Stock-Update Flag");

    // (b) ESP32-C6 / ESP32-P4 Firmware Image Header + Trailing SHA-256 + BLE 8-Chunk Dual-OTA State Machine
    auto makeMockEspImage = [](uint16_t chipId, size_t bodyBytes) {
      std::vector<uint8_t> img(bodyBytes + 32U, 0xA5U);
      img[0]  = GD_ESP_IMAGE_MAGIC; // 0xE9
      img[1]  = 4U;                 // 4 segments
      img[12] = (uint8_t)(chipId & 0xFFU);
      img[13] = (uint8_t)((chipId >> 8U) & 0xFFU);
      img[23] = 1U;                 // hash_appended = 1
      gunk_vtis::sha256Compute(img.data(), bodyBytes, img.data() + bodyBytes);
      return img;
    };
    const auto c6Fw = makeMockEspImage(GD_ESP_CHIP_ID_C6, 16384U);
    const auto p4Fw = makeMockEspImage(GD_ESP_CHIP_ID_P4, 16384U);
    auto badC6      = c6Fw;
    badC6[500] ^= 0x80U; // 1-bit flip breaks trailing SHA-256

    const bool hdrGatesOk =
        gunk_vtis::validateEspFirmwareImage(c6Fw.data(), c6Fw.size(), GD_ESP_CHIP_ID_C6) &&
        gunk_vtis::validateEspFirmwareImage(p4Fw.data(), p4Fw.size(), GD_ESP_CHIP_ID_P4) &&
        !gunk_vtis::validateEspFirmwareImage(p4Fw.data(), p4Fw.size(), GD_ESP_CHIP_ID_C6) &&
        !gunk_vtis::validateEspFirmwareImage(c6Fw.data(), c6Fw.size(), GD_ESP_CHIP_ID_P4) &&
        !gunk_vtis::validateEspFirmwareImage(badC6.data(), badC6.size(), GD_ESP_CHIP_ID_C6);

    // Simulate C6 Dual-OTA over 8-chunk 480 B BLE 5.0 sliding window (ota_0 -> ota_1)
    std::vector<uint8_t> simNorSlot1;
    uint8_t simActiveSlot = 0U;
    bool    simCanBusy    = true;
    uint8_t simSessId     = 0U;

    auto simHandleOta = [&](uint8_t cmd, const void *pl, uint16_t plen, GdFwOtaRsp &outR) {
      outR = {};
      outR.running_slot   = simActiveSlot;
      outR.target_slot    = (simActiveSlot == 0U) ? 1U : 0U;
      outR.target_chip_id = GD_ESP_CHIP_ID_C6;
      outR.slot_capacity  = 1376256UL;
      outR.staged_bytes   = (uint32_t)simNorSlot1.size();
      if (cmd == GD_CMD_FW_OTA_QUERY) {
        outR.status = GD_OTA_OK;
        return;
      }
      if (cmd == GD_CMD_FW_OTA_BEGIN && plen >= sizeof(GdFwOtaBeginReq)) {
        if (simCanBusy) { outR.status = GD_OTA_ERR_CAN_BUSY; return; }
        GdFwOtaBeginReq br{};
        std::memcpy(&br, pl, sizeof(br));
        if (br.target_chip_id != GD_ESP_CHIP_ID_C6) { outR.status = GD_OTA_ERR_BAD_HDR; return; }
        simSessId = br.session_id;
        simNorSlot1.clear();
        outR.status = GD_OTA_OK;
        outR.state  = GD_OTA_STATE_RECEIVING;
        return;
      }
      if (cmd == GD_CMD_FW_OTA_DATA && plen >= sizeof(GdFwOtaDataHdr)) {
        GdFwOtaDataHdr dh{};
        std::memcpy(&dh, pl, sizeof(dh));
        const uint8_t *ch = static_cast<const uint8_t *>(pl) + sizeof(dh);
        if (dh.offset != simNorSlot1.size()) {
          outR.status       = GD_OTA_ERR_SEQ_OFFSET;
          outR.staged_bytes = (uint32_t)simNorSlot1.size();
          return;
        }
        simNorSlot1.insert(simNorSlot1.end(), ch, ch + dh.chunk_len);
        outR.status       = GD_OTA_OK;
        outR.state        = GD_OTA_STATE_RECEIVING;
        outR.staged_bytes = (uint32_t)simNorSlot1.size();
        return;
      }
      if (cmd == GD_CMD_FW_OTA_COMMIT && plen >= sizeof(GdFwOtaCommitReq)) {
        GdFwOtaCommitReq cr{};
        std::memcpy(&cr, pl, sizeof(cr));
        uint8_t sha[32]{};
        gunk_vtis::sha256Compute(simNorSlot1.data(), simNorSlot1.size(), sha);
        if (std::memcmp(sha, cr.expected_sha256, 32U) != 0) {
          outR.status = GD_OTA_ERR_SHA256;
          return;
        }
        simActiveSlot = 1U;
        outR.status   = GD_OTA_OK;
        outR.state    = GD_OTA_STATE_REBOOTING;
      }
    };

    auto simRpc = [&](uint8_t cmd, const void *pl, uint16_t plen, uint8_t &rspCmd, std::vector<uint8_t> &rsp, uint32_t) {
      GdFwOtaRsp r{};
      simHandleOta(cmd, pl, plen, r);
      rspCmd = GD_RSP_FW_OTA;
      rsp.resize(sizeof(r));
      std::memcpy(rsp.data(), &r, sizeof(r));
      return true;
    };
    auto simNoReply = [&](uint8_t cmd, const void *pl, uint16_t plen) {
      GdFwOtaRsp r{};
      simHandleOta(cmd, pl, plen, r);
      return true;
    };

    gunk_vtis::HostFwOtaStats busySt{}, okSt{};
    const bool blockedWhenCanBusy =
        !gunk_vtis::runHostDongleFwOtaCobs(simRpc, simNoReply, true, 517U, c6Fw.data(), (uint32_t)c6Fw.size(), 0U, nullptr, busySt) &&
        (busySt.final_status == GD_OTA_ERR_CAN_BUSY) && (simActiveSlot == 0U);
    simCanBusy = false;
    const bool switchedCleanly =
        gunk_vtis::runHostDongleFwOtaCobs(simRpc, simNoReply, true, 517U, c6Fw.data(), (uint32_t)c6Fw.size(), 0U, nullptr, okSt) &&
        (simActiveSlot == 1U) && (simNorSlot1 == c6Fw);

    check(hdrGatesOk && blockedWhenCanBusy && switchedCleanly,
          "v3.0 Brick-Proof Dual-OTA: Cross-MCU Header/SHA-256 Gate, Active-CAN Lockout & 8-Chunk BLE Slot Switch");
  }

  logf("----------------------------------------------------------------------\n");
  logf(" OFFLINE ZERO-DTC & 6-TAB UI AUDIT: %s (%d passed, %d failed)\n",
       (failures == 0) ? "100% PASSED" : "FAILED", passes, failures);
  logf("----------------------------------------------------------------------\n");
  if (failures != 0) return 1;

  if (runLiveHardwareIfPresent && _wcsicmp(portArg.c_str(), L"--offline") != 0) {
    bool hasLive303a = false;
    for (const auto &p : enumerateComPorts()) {
      if (p.is_vid_303a) { hasLive303a = true; break; }
    }
    if (hasLive303a) {
      return runCliSelfTest(portArg);
    }
    logf("[INFO] No VID_303A USB-C dongle detected for optional live bench portion \u2014 offline audit 100%% PASSED.\n");
  }
  return 0;
}

} // namespace selftest_v24
} // namespace gd_studio
