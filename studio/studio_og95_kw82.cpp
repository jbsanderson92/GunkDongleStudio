/*
 * GunkDongleStudio(TM) v2.4 - 1998-2010 Saab OG 9-5 & 1998-2002 OG 9-3 Pin-7 / Pin-8 KW82 & KWP2000 Engine
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "studio_og95_kw82.h"
#include "studio_sec_local.h"
#include "dtc_decoder.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace gd_studio {
namespace og95_kw82 {

namespace {

static constexpr uint8_t kTesterAddr = 0xF1U;

uint8_t sum8Mod256(const uint8_t *b, size_t n) {
  uint32_t s = 0U;
  for (size_t i = 0; i < n; ++i) s += b[i];
  return (uint8_t)(s & 0xFFU);
}

std::string cleanAsciiRun(const uint8_t *p, size_t n) {
  std::string out;
  for (size_t i = 0; i < n; ++i) {
    const uint8_t c = p[i];
    if (c >= 0x21U && c <= 0x7EU) out.push_back((char)c);
  }
  return out;
}

std::string formatIsoDtc16(uint16_t w) {
  static const char kPfx[4] = {'P', 'C', 'B', 'U'};
  char buf[16]{};
  snprintf(buf, sizeof(buf), "%c%04X", kPfx[(w >> 14) & 3U], (unsigned)(w & 0x3FFFU));
  return buf;
}

bool parseKwpFrameFromStream(const std::vector<uint8_t> &raw,
                             uint8_t expectedSrcAddr,
                             std::vector<uint8_t> &outPdu) {
  outPdu.clear();
  for (size_t i = 0; i + 4U < raw.size(); ++i) {
    const uint8_t fmt = raw[i];
    if ((fmt & 0xC0U) != 0x80U && (fmt & 0xC0U) != 0xC0U) continue;
    const uint8_t tgt = raw[i + 1U];
    const uint8_t src = raw[i + 2U];
    if (tgt != kTesterAddr) continue;
    if (expectedSrcAddr != 0U && src != expectedSrcAddr) continue;

    size_t hdrLen = 3U;
    size_t pduLen = (size_t)(fmt & 0x3FU);
    if (pduLen == 0U) {
      if (i + 5U >= raw.size()) continue;
      pduLen = raw[i + 3U];
      hdrLen = 4U;
    }
    if (pduLen == 0U || (i + hdrLen + pduLen + 1U) > raw.size()) continue;
    const uint8_t calc = sum8Mod256(raw.data() + i, hdrLen + pduLen);
    if (raw[i + hdrLen + pduLen] != calc) continue;

    outPdu.assign(raw.begin() + (ptrdiff_t)(i + hdrLen),
                  raw.begin() + (ptrdiff_t)(i + hdrLen + pduLen));
    return true;
  }
  return false;
}

} // namespace

bool kwpFastInitPin(DongleSession &session, uint8_t obdPin, uint8_t ecuAddr) {
  GunkKlineInitReq req{};
  req.obd_pin       = obdPin;
  req.init_mode     = GD_KLINE_INIT_KWP_FAST;
  req.baud          = 10400U;
  req.start_req_len = 5U;
  req.start_req[0]  = 0x81U;
  req.start_req[1]  = ecuAddr;
  req.start_req[2]  = kTesterAddr;
  req.start_req[3]  = 0x81U; // StartCommunication
  req.start_req[4]  = sum8Mod256(req.start_req, 4U);

  GunkKlineInitRsp rsp{};
  if (!session.initKline(req, rsp, 420U)) return false;
  if (rsp.rx_len >= 5U) {
    std::vector<uint8_t> rxVec(rsp.rx_data, rsp.rx_data + std::min<size_t>(rsp.rx_len, sizeof(rsp.rx_data)));
    std::vector<uint8_t> pdu;
    if (parseKwpFrameFromStream(rxVec, ecuAddr, pdu) && !pdu.empty() && pdu[0] == 0xC1U) {
      return true;
    }
  }
  return rsp.status == GD_STATUS_OK && rsp.rx_len > 0U;
}

bool kwpTransceivePdu(DongleSession &session,
                      uint8_t obdPin,
                      uint8_t ecuAddr,
                      const uint8_t *reqPdu,
                      size_t reqLen,
                      std::vector<uint8_t> &outRspPdu,
                      uint16_t timeoutMs) {
  outRspPdu.clear();
  if (!reqPdu || reqLen == 0U || reqLen > 250U) return false;

  std::vector<uint8_t> frame;
  if (reqLen <= 63U) {
    frame.push_back((uint8_t)(0x80U | (uint8_t)reqLen));
    frame.push_back(ecuAddr);
    frame.push_back(kTesterAddr);
  } else {
    frame.push_back(0x80U);
    frame.push_back(ecuAddr);
    frame.push_back(kTesterAddr);
    frame.push_back((uint8_t)reqLen);
  }
  frame.insert(frame.end(), reqPdu, reqPdu + reqLen);
  frame.push_back(sum8Mod256(frame.data(), frame.size()));

  std::vector<uint8_t> rawRx;
  if (!session.transceiveKline(obdPin, frame.data(), (uint16_t)frame.size(), false, timeoutMs, rawRx)) {
    return false;
  }
  if (!parseKwpFrameFromStream(rawRx, ecuAddr, outRspPdu)) {
    return false;
  }
  // Handle NRC 0x78 ResponsePending once if needed
  if (outRspPdu.size() >= 3U && outRspPdu[0] == 0x7FU && outRspPdu[2] == 0x78U) {
    std::vector<uint8_t> follow;
    if (session.transceiveKline(obdPin, nullptr, 0U, false, 1200U, follow)) {
      (void)parseKwpFrameFromStream(follow, ecuAddr, outRspPdu);
    }
  }
  return !outRspPdu.empty();
}

bool kw82ProbeModulePin8(DongleSession &session,
                         uint8_t targetAddr,
                         std::string &outPartNum,
                         std::vector<Og95DtcItem> &outDtcs,
                         bool clearDtcs) {
  outPartNum.clear();
  outDtcs.clear();

  GunkKlineInitReq req{};
  req.obd_pin       = 8U;
  req.init_mode     = GD_KLINE_INIT_ISO9141_5BAUD;
  req.target_addr   = targetAddr;
  req.baud          = 9600U;
  req.start_req_len = 0U;

  GunkKlineInitRsp rsp{};
  if (!session.initKline(req, rsp, 2600U)) return false;

  if (rsp.rx_len > 0U) {
    outPartNum = cleanAsciiRun(rsp.rx_data, std::min<size_t>(rsp.rx_len, sizeof(rsp.rx_data)));
  }

  // KW82 standard ACK (0x09) / Read Faults (0x07) / Clear Faults (0x05) block framing: [len][counter][title][...][0x03]
  const uint8_t cmdByte = clearDtcs ? 0x05U : 0x07U;
  const uint8_t blk[4]  = {0x03U, 0x01U, cmdByte, 0x03U};
  std::vector<uint8_t> rx;
  if (session.transceiveKline(8U, blk, sizeof(blk), false, 350U, rx) && rx.size() >= 4U) {
    if (outPartNum.empty()) outPartNum = "SAAB-KW82";
    if (!clearDtcs) {
      for (size_t i = 2U; i + 2U < rx.size(); i += 3U) {
        if (rx[i] == 0x03U) break;
        const uint16_t w = ((uint16_t)rx[i] << 8) | rx[i + 1U];
        if (w == 0x0000U || w == 0xFFFFU) continue;
        Og95DtcItem item{};
        item.code        = formatIsoDtc16(w);
        item.status      = rx[i + 2U];
        const char *desc = lookupSaabDtcDesc(item.code.c_str(), 0U);
        item.description = (desc && desc[0]) ? desc : "Saab Pin-8 KW82 Fault";
        outDtcs.push_back(std::move(item));
      }
    }
  }
  if (outPartNum.empty()) outPartNum = "KW82-ONLINE";
  return true;
}

bool sweepOg95Pin7AndPin8Modules(DongleSession &session,
                                 std::vector<Og95ModuleScanRow> &outRows,
                                 std::wstring &outSummary) {
  outRows.clear();
  if (!session.isConnected()) {
    outSummary = L"GunkDong USB-C not connected.";
    return false;
  }

  struct Spec {
    const char *tag;
    uint8_t     pin;
    uint8_t     kwpAddr;
    uint8_t     kw82Addr;
  };
  static const Spec kSpecs[] = {
    {"01_ECM \u2022 Trionic 7 (Pin 7)",  7U, 0x11U, 0x00U},
    {"02_TCM \u2022 AW55-50SN (Pin 7)",  7U, 0x18U, 0x00U},
    {"09_ABS \u2022 ESP / TCS (Pin 7)",  7U, 0x28U, 0x00U},
    {"11_DICE \u2022 Body/Lights (Pin 8)", 8U, 0x40U, 0x28U},
    {"12_TWICE \u2022 Immo/Alarm (Pin 8)", 8U, 0x41U, 0x29U},
    {"16_ACC \u2022 Climate (Pin 8)",    8U, 0x98U, 0x24U},
    {"10_SID \u2022 Info Display (Pin 8)", 8U, 0x62U, 0x70U},
    {"08_MIU \u2022 Instrument (Pin 8)", 8U, 0x60U, 0x60U},
  };

  uint32_t onlineCnt = 0U, dtcCnt = 0U;
  for (const auto &sp : kSpecs) {
    Og95ModuleScanRow row{};
    row.tag       = sp.tag;
    row.obd_pin   = sp.pin;
    row.kwp_addr  = sp.kwpAddr;
    row.kw82_addr = sp.kw82Addr;

    // 1. Try KWP2000 10.4k Fast-Init first
    if (sp.kwpAddr != 0U && kwpFastInitPin(session, sp.pin, sp.kwpAddr)) {
      row.online   = true;
      row.protocol = "KWP2000 10.4k";

      std::vector<uint8_t> rx;
      const uint8_t reqHw[2] = {0x1AU, 0x91U};
      if (kwpTransceivePdu(session, sp.pin, sp.kwpAddr, reqHw, 2U, rx, 280U) && rx.size() > 2U && rx[0] == 0x5AU) {
        row.hw_pn = cleanAsciiRun(rx.data() + 2U, rx.size() - 2U);
      }
      const uint8_t reqSw[2] = {0x1AU, 0x94U};
      if (kwpTransceivePdu(session, sp.pin, sp.kwpAddr, reqSw, 2U, rx, 280U) && rx.size() > 2U && rx[0] == 0x5AU) {
        row.sw_pn = cleanAsciiRun(rx.data() + 2U, rx.size() - 2U);
      }
      if (row.sw_pn.empty()) {
        const uint8_t reqSw2[2] = {0x1AU, 0x95U};
        if (kwpTransceivePdu(session, sp.pin, sp.kwpAddr, reqSw2, 2U, rx, 280U) && rx.size() > 2U && rx[0] == 0x5AU) {
          row.sw_pn = cleanAsciiRun(rx.data() + 2U, rx.size() - 2U);
        }
      }

      // KWP2000 $18 00 FF 00 ReadDiagnosticTroubleCodesByStatus
      const uint8_t reqDtc[4] = {0x18U, 0x00U, 0xFFU, 0x00U};
      if (kwpTransceivePdu(session, sp.pin, sp.kwpAddr, reqDtc, 4U, rx, 380U) &&
          rx.size() >= 2U && rx[0] == 0x58U) {
        const uint8_t nDtcs = rx[1];
        for (size_t i = 0; i < nDtcs && (2U + i * 3U + 2U) < rx.size(); ++i) {
          const size_t o   = 2U + i * 3U;
          const uint16_t w = ((uint16_t)rx[o] << 8) | rx[o + 1U];
          if (w == 0U) continue;
          Og95DtcItem dt{};
          dt.code        = formatIsoDtc16(w);
          dt.status      = rx[o + 2U];
          const char *ds = lookupSaabDtcDesc(dt.code.c_str(), 0U);
          dt.description = (ds && ds[0]) ? ds : "Saab KWP2000 Fault";
          row.dtcs.push_back(std::move(dt));
        }
      }
      const uint8_t stopReq = 0x82U;
      (void)kwpTransceivePdu(session, sp.pin, sp.kwpAddr, &stopReq, 1U, rx, 120U);
    } else if (sp.pin == 8U && sp.kw82Addr != 0U) {
      // 2. Fallback to Saab Pin-8 5-baud 9600-baud KW82 for early 1998-2001 modules
      std::string pn;
      std::vector<Og95DtcItem> dtcs;
      if (kw82ProbeModulePin8(session, sp.kw82Addr, pn, dtcs, false)) {
        row.online   = true;
        row.protocol = "KW82 9600";
        row.hw_pn    = pn;
        row.dtcs     = std::move(dtcs);
      }
    }

    if (row.online) {
      onlineCnt++;
      dtcCnt += (uint32_t)row.dtcs.size();
    }
    outRows.push_back(std::move(row));
  }

  (void)session.configureKline(0U, 10400U, 5000U, true);
  wchar_t sum[220];
  if (onlineCnt == 0U) {
    swprintf(sum, 220, L"NO VEHICLE DETECTED \u2014 0 / %u OG 9-5 / OG 9-3 Pin 7+8 modules responded (check OBD plug & Ignition ON).",
             (unsigned)outRows.size());
  } else {
    swprintf(sum, 220, L"OG 9-5 / OG 9-3 Pin 7 + Pin 8 Sweep Complete: %u / %u modules online, %u DTC(s).",
             (unsigned)onlineCnt, (unsigned)outRows.size(), (unsigned)dtcCnt);
  }
  outSummary = sum;
  return onlineCnt > 0U;
}

bool clearAllOg95Pin7AndPin8Dtcs(DongleSession &session, std::wstring &outSummary) {
  GunkHelloInfoRsp h{};
  GunkDongTelemetryRsp t{};
  if (session.pollTelemetry(&h, &t) && t.rpm > 0U) {
    outSummary = L"Blocked: Engine must be OFF (Key ON, RPM == 0) before clearing OG 9-5 / OG 9-3 DTCs.";
    return false;
  }

  const struct { uint8_t pin; uint8_t kwp; uint8_t kw82; } kTargets[] = {
    {7U, 0x11U, 0x00U}, {7U, 0x18U, 0x00U}, {7U, 0x28U, 0x00U},
    {8U, 0x40U, 0x28U}, {8U, 0x41U, 0x29U}, {8U, 0x98U, 0x24U}, {8U, 0x62U, 0x70U}, {8U, 0x60U, 0x60U}
  };
  uint32_t clearedMods = 0U;
  for (const auto &tg : kTargets) {
    if (tg.kwp != 0U && kwpFastInitPin(session, tg.pin, tg.kwp)) {
      std::vector<uint8_t> rx;
      const uint8_t clr[3] = {0x14U, 0xFFU, 0x00U};
      if (kwpTransceivePdu(session, tg.pin, tg.kwp, clr, 3U, rx, 350U) && !rx.empty() && rx[0] == 0x54U) {
        clearedMods++;
      }
      const uint8_t stopReq = 0x82U;
      (void)kwpTransceivePdu(session, tg.pin, tg.kwp, &stopReq, 1U, rx, 100U);
    } else if (tg.pin == 8U && tg.kw82 != 0U) {
      std::string pn;
      std::vector<Og95DtcItem> d;
      if (kw82ProbeModulePin8(session, tg.kw82, pn, d, true)) clearedMods++;
    }
  }
  (void)session.configureKline(0U, 10400U, 5000U, true);
  wchar_t buf[160];
  swprintf(buf, 160, L"Cleared DTCs across %u OG 9-5 / OG 9-3 Pin 7 & Pin 8 module(s).", (unsigned)clearedMods);
  outSummary = buf;
  return clearedMods > 0U;
}

bool readOg95DiceTwiceCoding(DongleSession &session, Og95DiceTwiceCoding &outCoding, std::wstring &outErr) {
  outCoding = Og95DiceTwiceCoding{};
  if (!session.isConnected()) {
    outErr = L"Connect GunkDong USB-C first.";
    return false;
  }

  bool anyOk = false;
  // 1. DICE (0x40 on Pin 8): KWP2000 $21 30 comfort block (DRL, Follow-Me-Home, Heated Seats)
  if (kwpFastInitPin(session, 8U, 0x40U)) {
    std::vector<uint8_t> rx;
    const uint8_t rd[2] = {0x21U, 0x30U};
    if (kwpTransceivePdu(session, 8U, 0x40U, rd, 2U, rx, 380U) && rx.size() >= 6U && rx[0] == 0x61U) {
      outCoding.raw_dice_blk      = std::vector<uint8_t>(rx.begin() + 2, rx.end());
      outCoding.drl_mode          = (uint8_t)(outCoding.raw_dice_blk[0] & 0x03U);
      const uint8_t fmhIdx        = (uint8_t)((outCoding.raw_dice_blk[1] >> 4) & 0x03U);
      outCoding.fmh_seconds       = (uint8_t)(20U + fmhIdx * 10U);
      outCoding.auto_heated_seats = ((outCoding.raw_dice_blk[2] & 0x01U) != 0U);
      anyOk = true;
    }
    const uint8_t stopReq = 0x82U;
    (void)kwpTransceivePdu(session, 8U, 0x40U, &stopReq, 1U, rx, 100U);
  }

  // 2. TWICE (0x41 on Pin 8): KWP2000 $21 31 alarm/locking block (Chirp, Turn-Flash, Auto Speed-Lock)
  if (kwpFastInitPin(session, 8U, 0x41U)) {
    std::vector<uint8_t> rx;
    const uint8_t rd[2] = {0x21U, 0x31U};
    if (kwpTransceivePdu(session, 8U, 0x41U, rd, 2U, rx, 380U) && rx.size() >= 5U && rx[0] == 0x61U) {
      outCoding.raw_twice_blk   = std::vector<uint8_t>(rx.begin() + 2, rx.end());
      outCoding.lock_chirp_mode = (uint8_t)(outCoding.raw_twice_blk[0] & 0x03U);
      outCoding.auto_speed_lock = ((outCoding.raw_twice_blk[1] & 0x04U) != 0U);
      anyOk = true;
    }
    const uint8_t stopReq = 0x82U;
    (void)kwpTransceivePdu(session, 8U, 0x41U, &stopReq, 1U, rx, 100U);
  }

  (void)session.configureKline(0U, 10400U, 5000U, true);
  if (!anyOk) {
    outErr = L"No Pin-8 response from OG 9-5 / OG 9-3 DICE (0x40) or TWICE (0x41) \u2014 ensure ignition is ON.";
    return false;
  }
  outCoding.valid = true;
  return true;
}

bool writeOg95DiceTwiceCoding(DongleSession &session, const Og95DiceTwiceCoding &coding, std::wstring &outErr) {
  if (!session.isConnected()) {
    outErr = L"Connect GunkDong USB-C first.";
    return false;
  }
  (void)sec_local::ensureLocalVaultReady(true, nullptr);

  bool diceOk = false, twiceOk = false;

  // 1. Write DICE ($3B 30) on Pin 8
  if (kwpFastInitPin(session, 8U, 0x40U)) {
    std::vector<uint8_t> blk = coding.raw_dice_blk;
    if (blk.size() < 4U) blk.resize(4U, 0x00U);
    blk[0] = (uint8_t)((blk[0] & 0xFCU) | (coding.drl_mode & 0x03U));
    const uint8_t fmhIdx = (uint8_t)std::clamp<int>(((int)coding.fmh_seconds - 20) / 10, 0, 3);
    blk[1] = (uint8_t)((blk[1] & 0xCFU) | ((fmhIdx & 0x03U) << 4));
    if (coding.auto_heated_seats) blk[2] |= 0x01U; else blk[2] &= (uint8_t)~0x01U;

    std::vector<uint8_t> wr = {0x3BU, 0x30U};
    wr.insert(wr.end(), blk.begin(), blk.end());
    std::vector<uint8_t> rx;
    if (kwpTransceivePdu(session, 8U, 0x40U, wr.data(), wr.size(), rx, 450U) &&
        !rx.empty() && rx[0] == 0x7BU) {
      diceOk = true;
    }
    const uint8_t stopReq = 0x82U;
    (void)kwpTransceivePdu(session, 8U, 0x40U, &stopReq, 1U, rx, 100U);
  }

  // 2. Write TWICE ($27 01 -> $3B 31) on Pin 8
  if (kwpFastInitPin(session, 8U, 0x41U)) {
    std::vector<uint8_t> rx;
    const uint8_t sReq[2] = {0x27U, 0x01U};
    if (kwpTransceivePdu(session, 8U, 0x41U, sReq, 2U, rx, 400U) && rx.size() >= 4U && rx[0] == 0x67U) {
      uint16_t seed = (uint16_t)(((uint16_t)rx[2] << 8) | rx[3]);
      if (seed != 0U) {
        uint16_t key = 0U;
        if (sec_local::computeSeedKey16Internal(seed, sec_local::kAlgoOg95Twice, key, nullptr)) {
          uint8_t kReq[4] = {0x27U, 0x02U, (uint8_t)((key >> 8) & 0xFFU), (uint8_t)(key & 0xFFU)};
          (void)kwpTransceivePdu(session, 8U, 0x41U, kReq, 4U, rx, 400U);
          SecureZeroMemory(kReq, sizeof(kReq));
        }
        SecureZeroMemory(&key, sizeof(key));
      }
      SecureZeroMemory(&seed, sizeof(seed));
    }

    std::vector<uint8_t> blk = coding.raw_twice_blk;
    if (blk.size() < 4U) blk.resize(4U, 0x00U);
    blk[0] = (uint8_t)((blk[0] & 0xFCU) | (coding.lock_chirp_mode & 0x03U));
    if (coding.auto_speed_lock) blk[1] |= 0x04U; else blk[1] &= (uint8_t)~0x04U;

    std::vector<uint8_t> wr = {0x3BU, 0x31U};
    wr.insert(wr.end(), blk.begin(), blk.end());
    if (kwpTransceivePdu(session, 8U, 0x41U, wr.data(), wr.size(), rx, 450U) &&
        !rx.empty() && rx[0] == 0x7BU) {
      twiceOk = true;
    }
    const uint8_t stopReq = 0x82U;
    (void)kwpTransceivePdu(session, 8U, 0x41U, &stopReq, 1U, rx, 100U);
  }

  (void)session.configureKline(0U, 10400U, 5000U, true);
  if (!diceOk && !twiceOk) {
    outErr = L"Failed writing DICE/TWICE Pin-8 comfort options (check Key ON & security session).";
    return false;
  }
  return true;
}

} // namespace og95_kw82
} // namespace gd_studio
