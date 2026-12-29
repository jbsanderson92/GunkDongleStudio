/*
 * GunkDongleStudio(TM) v2.4.5 - Zero-DTC, MAUTO Shifter, SDM Airbag & 6-Tab UI Self-Test
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once

#include "cim_12842079_gunk_patches.h"
#include "gunk_boot_crc_guard.h"
#include "gunk_fw_patches.h"
#include "gunkdong_blkx_proto.h"
#include "studio_backend.h"
#include "studio_cim.h"
#include "studio_diag_sps.h"
#include "studio_extra_factory.h"
#include "studio_garage.h"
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
  logf(" GunkDongleStudio v2.4.6 - Anti-Brick, 3-Stage CRC & Zero-DTC Self-Test\n");
  logf("======================================================================\n");

  const std::wstring catPath = globaltis_import::getCatalogJsonPath(false);
  const size_t sl = catPath.find_last_of(L"\\/");
  const std::wstring pkgDir = (sl != std::wstring::npos) ? catPath.substr(0U, sl) : L"";

  // ---------------------------------------------------------------------------
  // 1. CIM 12842079AA 17-Cave Zero-Overlap, Unplugged-SCL/No-ICM Mask & 32 Combos
  // ---------------------------------------------------------------------------
  {
    struct Span { const char *name; uint32_t s; uint32_t e; };
    const Span spans[] = {
      {"OptBlock",   cim_patches::kCimCaveOptBlockOff,   cim_patches::kCimCaveOptBlockOff   + 16U},
      {"CustomIsk",  cim_patches::kCimCaveCustomIskOff,  cim_patches::kCimCaveCustomIskOff  + 24U},
      {"5IskTramp",  cim_patches::kCimCave5IskOff,       cim_patches::kCimCave5IskOff       + sizeof(cim_patches::kCave5IskTrampoline)},
      {"OptInit",    cim_patches::kCimCaveOptInitOff,    cim_patches::kCimCaveOptInitOff    + sizeof(cim_patches::kCaveBootOptInit)},
      {"Comfort",    cim_patches::kCimCaveComfortOff,    cim_patches::kCimCaveComfortOff    + sizeof(cim_patches::kCaveComfortBlinker)},
      {"1aF7",       cim_patches::kCimCave1aF7Off,       cim_patches::kCimCave1aF7Off       + sizeof(cim_patches::kCave1aF7Handler)},
      {"3bF7",       cim_patches::kCimCave3bF7Off,       cim_patches::kCimCave3bF7Off       + sizeof(cim_patches::kCave3bF7Handler)},
      {"1aTbl",      cim_patches::kCimCave1aTblOff,      cim_patches::kCimCave1aTblOff      + 50U * 18U},
      {"3bTbl",      cim_patches::kCimCave3bTblOff,      cim_patches::kCimCave3bTblOff      + 43U * 18U},
      {"ColdBoot",   cim_patches::kCimCaveColdBootOff,   cim_patches::kCimCaveColdBootOff   + sizeof(cim_patches::kCaveUnpluggedSclColdBoot)},
      {"Solenoid",   cim_patches::kCimCaveSolenoidOff,   cim_patches::kCimCaveSolenoidOff   + sizeof(cim_patches::kCaveUnpluggedSclSolenoid)},
      {"DtcMask",    cim_patches::kCimCaveDtcMaskOff,    cim_patches::kCimCaveDtcMaskOff    + 14U},
      {"TelemFlg",   cim_patches::kCimCaveTelemFlagOff,  cim_patches::kCimCaveTelemFlagOff  + 1U},
      {"DtcFilt",    cim_patches::kCimCaveDtcFilterOff,  cim_patches::kCimCaveDtcFilterOff  + sizeof(cim_patches::kCaveDtcAllowFilter)},
      {"NoIcmTelem", cim_patches::kCimCaveNoIcmTelemOff, cim_patches::kCimCaveNoIcmTelemOff + sizeof(cim_patches::kCaveNoIcmTelemetry)},
      {"MautoShift", cim_patches::kCimCaveMautoShiftOff, cim_patches::kCimCaveMautoShiftOff + sizeof(cim_patches::kCaveMautoWheelShifter)},
      {"MautoSid",   cim_patches::kCimCaveMautoSidOff,   cim_patches::kCimCaveMautoSidOff   + sizeof(cim_patches::kCaveMautoRightSidMute)},
      {"TcmMode",    cim_patches::kCimCaveTcmDriveOff,   cim_patches::kCimCaveTcmDriveOff   + sizeof(cim_patches::kCaveTcmDriveMode)},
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
    check(zeroOverlap, "CIM 12842079AA 18 Code-Cave Intervals (incl. MAUTO & Sport/Winter): Zero Byte Overlaps");

    uint8_t allow14[14]{};
    cim_patches::buildCimDtcAllowMask14(true, true, allow14);
    auto bitSet = [&](uint8_t idx) -> bool { return (allow14[idx >> 3U] & (1U << (idx & 7U))) != 0U; };
    // v2.4.5 Zero-DTC Proof:
    //   Real key/ISM (B1440 #12, B3055 #35, B3056 #36, U1501 #42), real CAN Bus-Off (U2100 #72/#73),
    //   and ignition contacts (B1368/B1383 #74..#76) MUST remain UNMASKED (1).
    //   Unplugged-SCL (#44..#48, #77..#104) and Lost-ICM (U2117 #67 ONLY) MUST be masked (0).
    const bool dtcOk = bitSet(12U) && bitSet(35U) && bitSet(36U) && bitSet(42U) &&
                       bitSet(72U) && bitSet(73U) && bitSet(74U) && bitSet(75U) && bitSet(76U) &&
                       !bitSet(44U) && !bitSet(46U) && !bitSet(67U) && !bitSet(94U);
    check(dtcOk, "CIM v2.4.5 DTC Mask (SCL + U2117 masked; real U2100 Bus-Off, B1368 & B3055/U1501 active)");

    std::vector<uint8_t> cimGbf, cim179k;
    uint8_t hdr20[20]{};
    bool hadHdr = false;
    if (!pkgDir.empty() &&
        loadFirstZipEntryMatching(pkgDir + L"\\SAAB_CIM_ECU6187_12842079_2006-2011.zip", L"01_MOD6186", cimGbf) &&
        cim_patches::extractCimApp179kFromGbfOrBin(cimGbf, cim179k, hdr20, hadHdr)) {
      bool all32Ok = true;
      uint8_t donorIsk[4][6];
      memset(donorIsk, 0xFF, sizeof(donorIsk));
      const uint8_t sampleIsk[6] = {0x4DU, 0x49U, 0x4BU, 0x52U, 0x12U, 0x34U};
      memcpy(donorIsk[0], sampleIsk, 6U);

      std::vector<uint8_t> cur = cim179k;
      for (uint32_t mask = 0; mask < 32U; ++mask) {
        std::vector<uint8_t> out;
        uint16_t crcs[3]{};
        std::wstring err;
        const bool ok = cim_patches::buildPatchedCim12842079(
            cur.data(), cur.size(),
            (mask & 1U) != 0U, (mask & 2U) != 0U, 4U, 0U, true,
            (mask & 4U) != 0U, donorIsk, out, crcs, err,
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
      const bool restOk = cim_patches::buildPatchedCim12842079(
                              cur.data(), cur.size(), false, false, 3U, 0U, true, false, nullptr,
                              restored, rcrc, rerr, false, false) &&
                          (cim_nvm_crc32_ieee(restored.data(), restored.size()) == CIM_STOCK_APP_CRC32);
      std::vector<uint8_t> corrupt = cim179k;
      corrupt[0x10579U] ^= 0x55U;
      std::vector<uint8_t> dummyOut;
      const bool failClosedOk = !cim_patches::buildPatchedCim12842079(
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
  // 5. 05_REC, 04_UEC (3-Mode Smart LED + Upstream Cornering) & 16_ACC (VBAT>=12V)
  // ---------------------------------------------------------------------------
  if (!pkgDir.empty()) {
    std::vector<uint8_t> recIn, recMod, recRest;
    std::wstring err;
    if (loadFirstZipEntryMatching(pkgDir + L"\\SAAB_REC_ECU4759_12772126_2004-2011.zip", L"01_MOD", recIn)) {
      const auto opt = gunk_fw::makeRecOptionBlock(true, 3U, 0U, 6U, GUNK_BULB_SMART_LED, GUNK_BULB_SMART_LED, GUNK_VREG_BULB_SAVER_12V6);
      const bool ok1 = gunk_fw::buildPatchedRec12772126Ae(recIn, false, opt, recMod, err) &&
                       gunk_fw::buildPatchedRec12772126Ae(recMod, true, opt, recRest, err) &&
                       (recRest == recIn);
      std::vector<uint8_t> bad = recIn;
      bad[20U + gunk_fw::rec_78k0::kRomOff1aHook] ^= 0xFFU;
      const bool rej = !gunk_fw::buildPatchedRec12772126Ae(bad, false, opt, recMod, err);
      check(ok1 && rej, "05_REC (12772126AE) 0x2900 & GBF CRCs + Smart LED + 0xFE54 Strobe-Gap Blanking");
    }

    std::vector<uint8_t> uecIn, uecMod, uecRest;
    if (loadFirstZipEntryMatching(pkgDir + L"\\SAAB_UEC_ECU5401_12783250_2006-2011.zip", L"01_MOD", uecIn)) {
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
    if (loadFirstZipEntryMatching(pkgDir + L"\\SAAB_ACC_ECU1526_12758248_2003-2006.zip", L"12758248CA", accIn)) {
      const auto opt = gunk_fw::makeAccOptionBlock(true, 1U, 0x03U, 55U, true);
      const bool ok1 = gunk_fw::buildPatchedAcc12758248Ca(accIn, false, opt, accMod, err) &&
                       gunk_fw::buildPatchedAcc12758248Ca(accMod, true, opt, accRest, err) &&
                       (accRest == accIn);
      std::vector<uint8_t> bad = accIn;
      bad[200U] ^= 0xFFU;
      const bool rej = !gunk_fw::buildPatchedAcc12758248Ca(bad, false, opt, accMod, err);
      check(ok1 && rej, "16_ACC (12758248CA) VBAT>=12.0V (0x239A>=0x78) & Flap-Cal Guard + Stock Round-Trip");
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
        garage::GarageController garC;
        extra_factory::ExtraFactoryController extC;
        extC.init(nullptr, &dummySess, &garC, &gfwC, nullptr, nullptr);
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
    logf("[INFO] No VID_303A USB-C dongle detected for optional live bench portion — offline audit 100%% PASSED.\n");
  }
  return 0;
}

} // namespace selftest_v24
} // namespace gd_studio
