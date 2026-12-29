/*
 * GunkDongleStudio(TM) v2.4 - 1998-2010 Saab OG 9-5 & 1998-2002 OG 9-3 Pin-7 / Pin-8 KW82 & KWP2000 Engine
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once

#include "studio_backend.h"

#include <cstdint>
#include <string>
#include <vector>

namespace gd_studio {
namespace og95_kw82 {

struct Og95DtcItem {
  std::string code;        // e.g. "B1605-00" or "P1110"
  uint8_t     status = 0;
  std::string description;
};

struct Og95ModuleScanRow {
  std::string              tag;       // e.g. "T7_ECM (Pin 7)", "DICE (Pin 8)", "TWICE (Pin 8)"
  uint8_t                  obd_pin = 8;
  uint8_t                  kwp_addr = 0;
  uint8_t                  kw82_addr = 0;
  bool                     online = false;
  std::string              protocol;  // "KWP2000 10.4k" or "KW82 9600"
  std::string              hw_pn;
  std::string              sw_pn;
  std::vector<Og95DtcItem> dtcs;
};

struct Og95DiceTwiceCoding {
  bool    valid             = false;
  uint8_t drl_mode          = 0;  // 0=Alt 1 (ON), 1=Alt 2 (Switchable), 2=Alt 3 (OFF)
  uint8_t fmh_seconds       = 30; // 20, 30, 40, 50
  uint8_t lock_chirp_mode   = 1;  // 0=Silent Turn-Flash, 1=1x Chirp+Flash, 2=2x Chirp+Flash
  bool    auto_speed_lock   = false;
  bool    auto_heated_seats = false;
  std::vector<uint8_t> raw_dice_blk;
  std::vector<uint8_t> raw_twice_blk;
};

// Initializes KWP2000 Fast-Init (10400 baud) on Pin 7 or Pin 8 and exchanges a KWP service PDU
bool kwpFastInitPin(DongleSession &session, uint8_t obdPin, uint8_t ecuAddr);
bool kwpTransceivePdu(DongleSession &session,
                      uint8_t obdPin,
                      uint8_t ecuAddr,
                      const uint8_t *reqPdu,
                      size_t reqLen,
                      std::vector<uint8_t> &outRspPdu,
                      uint16_t timeoutMs = 450U);

// Fallback 5-baud 9600-baud KW82 init & block query on Saab OBD Pin 8 (1998-2001 DICE/TWICE/ACC/SID)
bool kw82ProbeModulePin8(DongleSession &session,
                         uint8_t targetAddr,
                         std::string &outPartNum,
                         std::vector<Og95DtcItem> &outDtcs,
                         bool clearDtcs = false);

// Sweeps all OG 9-5 / OG 9-3 modules across OBD Pin 7 (T7, TCM, ABS/ESP) & Pin 8 (DICE, TWICE, ACC, SID, MIU)
bool sweepOg95Pin7AndPin8Modules(DongleSession &session,
                                 std::vector<Og95ModuleScanRow> &outRows,
                                 std::wstring &outSummary);

// Clears DTCs across all online OG 9-5 / OG 9-3 Pin 7 & Pin 8 modules (requires RPM == 0)
bool clearAllOg95Pin7AndPin8Dtcs(DongleSession &session, std::wstring &outSummary);

// Reads & writes OG 9-5 / OG 9-3 DICE & TWICE comfort coding over OBD Pin 8
bool readOg95DiceTwiceCoding(DongleSession &session, Og95DiceTwiceCoding &outCoding, std::wstring &outErr);
bool writeOg95DiceTwiceCoding(DongleSession &session, const Og95DiceTwiceCoding &coding, std::wstring &outErr);

} // namespace og95_kw82
} // namespace gd_studio
