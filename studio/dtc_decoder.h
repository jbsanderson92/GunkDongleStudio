/*
 * GunkDongleStudio(TM) v2.3 - Portable GMLAN / GMW3110 & OBD-II DTC Decoder
 * Clean-room C++17 adaptation of GunkDiag dtc_decoder.h
 */
#pragma once

#include <cstddef>
#include <cstdint>

struct IcmDiagDtcPayload {
  uint8_t  bus_id       = 0;
  char     ecu_tag[8]   = {};
  uint16_t req_id       = 0;
  uint16_t dtc_raw      = 0;
  uint8_t  failure_type = 0;
  uint8_t  status       = 0;
};

struct DtcEntry {
  uint8_t  bus_id       = 0;
  char     ecu_tag[8]   = {};
  uint16_t req_id       = 0;
  uint16_t dtc_raw      = 0;
  uint8_t  failure_type = 0;
  uint8_t  status       = 0;
  char     code[8]      = {};
  char     symptom[48]  = {};
  char     stateStr[16] = {};
  char     desc[64]     = {};
};

static constexpr size_t MAX_DTC_ENTRIES = 128;

void initDtcStore();
void dtcStoreBeginScan();
void dtcStoreAdd(const IcmDiagDtcPayload &pkt);
void dtcStoreClearAll();
size_t dtcStoreCount();
void dtcStoreSnapshot(DtcEntry *out, size_t maxOut, size_t &outCount);

void decodeDtcCode(uint16_t raw, char out[8]);
const char *gmwFailureTypeString(uint8_t ft);
void formatDtcStatusText(uint8_t status, char *out, size_t sz);
const char *lookupSaabDtcDesc(const char *code, uint8_t ft);
