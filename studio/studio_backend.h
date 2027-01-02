/*
 * GunkDongleStudio(TM) v2.1.0 - Native Win32 Backend Engine
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Includes:
 *   - VID_303A USB-C COM Port Auto-Scanner
 *   - Thread-Safe Native COBS Wire Client with Instant 0x00x8 Release-to-Idle
 *   - Cooperative J2534 Preemption (Local\GunkDongleYieldComPort)
 *   - 200-Frame Ascending-Payload USB-C Cable Integrity Benchmark
 *   - Commercial Windows App, 32-Bit SAE J2534-1/2 & Native ISO 22900-2 D-PDU Installer
 *   - GPIO0 Capless 220k/15k VBAT Divider Preset NVS Calibration Engine
 *   - Zero-Dependency Native C++ ESP32-C6 ROM SLIP .bin Firmware Updater
 *   - Automated Live Hardware CLI Smoke Test (--selftest COMxx)
 */
#pragma once

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <sddl.h>
#include <setupapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <objbase.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "studio_res.h"
#include "gunkdong_cobs_proto.h"
#include "gunkdong_blkx_proto.h"
#include "gunk_virtual_tis.h"
#include "gunk_gpack.h"
#include "studio_ownerdraw_ui.h"
#include "studio_winrt_ble.h"

namespace gd_studio {

inline std::atomic<bool> g_studioTechHexView{false};
inline bool isStudioTechHexView() { return g_studioTechHexView.load(std::memory_order_relaxed); }
inline bool toggleStudioTechHexView() {
  const bool next = !g_studioTechHexView.load(std::memory_order_relaxed);
  g_studioTechHexView.store(next, std::memory_order_relaxed);
  return next;
}

static constexpr uint8_t GD_BUS_PBUS_500K = 0U;
static constexpr uint8_t GD_BUS_IBUS_33K3 = 1U;

static constexpr const wchar_t *kYieldComEventNameW = L"Local\\GunkDongleYieldComPort";

struct ComPortEntry {
  std::wstring port;              // e.g. L"COM23" or L"BLE:58:E6:C5:17:0C:10"
  std::wstring display;           // e.g. L"USB-C  •  COM23 (Gunk Dongle)" or L"BLE  •  Gunk Dongle-10 (-48 dBm)"
  bool         is_vid_303a = false;
  bool         is_ble      = false;
  uint64_t     ble_address = 0ULL;
  int16_t      ble_rssi    = -100;
  int          ble_bars    = 0;   // 0..4 RSSI bars
  std::wstring ble_name;
};

struct CableTestResult {
  bool     ran             = false;
  bool     passed          = false;
  bool     warn            = false;
  uint32_t frames_total    = 200;
  uint32_t frames_passed   = 0;
  uint32_t crc_errors      = 0;
  uint32_t seq_drops       = 0;
  uint32_t retries         = 0;
  double   min_rtt_ms      = 0.0;
  double   avg_rtt_ms      = 0.0;
  double   max_rtt_ms      = 0.0;
  double   throughput_kbps = 0.0;
  std::wstring verdict;
  std::wstring detail;
};

struct J2534Status {
  bool         app_installed      = false;
  std::wstring app_exe_path;
  bool         registered         = false;
  bool         dll_exists         = false;
  std::wstring dll_path;
  std::wstring dll_version        = L"\u2014";
  std::wstring com_port           = L"AUTO";
  bool         dpdu_registered    = false;
  bool         dpdu_root_exists   = false;
  std::wstring dpdu_root_path;
  bool         mdi_backup_present = false;
  std::wstring mdi_backup_path;
  bool         kline_reg_enabled  = true;
};

enum KlineRoutingProfile : int {
  KLINE_PROF_CAN_ONLY        = 0, // CAN-Only Build (ISO9141/14230 reg = 0)
  KLINE_PROF_DUAL_AUTOSWITCH = 1, // DEFAULT: Dual K-Line Pin 7 + Saab Pin 8 Auto-Switch (7->7, 8->8, 7+8->7, 24:8 28:8 70:8, reg = 1)
  KLINE_PROF_BRIDGED_78      = 2, // Bridged Pins 7+8 OBD Cable (All -> Pin 7, empty FastInitPins, reg = 1)
  KLINE_PROF_CUSTOM          = 3, // Custom Pin Map & FastInitPins (reg = 1)
};

struct GunkDpduConfig {
  int          profile           = KLINE_PROF_DUAL_AUTOSWITCH; // Out-of-the-box default!
  int          pin7              = 7;
  int          pin8              = 8;
  int          pin7and8          = 7;
  std::string  fast_init_pins    = "24:8 28:8 70:8";
  bool         write_log         = false;
  bool         kline_reg_enabled = true;
};

struct J2534ProbeResult {
  bool                      ran          = false;
  bool                      passed       = false;
  bool                      vehicle_live = false;
  std::vector<std::wstring> lines;
  std::wstring              verdict;
};

inline std::wstring utf8ToWide(const char *s, size_t max_n = 0) {
  if (!s) return L"";
  size_t n = (max_n > 0) ? strnlen(s, max_n) : strlen(s);
  if (n == 0) return L"";
  int wlen = MultiByteToWideChar(CP_UTF8, 0, s, (int)n, nullptr, 0);
  if (wlen <= 0) return L"";
  std::wstring out((size_t)wlen, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s, (int)n, &out[0], wlen);
  return out;
}

inline std::string wideToUtf8(const std::wstring &w) {
  if (w.empty()) return "";
  int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  if (len <= 0) return "";
  std::string out((size_t)len, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &out[0], len, nullptr, nullptr);
  return out;
}

inline int extractComNumber(const std::wstring &p) {
  if (p.size() > 3 && (_wcsnicmp(p.c_str(), L"COM", 3) == 0)) {
    return _wtoi(p.c_str() + 3);
  }
  return 9999;
}

// Strictly enumerate ONLY attached ESP32-C6 VID_303A COM ports via SetupAPI + Registry (never touch other COM ports!)
inline std::vector<ComPortEntry> enumerateComPorts() {
  std::set<std::wstring> vid303aPorts;

  // 1. Primary Windows SetupAPI enumeration of present USB VID_303A devices
  HDEVINFO hInfo = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
  if (hInfo != INVALID_HANDLE_VALUE) {
    DWORD devIdx = 0;
    SP_DEVINFO_DATA devData = {};
    devData.cbSize = sizeof(devData);
    while (SetupDiEnumDeviceInfo(hInfo, devIdx++, &devData)) {
      wchar_t hwIds[512] = {};
      DWORD regType = 0, reqSz = 0;
      bool is303a = false;
      if (SetupDiGetDeviceRegistryPropertyW(hInfo, &devData, SPDRP_HARDWAREID,
                                            &regType, reinterpret_cast<PBYTE>(hwIds),
                                            sizeof(hwIds) - sizeof(wchar_t) * 2U, &reqSz)) {
        const wchar_t *p = hwIds;
        while (*p != L'\0') {
          if (StrStrIW(p, L"VID_303A") != nullptr) { is303a = true; break; }
          if (regType != REG_MULTI_SZ) break;
          p += wcslen(p) + 1U;
        }
      }
      if (!is303a) continue;

      HKEY hDevKey = SetupDiOpenDevRegKey(hInfo, &devData, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
      if (hDevKey != INVALID_HANDLE_VALUE && hDevKey != nullptr) {
        wchar_t portBuf[64] = {};
        DWORD pType = 0, pCb = sizeof(portBuf) - sizeof(wchar_t);
        if (RegQueryValueExW(hDevKey, L"PortName", nullptr, &pType,
                             reinterpret_cast<LPBYTE>(portBuf), &pCb) == ERROR_SUCCESS &&
            pType == REG_SZ) {
          std::wstring p(portBuf);
          for (auto &ch : p) ch = (wchar_t)towupper(ch);
          if (p.rfind(L"COM", 0) == 0) {
            vid303aPorts.insert(p);
          }
        }
        RegCloseKey(hDevKey);
      }
    }
    SetupDiDestroyDeviceInfoList(hInfo);
  }

  // 2. Fallback intersection: active HARDWARE\DEVICEMAP\SERIALCOMM ports matching Enum\USB\VID_303A*
  if (vid303aPorts.empty()) {
    std::set<std::wstring> activePorts;
    HKEY hMap = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DEVICEMAP\\SERIALCOMM",
                      0, KEY_READ, &hMap) == ERROR_SUCCESS) {
      DWORD idx = 0;
      wchar_t valName[256];
      BYTE valData[256];
      while (true) {
        DWORD cchName = 256;
        DWORD cbData  = sizeof(valData) - sizeof(wchar_t);
        DWORD type    = 0;
        memset(valData, 0, sizeof(valData));
        if (RegEnumValueW(hMap, idx++, valName, &cchName, nullptr, &type, valData, &cbData) != ERROR_SUCCESS) break;
        if (type == REG_SZ) {
          std::wstring p(reinterpret_cast<const wchar_t *>(valData));
          for (auto &ch : p) ch = (wchar_t)towupper(ch);
          if (p.rfind(L"COM", 0) == 0) activePorts.insert(p);
        }
      }
      RegCloseKey(hMap);
    }

    HKEY hUsb = nullptr;
    if (!activePorts.empty() &&
        RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Enum\\USB",
                      0, KEY_READ, &hUsb) == ERROR_SUCCESS) {
      DWORD idxVid = 0;
      wchar_t vidKey[256];
      while (true) {
        DWORD cchVid = 256;
        if (RegEnumKeyExW(hUsb, idxVid++, vidKey, &cchVid, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        if (!StrStrIW(vidKey, L"VID_303A")) continue;

        HKEY hVid = nullptr;
        if (RegOpenKeyExW(hUsb, vidKey, 0, KEY_READ, &hVid) == ERROR_SUCCESS) {
          DWORD idxInst = 0;
          wchar_t instKey[256];
          while (true) {
            DWORD cchInst = 256;
            if (RegEnumKeyExW(hVid, idxInst++, instKey, &cchInst, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            std::wstring dpPath = std::wstring(instKey) + L"\\Device Parameters";
            HKEY hDp = nullptr;
            if (RegOpenKeyExW(hVid, dpPath.c_str(), 0, KEY_READ, &hDp) == ERROR_SUCCESS) {
              wchar_t portBuf[64] = {};
              DWORD type = 0, cb = sizeof(portBuf) - sizeof(wchar_t);
              if (RegQueryValueExW(hDp, L"PortName", nullptr, &type, (LPBYTE)portBuf, &cb) == ERROR_SUCCESS &&
                  type == REG_SZ) {
                std::wstring p(portBuf);
                for (auto &ch : p) ch = (wchar_t)towupper(ch);
                if (p.rfind(L"COM", 0) == 0 && activePorts.count(p) > 0) {
                  vid303aPorts.insert(p);
                }
              }
              RegCloseKey(hDp);
            }
          }
          RegCloseKey(hVid);
        }
      }
      RegCloseKey(hUsb);
    }
  }

  std::vector<ComPortEntry> list;
  for (const auto &p : vid303aPorts) {
    ComPortEntry e;
    e.port        = p;
    e.is_vid_303a = true;
    e.is_ble      = false;
    e.display     = L"USB-C  \u2022  " + p + L" (Gunk Dongle)";
    list.push_back(e);
  }

  std::sort(list.begin(), list.end(), [](const ComPortEntry &a, const ComPortEntry &b) {
    return extractComNumber(a.port) < extractComNumber(b.port);
  });
  return list;
}

inline std::vector<ComPortEntry> enumerateDongleEndpoints(uint32_t bleScanWaitMs = 0U) {
  std::vector<ComPortEntry> list = enumerateComPorts();
  const auto bleDevs = winrt_ble::scanBleDongles(bleScanWaitMs);
  for (const auto &bd : bleDevs) {
    ComPortEntry e;
    e.port        = L"BLE:" + bd.address_str;
    e.display     = bd.display;
    e.is_vid_303a = false;
    e.is_ble      = true;
    e.ble_address = bd.bluetooth_address;
    e.ble_rssi    = bd.rssi_dbm;
    e.ble_bars    = bd.signal_bars;
    e.ble_name    = bd.name;
    list.push_back(std::move(e));
  }
  return list;
}

inline uint32_t getWindowsSuiteHostBindId() {
  static uint32_t s_id = 0U;
  if (s_id != 0U) return s_id;
  wchar_t comp[MAX_COMPUTERNAME_LENGTH + 4]{};
  DWORD sz = MAX_COMPUTERNAME_LENGTH + 1;
  if (!GetComputerNameW(comp, &sz) || sz == 0) {
    wcscpy_s(comp, L"GUNKSUITE_WINPC");
  }
  const std::string u8 = wideToUtf8(comp);
  uint32_t crc = gunk_vtis::crc32Ieee(reinterpret_cast<const uint8_t *>(u8.data()), u8.size());
  if (crc == 0U) crc = 0x47535043UL;
  s_id = (crc | 0x80000000UL);
  return s_id;
}

inline std::wstring formatActiveVehicleBanner(const gunk_vtis::FastCarManifestResult &mf) {
  if (!mf.ok) return L"";
  char vinBuf[18]{};
  memcpy(vinBuf, mf.scan.vin, 17U);
  vinBuf[17] = '\0';
  const std::string vin(vinBuf);

  uint16_t my = mf.scan.model_year;
  if (my < 1998U || my > 2015U) my = 2006U;
  const wchar_t *plat = (mf.scan.platform_code == 2U) ? L"9460 BLS" : L"9440";

  const wchar_t *eng = L"9-3";
  if (vin.size() >= 8U) {
    switch (toupper(static_cast<unsigned char>(vin[7]))) {
      case 'F': eng = L"1.8t"; break;
      case 'N': eng = L"2.0t"; break;
      case 'Y': eng = L"2.0T"; break;
      case 'U':
      case 'R': eng = L"2.8T V6"; break;
      case 'W':
      case 'V':
      case 'Z':
      case 'P': eng = L"1.9 TiD"; break;
      case 'B': eng = L"1.8i"; break;
      default:  eng = (mf.scan.platform_code == 2U) ? L"2.0T" : L"2.0T"; break;
    }
  }
  std::string tail = (vin.size() >= 6U) ? vin.substr(vin.size() - 6U) : vin;
  if (tail.empty()) tail = "ONLINE";
  wchar_t out[128];
  swprintf(out, 128, L"%u %ls %ls \u00B7 VIN ...%hs",
           static_cast<unsigned>(my), plat, eng, tail.c_str());
  return out;
}

inline bool isVid303aComPort(const std::wstring &comPort) {
  if (comPort.empty()) return false;
  const auto ports = enumerateComPorts();
  for (const auto &e : ports) {
    if (_wcsicmp(e.port.c_str(), comPort.c_str()) == 0 && e.is_vid_303a) {
      return true;
    }
  }
  return false;
}

// Clean-room Cheshire & Baker COBS encode/decode
inline size_t cobsEncode(const uint8_t *in, size_t len, uint8_t *out) {
  size_t read_idx  = 0;
  size_t write_idx = 1;
  size_t code_idx  = 0;
  uint8_t code     = 1;
  while (read_idx < len) {
    const uint8_t b = in[read_idx++];
    if (b == 0U) {
      out[code_idx] = code;
      code = 1;
      code_idx = write_idx++;
    } else {
      out[write_idx++] = b;
      code++;
      if (code == 0xFFU) {
        out[code_idx] = code;
        code = 1;
        code_idx = write_idx++;
      }
    }
  }
  out[code_idx] = code;
  return write_idx;
}

inline size_t cobsDecode(const uint8_t *in, size_t len, uint8_t *out, size_t max_out) {
  if (len == 0) return 0;
  size_t read_idx  = 0;
  size_t write_idx = 0;
  while (read_idx < len) {
    const uint8_t code = in[read_idx++];
    if (code == 0U || (read_idx + code - 1U) > len) return 0;
    for (uint8_t i = 1; i < code; ++i) {
      if (write_idx >= max_out) return 0;
      out[write_idx++] = in[read_idx++];
    }
    if (code < 0xFFU && read_idx < len) {
      if (write_idx >= max_out) return 0;
      out[write_idx++] = 0U;
    }
  }
  return write_idx;
}

inline uint32_t xorshift32Step(uint32_t &state) {
  uint32_t x = (state != 0U) ? state : 0x6D2B79F5UL;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  state = x;
  return x;
}

inline void fillPrngBytes(uint8_t *dst, uint16_t len, uint32_t seed) {
  uint32_t st = (seed != 0U) ? seed : 0xA55A6793UL;
  uint16_t i = 0;
  while (i + 4U <= len) {
    const uint32_t v = xorshift32Step(st);
    dst[i + 0] = (uint8_t)(v & 0xFFU);
    dst[i + 1] = (uint8_t)((v >> 8) & 0xFFU);
    dst[i + 2] = (uint8_t)((v >> 16) & 0xFFU);
    dst[i + 3] = (uint8_t)((v >> 24) & 0xFFU);
    i = (uint16_t)(i + 4U);
  }
  if (i < len) {
    uint32_t v = xorshift32Step(st);
    while (i < len) {
      dst[i++] = (uint8_t)(v & 0xFFU);
      v >>= 8;
    }
  }
}

inline HANDLE openSerialNoReset(const std::wstring &comPort, DWORD baud = 115200, DWORD *outWinErr = nullptr,
                                bool overlapped = false) {
  std::wstring path = L"\\\\.\\" + comPort;
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                         OPEN_EXISTING, overlapped ? FILE_FLAG_OVERLAPPED : 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    if (outWinErr) *outWinErr = GetLastError();
    return INVALID_HANDLE_VALUE;
  }
  if (outWinErr) *outWinErr = ERROR_SUCCESS;

  SetupComm(h, 32768, 32768);
  DCB dcb = {};
  dcb.DCBlength = sizeof(dcb);
  if (GetCommState(h, &dcb)) {
    dcb.BaudRate    = baud;
    dcb.ByteSize    = 8;
    dcb.Parity      = NOPARITY;
    dcb.StopBits    = ONESTOPBIT;
    dcb.fBinary     = TRUE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE;
    dcb.fRtsControl = RTS_CONTROL_DISABLE;
    SetCommState(h, &dcb);
  }
  EscapeCommFunction(h, CLRRTS);
  EscapeCommFunction(h, SETDTR);

  COMMTIMEOUTS to = {};
  to.ReadIntervalTimeout         = MAXDWORD;
  to.ReadTotalTimeoutMultiplier  = MAXDWORD;
  to.ReadTotalTimeoutConstant    = overlapped ? 15 : 2;
  to.WriteTotalTimeoutMultiplier = 0;
  to.WriteTotalTimeoutConstant   = 250;
  SetCommTimeouts(h, &to);
  PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR);
  return h;
}

inline double qpcNowMs() {
  static LARGE_INTEGER s_freq = {};
  if (s_freq.QuadPart == 0) {
    QueryPerformanceFrequency(&s_freq);
  }
  LARGE_INTEGER now = {};
  QueryPerformanceCounter(&now);
  return (double)now.QuadPart * 1000.0 / (double)s_freq.QuadPart;
}

inline void makeFactoryLedDefaults(GdLedConfig &c) {
  memset(&c, 0, sizeof(c));
  c.led_enabled        = 1U;
  c.brightness_pct     = 100U;
  c.idle_style         = 0U;
  c.blink_with_comfort = 1U;
  c.idle_rgb           = 0x0E7A3AUL;
  c.proto_rgb[0]       = 0x18D860UL; // COBS USB
  c.proto_rgb[1]       = 0x00C8FFUL; // COBS BLE
  c.proto_rgb[2]       = 0x3B82F6UL; // SAE J2534
  c.proto_rgb[3]       = 0xF59E0BUL; // SLCAN
  c.proto_rgb[4]       = 0xA855F7UL; // ELM327
  c.proto_rgb[5]       = 0x14B8A6UL; // GVRET
  c.proto_rgb[6]       = 0xEC4899UL; // K-Line
  c.proto_rgb[7]       = 0xEAB308UL; // Passthrough
  c.txrx_rgb           = 0x00C8FFUL; // Universal TX/RX Strobe - Cyan
}

inline void makeFactoryAutoDefaults(GdAutonomousConfig &c) {
  memset(&c, 0, sizeof(c));
  c.acc_master_enable   = 0U;
  c.acc_zone_sync       = 1U;
  c.acc_driver_temp     = 44U; // 22.0 C
  c.acc_passenger_temp  = 44U;
  c.acc_start_fan       = 1U;  // AUTO
  c.acc_start_airflow   = 1U;  // AUTO
  c.acc_ac_mode         = 0U;
  c.acc_recirc_mode     = 0U;
  c.acc_warmup_enable   = 0U;
  c.acc_warmup_half_c   = 120U; // 60.0 C
  c.acc_warmup_fan      = 1U;
  c.acc_warmup_airflow  = 1U;
  c.acc_cold_defrost    = 0U;
  c.acc_seat_heat       = 0U;
  c.temp_unit_f         = 1U;

  c.comfort_enable      = 0U;
  c.comfort_flashes     = 3U;
  c.tap_window_mode     = 0U;  // 350 ms
  c.opp_tap_cancel      = 1U;
  c.highway_plus2       = 0U;
  c.hazard_abort        = 1U;
  c.extra_flags         = 0U;
  c.trigger_test_acc    = 0U;

  c.win_mask            = 0x01U;
  c.win_open_mode       = GD_WIN_OPEN_OFF;
  c.win_parked_only     = 1U;
  c.native_gunk_fw_mask = 0U;
}

// Mandatory First-Click Duration & Battery Tender Gate across ALL Flash / Programming Wizards
inline bool confirmFlashDurationAndBatteryTenderGate(
    HWND hwndOwner,
    const std::wstring &wizardTitle,
    const std::wstring &estimatedDuration,
    uint16_t liveVbatMv,
    const std::function<void(bool)> &modalGuard = nullptr) {
  wchar_t vbatLine[160];
  if (liveVbatMv > 0U) {
    const double v = static_cast<double>(liveVbatMv) / 1000.0;
    if (liveVbatMv < 11400U) {
      swprintf(vbatLine, 160,
               L"Live OBD VBAT: %.2f V  [WARNING: BELOW 11.40 V HARD FLOOR!]", v);
    } else if (liveVbatMv < 12000U) {
      swprintf(vbatLine, 160,
               L"Live OBD VBAT: %.2f V  [CAUTION: Below 12.00 V recommended tender level]", v);
    } else {
      swprintf(vbatLine, 160, L"Live OBD VBAT: %.2f V  (OK)", v);
    }
  } else {
    swprintf(vbatLine, 160, L"Live OBD VBAT: Pending / USB Bench Check");
  }

  std::wstring msg = L"PRE-FLASH SAFETY CHECK (v3.0.0):\n"
                     L"  GunkDong v3.0.0 pre-loads the entire module update into internal dongle flash memory\n"
                     L"  and verifies full CRC-32 + SHA-256 digests on-chip before touching vehicle modules.\n\n"
                     L"OPERATION:\n  " + wizardTitle +
                     L"\n\nESTIMATED DURATION:\n  " + estimatedDuration +
                     L"\n\n" + vbatLine +
                     L"\n\nMANDATORY PRE-FLASH SAFETY CHECKLIST:\n"
                     L"  \u2022 Wired USB-C or Bluetooth LE connected to a v3.0.0+ GunkDong.\n"
                     L"  \u2022 Stabilized 12.5\u201314.2 V battery charger connected (>= 12.0 V recommended, 10.70 V hard floor).\n"
                     L"  \u2022 Full stock backup saved first; keep ignition key ON & doors undisturbed.\n\n"
                     L"Confirm 12V battery charger is connected, key is ON, and ready to proceed?";

  if (modalGuard) modalGuard(true);
  const int ans = ownerdraw_ui::showThemedModalDialog(
      hwndOwner,
      L"Gunk Dongle 9-3NG & BLS Suite v3.0.0 \u2014 Pre-Flash Safety Check",
      msg,
      {
        {IDYES, L"CONFIRM & PROCEED", ownerdraw_ui::OBTN_EMERALD},
        {IDNO,  L"CANCEL",            ownerdraw_ui::OBTN_NEUTRAL},
      });
  if (modalGuard) modalGuard(false);
  return ans == IDYES;
}

class DongleSession {
public:
  using RawCanRxCallback   = std::function<void(const GunkRawCanFrame &)>;
  using AsyncEventCallback = std::function<void(uint8_t cmd, uint8_t seq, const uint8_t *payload, uint16_t len)>;

  struct IsotpRxEvent {
    uint8_t              bus    = 0;
    uint8_t              flags  = 0;
    uint32_t             can_id = 0;
    std::vector<uint8_t> pdu;
  };

  DongleSession() {
    makeFactoryLedDefaults(m_led);
    makeFactoryAutoDefaults(m_auto);
    memset(&m_hello, 0, sizeof(m_hello));
    memset(&m_telem, 0, sizeof(m_telem));
    memset(&m_ble, 0, sizeof(m_ble));
    memset(&m_vbatCal, 0, sizeof(m_vbatCal));
    memset(&m_lastJobState, 0, sizeof(m_lastJobState));
    m_ble.ble_enabled         = 1U;
    m_vbatCal.ratio_milli     = 15667UL;
    m_vbatCal.diode_offset_mv = 0U;
  }

  ~DongleSession() {
    disconnect();
  }

  bool isConnected() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (!m_connected || m_ioDropped.load()) return false;
    if (m_usingBle) return m_bleClient.isConnected();
    return m_hSerial != INVALID_HANDLE_VALUE;
  }

  bool isTransportOpenLocked() const {
    if (m_ioDropped.load()) return false;
    if (m_usingBle) return m_bleClient.isConnected();
    return m_hSerial != INVALID_HANDLE_VALUE;
  }

  bool hasLinkDropped() const {
    return m_ioDropped.load();
  }

  std::wstring connectedPort() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_port;
  }

  bool hasActiveDongleJob() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_dongleJobActive;
  }

  GdJobRecoveryState cachedPowerlossState() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_lastJobState;
  }

  bool isEcmTrafficPresent() const {
    if (m_ecmTrafficSeen.load()) {
      return true;
    }
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_telem.rpm > 0U;
  }

  double lastEcmTrafficAgeMs() const {
    const double ts = m_lastEcmTrafficQpcMs.load();
    if (ts <= 0.0) return 1e12;
    return std::max(0.0, qpcNowMs() - ts);
  }

  void clearEcmTrafficLatch() {
    m_ecmTrafficSeen.store(false);
    m_lastEcmTrafficQpcMs.store(0.0);
  }

  void setRawCanCallback(RawCanRxCallback cb) {
    std::lock_guard<std::mutex> lk(m_hookMtx);
    m_rawCanHook = std::move(cb);
  }

  void setAsyncEventCallback(AsyncEventCallback cb) {
    std::lock_guard<std::mutex> lk(m_hookMtx);
    m_asyncEvtHook = std::move(cb);
  }

  void getSnapshot(GunkHelloInfoRsp &hello, GunkDongTelemetryRsp &telem,
                   GdLedConfig &led, GdBleConfig &ble, GdAutonomousConfig &autoCfg,
                   GdVbatCalConfig *outVbatCal = nullptr) const {
    std::lock_guard<std::mutex> lk(m_mtx);
    hello   = m_hello;
    telem   = m_telem;
    led     = m_led;
    ble     = m_ble;
    autoCfg = m_auto;
    if (outVbatCal) *outVbatCal = m_vbatCal;
  }

  bool connect(const std::wstring &comPort, std::wstring *outErr = nullptr, bool *outPortBusy = nullptr) {
    if (_wcsnicmp(comPort.c_str(), L"BLE", 3) == 0) {
      uint64_t addr = 0ULL;
      if (comPort.size() > 4U && comPort[3] == L':') {
        (void)winrt_ble::parseBleMacAddressW(comPort.substr(4U), addr);
      }
      return connectBle(addr, outErr);
    }

    std::lock_guard<std::mutex> lk(m_mtx);
    closeLocked(false);
    if (outPortBusy) *outPortBusy = false;

    if (!isVid303aComPort(comPort)) {
      if (outErr) {
        *outErr = comPort + L" is not an attached Gunk Dongle (USB VID_303A).";
      }
      return false;
    }

    DWORD winErr = 0;
    m_hSerial = openSerialNoReset(comPort, 115200, &winErr, true);
    if (m_hSerial == INVALID_HANDLE_VALUE) {
      if (outPortBusy && winErr == ERROR_ACCESS_DENIED) {
        *outPortBusy = true;
      }
      if (outErr) {
        *outErr = (winErr == ERROR_ACCESS_DENIED)
                      ? (comPort + L" is currently in use by another application.")
                      : (L"Could not open " + comPort + L" (unplugged or unavailable).");
      }
      return false;
    }

    m_usingBle = false;
    m_bleAddr  = 0ULL;
    startReaderLocked();

    // Single leading 0x00 delimiter clears partial detect bytes cleanly without triggering 0x00x6 release
    // or disturbing an armed power-loss keepalive session on the C6.
    const uint8_t zero = 0x00U;
    writeRawBytesLocked(&zero, 1);

    GdHelloAuthReqV2 auth2{getWindowsSuiteHostBindId(), GD_HELLO_SUITE_AUTH_MAGIC};
    GunkHelloInfoRsp hello = {};
    uint16_t got = 0;
    bool ok = sendCmdWaitRspLocked(GD_CMD_HELLO_INFO, &auth2, sizeof(auth2),
                                   GD_RSP_HELLO_INFO, &hello, sizeof(hello), got, 380) &&
              (got >= sizeof(GunkHelloInfoRsp));
    if (!ok && !m_ioDropped.load()) {
      // Hot-escape in case another app just left the dongle in J2534 or GVRET binary mode
      // (Note: if a power-loss job is armed on C6, C6 is already in COBS mode so first HELLO succeeds)
      const char esc[] = "\rATZ\r";
      writeRawBytesLocked(esc, 5);
      Sleep(50);
      PurgeComm(m_hSerial, PURGE_RXCLEAR | PURGE_TXCLEAR);
      resetDecoderStateLocked();
      writeRawBytesLocked(&zero, 1);
      ok = sendCmdWaitRspLocked(GD_CMD_HELLO_INFO, &auth2, sizeof(auth2),
                                GD_RSP_HELLO_INFO, &hello, sizeof(hello), got, 480) &&
           (got >= sizeof(GunkHelloInfoRsp));
    }

    if (!ok) {
      closeLocked(false);
      if (outErr) *outErr = L"No Gunk Dongle COBS response on " + comPort + L".";
      return false;
    }

    m_hello     = hello;
    m_port      = comPort;
    m_connected = true;

    GdJobRecoveryState jst = {};
    if (queryPowerlossStateLocked(jst)) {
      m_lastJobState = jst;
    } else {
      memset(&m_lastJobState, 0, sizeof(m_lastJobState));
    }

    pollTelemetryLocked();
    m_dongleJobActive = (m_lastJobState.job_armed != 0U) ||
                        (m_lastJobState.recovery_pending != 0U) ||
                        ((m_telem.hb_flags & (GD_HB_FLG_JOB_ARMED | GD_HB_FLG_RECOVERY_PENDING)) != 0U);
    if (m_telem.rpm > 0U) {
      m_ecmTrafficSeen.store(true);
      m_lastEcmTrafficQpcMs.store(qpcNowMs());
    }

    readLedLocked(m_led);
    readBleLocked(m_ble);
    readAutoLocked(m_auto);
    readVbatCalLocked(m_vbatCal);
    return true;
  }

  bool connectBle(uint64_t btAddr = 0ULL, std::wstring *outErr = nullptr) {
    if (btAddr == 0ULL) {
      const auto found = winrt_ble::scanBleDongles(2400U);
      if (found.empty()) {
        if (outErr) *outErr = L"No GunkDong Bluetooth LE advertisements detected nearby (unplug USB-C or power OBD).";
        return false;
      }
      btAddr = found.front().bluetooth_address;
    }

    std::lock_guard<std::mutex> lk(m_mtx);
    closeLocked(false);
    m_stopReader.store(false);
    m_ioDropped.store(false);
    resetDecoderStateLocked();

    std::wstring bleErr;
    const bool bleUp = m_bleClient.connectByAddress(
        btAddr,
        [this](const uint8_t *bytes, size_t n) { feedIncomingCobsBytes(bytes, n); },
        [this]() { markLinkDroppedFromReader(); },
        &bleErr,
        7000U);
    if (!bleUp) {
      if (outErr) *outErr = bleErr.empty() ? L"Bluetooth LE GATT connection failed." : bleErr;
      return false;
    }

    m_usingBle = true;
    m_bleAddr  = btAddr;

    const uint8_t zero = 0x00U;
    (void)writeRawBytesLocked(&zero, 1U);

    GdHelloAuthReqV2 auth2{getWindowsSuiteHostBindId(), GD_HELLO_SUITE_AUTH_MAGIC};
    GunkHelloInfoRsp hello = {};
    uint16_t got = 0;
    bool ok = sendCmdWaitRspLocked(GD_CMD_HELLO_INFO, &auth2, sizeof(auth2),
                                   GD_RSP_HELLO_INFO, &hello, sizeof(hello), got, 1500U) &&
              (got >= sizeof(GunkHelloInfoRsp));
    if (!ok && !m_ioDropped.load()) {
      resetDecoderStateLocked();
      (void)writeRawBytesLocked(&zero, 1U);
      ok = sendCmdWaitRspLocked(GD_CMD_HELLO_INFO, &auth2, sizeof(auth2),
                                GD_RSP_HELLO_INFO, &hello, sizeof(hello), got, 1600U) &&
           (got >= sizeof(GunkHelloInfoRsp));
    }
    if (!ok) {
      closeLocked(false);
      if (outErr) *outErr = L"No COBS HELLO response from GunkDong over Bluetooth LE.";
      return false;
    }

    m_hello     = hello;
    m_port      = L"BLE:" + winrt_ble::formatBleMacAddressW(btAddr);
    m_connected = true;

    GdJobRecoveryState jst = {};
    if (queryPowerlossStateLocked(jst)) {
      m_lastJobState = jst;
    } else {
      memset(&m_lastJobState, 0, sizeof(m_lastJobState));
    }

    pollTelemetryLocked();
    m_dongleJobActive = (m_lastJobState.job_armed != 0U) ||
                        (m_lastJobState.recovery_pending != 0U) ||
                        ((m_telem.hb_flags & (GD_HB_FLG_JOB_ARMED | GD_HB_FLG_RECOVERY_PENDING)) != 0U);
    if (m_telem.rpm > 0U) {
      m_ecmTrafficSeen.store(true);
      m_lastEcmTrafficQpcMs.store(qpcNowMs());
    }

    readLedLocked(m_led);
    readBleLocked(m_ble);
    readAutoLocked(m_auto);
    readVbatCalLocked(m_vbatCal);
    return true;
  }

  void disconnect() {
    std::lock_guard<std::mutex> lk(m_mtx);
    closeLocked(true);
  }

  // Closes the serial handle immediately without sending 0x00x8 release-to-idle bytes
  // (used when USB-C drops mid-flash or during the Desk Unplug Drill so C6 holds session).
  void closeStaleOnUnplug() {
    std::lock_guard<std::mutex> lk(m_mtx);
    closeLocked(false);
  }

  bool pollTelemetry(GunkHelloInfoRsp *outHello = nullptr, GunkDongTelemetryRsp *outTelem = nullptr) {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (!m_connected || !isTransportOpenLocked()) {
      closeLocked(false);
      return false;
    }
    if (!pollTelemetryLocked()) {
      closeLocked(false);
      return false;
    }
    if (outHello) *outHello = m_hello;
    if (outTelem) *outTelem = m_telem;
    return true;
  }

  // ---- CAN Bus, Raw CAN & Hardware ISO-TP Methods -------------------------
  bool configureCanBus(uint8_t bus, uint32_t bitrate, bool enable = true,
                       bool listenOnly = false, bool streamRaw = false) {
    std::lock_guard<std::mutex> lk(m_mtx);
    GunkBusCfgReq req = {};
    req.bus         = bus;
    req.enable      = enable ? 1U : 0U;
    req.listen_only = listenOnly ? 1U : 0U;
    req.stream_raw  = streamRaw ? 1U : 0U;
    req.bitrate     = bitrate;
    req.filter_id   = 0U;
    req.filter_mask = 0U;
    req.filter_ext  = 0U;
    GunkStatusRsp sr = {};
    uint16_t got = 0;
    return sendCmdWaitRspLocked(GD_CMD_BUS_CFG, &req, sizeof(req),
                                GD_RSP_STATUS, &sr, sizeof(sr), got, 450) &&
           (got >= sizeof(GunkStatusRsp)) && (sr.status == GD_STATUS_OK);
  }

  bool setSwcanMode(uint8_t mode, bool runHvwuPulse = false,
                    uint16_t pulseMs = 5U, uint16_t settleMs = 150U,
                    uint32_t wakeCanId = 0x100U) {
    std::lock_guard<std::mutex> lk(m_mtx);
    GunkSwcanModeReq req = {};
    req.mode           = mode;
    req.run_hvwu_pulse = runHvwuPulse ? 1U : 0U;
    req.pulse_ms       = pulseMs;
    req.settle_ms      = settleMs;
    req.wake_can_id    = wakeCanId;
    GunkStatusRsp sr = {};
    uint16_t got = 0;
    return sendCmdWaitRspLocked(GD_CMD_SWCAN_MODE, &req, sizeof(req),
                                GD_RSP_STATUS, &sr, sizeof(sr), got, 650) &&
           (got >= sizeof(GunkStatusRsp)) && (sr.status == GD_STATUS_OK);
  }

  bool exchangeCustomRpc(uint8_t cmd, const void *payload, uint16_t payloadLen,
                         uint8_t &outRspCmd, std::vector<uint8_t> &outRsp,
                         uint32_t timeoutMs = 1500U) {
    std::lock_guard<std::mutex> lk(m_mtx);
    outRsp.clear();
    std::vector<uint8_t> buf(4352U);
    uint16_t got = 0;
    if (!exchangeAnyLocked(cmd, payload, payloadLen, outRspCmd,
                           buf.data(), (uint16_t)buf.size(), got, timeoutMs)) {
      return false;
    }
    outRsp.assign(buf.begin(), buf.begin() + got);
    return true;
  }

  bool exchangeCustomRpc(uint8_t cmd, const void *payload, uint16_t payloadLen,
                         uint8_t expectRspCmd, void *rspOut, uint16_t rspCap,
                         uint16_t &outGot, uint32_t timeoutMs = 1500U) {
    uint8_t gotCmd = 0;
    std::vector<uint8_t> vec;
    outGot = 0;
    if (!exchangeCustomRpc(cmd, payload, payloadLen, gotCmd, vec, timeoutMs) || gotCmd != expectRspCmd) {
      return false;
    }
    outGot = (uint16_t)std::min<size_t>(rspCap, vec.size());
    if (rspOut && outGot > 0U) memcpy(rspOut, vec.data(), outGot);
    return true;
  }

  bool sendRawCan(uint8_t bus, uint32_t canId, const uint8_t *data, uint8_t dlc, bool ext29 = false) {
    const uint8_t clampedDlc = (dlc > 8U) ? 8U : dlc;
    if (bus == GD_BUS_IBUS_33K3 && !ext29 &&
        !gunkdong_is_safe_sdm_raw_can_tx((uint16_t)(canId & 0x7FFUL), data, clampedDlc)) {
      return false;
    }
    std::lock_guard<std::mutex> lk(m_mtx);
    GunkRawCanFrame f = {};
    f.bus    = bus;
    f.flags  = ext29 ? 0x01U : 0x00U;
    f.dlc    = (dlc > 8U) ? 8U : dlc;
    f.can_id = canId;
    if (data && f.dlc > 0U) {
      memcpy(f.data, data, f.dlc);
    }
    GunkStatusRsp sr = {};
    uint16_t got = 0;
    return sendCmdWaitRspLocked(GD_CMD_RAW_CAN_TX, &f, sizeof(f),
                                GD_RSP_STATUS, &sr, sizeof(sr), got, 300) &&
           (got >= sizeof(GunkStatusRsp)) && (sr.status == GD_STATUS_OK);
  }

  bool configureHwIsotp(uint8_t bus, uint32_t txId, uint32_t rxId,
                        bool enable = true, bool padEnable = true, uint8_t padByte = 0x00U,
                        bool tpEnable = false, uint16_t tpIntervalMs = 2000U) {
    std::lock_guard<std::mutex> lk(m_mtx);
    return configureHwIsotpLocked(bus, txId, rxId, enable, padEnable, padByte, tpEnable, tpIntervalMs);
  }

  void setIsotpTesterPresentDefault(bool tpEnable, uint16_t tpIntervalMs = 2000U) {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_isotpTpEnable     = tpEnable;
    m_isotpTpIntervalMs = tpIntervalMs;
  }

  // Hardware-timed C6 ISO-TP request/response using GD_CMD_ISOTP_CFG + GD_CMD_ISOTP_TX
  // (NEVER BLKX, ensuring gunkdong_isotp_pop_rx feeds every 0x76 directly into gunkdong_powerloss_on_isotp_rx!)
  bool transceiveHwIsotp(uint8_t bus, uint32_t txId, uint32_t rxId,
                         const uint8_t *txPdu, uint16_t txLen,
                         std::vector<uint8_t> &rxOut,
                         uint32_t timeoutMs = 1200U,
                         bool handleNrc78 = true,
                         uint8_t *outLastNrc = nullptr) {
    rxOut.clear();
    if (outLastNrc) *outLastNrc = 0U;
    if (!txPdu || txLen == 0U || txLen > GD_ISOTP_MAX_LEN) return false;
    if (!gunkdong_is_safe_sdm_isotp_tx((uint16_t)(txId & 0x7FFUL), txPdu, txLen)) return false;

    std::lock_guard<std::mutex> lk(m_mtx);
    if (!m_connected || !isTransportOpenLocked()) {
      return false;
    }

    if (!configureHwIsotpLocked(bus, txId, rxId, true, true, 0x00U, m_isotpTpEnable, m_isotpTpIntervalMs)) {
      return false;
    }

    {
      std::lock_guard<std::mutex> elk(m_isotpMtx);
      m_isotpDoneReady = false;
      memset(&m_isotpDoneRsp, 0, sizeof(m_isotpDoneRsp));
      m_isotpRxQueue.clear();
    }

    std::vector<uint8_t> pkt(sizeof(GunkIsotpPduHdr) + txLen);
    GunkIsotpPduHdr ph = {};
    ph.bus     = bus;
    ph.flags   = 0U;
    ph.can_id  = txId;
    ph.pdu_len = txLen;
    memcpy(pkt.data(), &ph, sizeof(ph));
    memcpy(pkt.data() + sizeof(ph), txPdu, txLen);

    GunkStatusRsp startRsp = {};
    uint16_t got = 0;
    if (!sendCmdWaitRspLocked(GD_CMD_ISOTP_TX, pkt.data(), (uint16_t)pkt.size(),
                              GD_RSP_STATUS, &startRsp, sizeof(startRsp), got, 600U) ||
        got < sizeof(GunkStatusRsp) || startRsp.status != GD_STATUS_OK) {
      return false;
    }

    // Wait for GD_EVT_ISOTP_DONE (0xE8) confirming multi-frame / single-frame CAN TX finished
    const uint32_t txDoneWaitMs = (txLen > 256U) ? 4500UL : 1500UL;
    {
      std::unique_lock<std::mutex> elk(m_isotpMtx);
      const bool doneArrived = m_isotpCv.wait_for(
          elk, std::chrono::milliseconds(txDoneWaitMs),
          [this]() { return m_isotpDoneReady || m_ioDropped.load() || m_stopReader.load(); });
      if (!doneArrived || m_ioDropped.load() || m_stopReader.load()) {
        return false;
      }
      const GunkStatusRsp doneSt = m_isotpDoneRsp;
      m_isotpDoneReady = false;
      if (doneSt.status != GD_STATUS_OK) {
        return false;
      }
    }

    // Wait for reassembled ECU response via GD_EVT_ISOTP_RX (0xE7), extending budget to 15,000 ms
    // whenever 0x7F <sid> 0x78 (ResponsePending) arrives (critical during SH7055 64 KB sector erase!)
    uint32_t waitBudgetMs = timeoutMs;
    const double tOverallStartMs = qpcNowMs();
    while ((qpcNowMs() - tOverallStartMs) < 60000.0) {
      IsotpRxEvent ev;
      {
        std::unique_lock<std::mutex> elk(m_isotpMtx);
        const bool rxArrived = m_isotpCv.wait_for(
            elk, std::chrono::milliseconds(waitBudgetMs),
            [this]() { return !m_isotpRxQueue.empty() || m_ioDropped.load() || m_stopReader.load(); });
        if (!rxArrived || m_ioDropped.load() || m_stopReader.load()) {
          return false;
        }
        ev = std::move(m_isotpRxQueue.front());
        m_isotpRxQueue.pop_front();
      }

      if (ev.bus != bus) {
        continue;
      }
      if (rxId != 0U && (ev.can_id & 0x7FFUL) != (rxId & 0x7FFUL)) {
        continue;
      }

      if (ev.pdu.size() >= 3U && ev.pdu[0] == 0x7FU && ev.pdu[1] == txPdu[0]) {
        const uint8_t nrc = ev.pdu[2];
        if (outLastNrc) *outLastNrc = nrc;
        if (nrc == 0x78U && handleNrc78) {
          waitBudgetMs = 15000UL;
          continue;
        }
      }

      rxOut = std::move(ev.pdu);
      return true;
    }
    return false;
  }

  // ---- K-Line Pin 7 & Saab Pin 8 (KW82 / KWP2000) Helpers -----------------
  bool configureKline(uint8_t obdPin, uint32_t baud = 10400U, uint16_t p4Us = 5000U, bool echoStrip = true) {
    std::lock_guard<std::mutex> lk(m_mtx);
    GunkKlineCfgReq cfg = {};
    cfg.obd_pin    = obdPin;
    cfg.echo_strip = echoStrip ? 1U : 0U;
    cfg.p4_us      = p4Us;
    cfg.baud       = baud;
    GunkStatusRsp sr = {};
    uint16_t got = 0;
    return sendCmdWaitRspLocked(GD_CMD_KLINE_CFG, &cfg, sizeof(cfg),
                                GD_RSP_STATUS, &sr, sizeof(sr), got, 500U) &&
           got >= sizeof(GunkStatusRsp) && sr.status == GD_STATUS_OK;
  }

  bool initKline(const GunkKlineInitReq &req, GunkKlineInitRsp &outRsp, uint32_t timeoutMs = 2800U) {
    std::lock_guard<std::mutex> lk(m_mtx);
    {
      std::lock_guard<std::mutex> klk(m_klineMtx);
      m_klineRxBytes.clear();
    }
    uint16_t got = 0;
    memset(&outRsp, 0, sizeof(outRsp));
    return sendCmdWaitRspLocked(GD_CMD_KLINE_INIT, &req, sizeof(req),
                                GD_RSP_KLINE_INIT, &outRsp, sizeof(outRsp), got, timeoutMs) &&
           got >= 5U && outRsp.status == GD_STATUS_OK;
  }

  bool transceiveKline(uint8_t obdPin, const uint8_t *txData, uint16_t txLen,
                       bool appendIsoChecksum, uint16_t rxWindowMs,
                       std::vector<uint8_t> &outRx) {
    outRx.clear();
    std::lock_guard<std::mutex> lk(m_mtx);
    {
      std::lock_guard<std::mutex> klk(m_klineMtx);
      m_klineRxBytes.clear();
    }
    std::vector<uint8_t> pkt(sizeof(GunkKlineDataHdr) + txLen);
    GunkKlineDataHdr kh = {};
    kh.obd_pin    = obdPin;
    kh.flags      = (uint8_t)((rxWindowMs > 0U ? 0x01U : 0x00U) | (appendIsoChecksum ? 0x02U : 0x00U));
    kh.timeout_ms = rxWindowMs;
    kh.data_len   = txLen;
    memcpy(pkt.data(), &kh, sizeof(kh));
    if (txData && txLen > 0U) {
      memcpy(pkt.data() + sizeof(kh), txData, txLen);
    }
    GunkStatusRsp sr = {};
    uint16_t got = 0;
    if (!sendCmdWaitRspLocked(GD_CMD_KLINE_TX, pkt.data(), (uint16_t)pkt.size(),
                              GD_RSP_STATUS, &sr, sizeof(sr), got, rxWindowMs + 600U) ||
        got < sizeof(GunkStatusRsp) || sr.status != GD_STATUS_OK) {
      return false;
    }
    if (rxWindowMs == 0U) return true;

    const double t0 = qpcNowMs();
    while ((qpcNowMs() - t0) < (double)(rxWindowMs + 120U)) {
      std::unique_lock<std::mutex> klk(m_klineMtx);
      if (!m_klineRxBytes.empty()) {
        // Allow brief inter-byte tail settle (18 ms)
        m_klineCv.wait_for(klk, std::chrono::milliseconds(18));
        outRx.assign(m_klineRxBytes.begin(), m_klineRxBytes.end());
        m_klineRxBytes.clear();
        return true;
      }
      if (!m_klineCv.wait_for(klk, std::chrono::milliseconds(40),
                              [this]() { return !m_klineRxBytes.empty() || m_ioDropped.load() || m_stopReader.load(); })) {
        continue;
      }
      if (m_ioDropped.load() || m_stopReader.load()) break;
    }
    return !outRx.empty();
  }

  // ---- Black-Box Power-Loss Engine & Diag Lock RPCs -----------------------
  bool armPowerlossJob(const GdJobCheckpoint &cp) {
    std::lock_guard<std::mutex> lk(m_mtx);
    GunkStatusRsp sr = {};
    uint16_t got = 0;
    const bool ok = sendCmdWaitRspLocked(GD_CMD_JOB_ARM, &cp, sizeof(cp),
                                         GD_RSP_STATUS, &sr, sizeof(sr), got, 450U) &&
                    (got >= sizeof(GunkStatusRsp)) && (sr.status == GD_STATUS_OK);
    if (ok) {
      m_dongleJobActive = true;
      memset(&m_lastJobState, 0, sizeof(m_lastJobState));
      m_lastJobState.job_armed  = 1U;
      m_lastJobState.checkpoint = cp;
    }
    return ok;
  }

  bool tagPowerlossProgress(const GdJobProgressTag &tag) {
    std::lock_guard<std::mutex> lk(m_mtx);
    GunkStatusRsp sr = {};
    uint16_t got = 0;
    return sendCmdWaitRspLocked(GD_CMD_JOB_PROGRESS, &tag, sizeof(tag),
                                GD_RSP_STATUS, &sr, sizeof(sr), got, 350U) &&
           (got >= sizeof(GunkStatusRsp)) && (sr.status == GD_STATUS_OK);
  }

  bool queryPowerlossState(GdJobRecoveryState &outState) {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (!queryPowerlossStateLocked(outState)) {
      return false;
    }
    m_lastJobState    = outState;
    m_dongleJobActive = (outState.job_armed != 0U) || (outState.recovery_pending != 0U);
    return true;
  }

  bool resumePowerlossJob(GdJobRecoveryState *outState = nullptr) {
    std::lock_guard<std::mutex> lk(m_mtx);
    GdJobRecoveryState st = {};
    uint16_t got = 0;
    if (!sendCmdWaitRspLocked(GD_CMD_JOB_RESUME, nullptr, 0U,
                              GD_RSP_JOB_STATE, &st, sizeof(st), got, 450U) ||
        got < sizeof(GdJobRecoveryState)) {
      return false;
    }
    m_lastJobState    = st;
    m_dongleJobActive = (st.job_armed != 0U) || (st.recovery_pending != 0U);
    if (outState) *outState = st;
    return true;
  }

  bool disarmPowerlossJob() {
    std::lock_guard<std::mutex> lk(m_mtx);
    GunkStatusRsp sr = {};
    uint16_t got = 0;
    const bool ok = sendCmdWaitRspLocked(GD_CMD_JOB_DISARM, nullptr, 0U,
                                         GD_RSP_STATUS, &sr, sizeof(sr), got, 450U) &&
                    (got >= sizeof(GunkStatusRsp)) && (sr.status == GD_STATUS_OK);
    if (ok) {
      m_dongleJobActive = false;
      memset(&m_lastJobState, 0, sizeof(m_lastJobState));
    }
    return ok;
  }

  bool setDiagLock(bool diagLock, bool flashSafe) {
    std::lock_guard<std::mutex> lk(m_mtx);
    GdDiagLockReq req = {};
    req.diag_lock  = diagLock ? 1U : 0U;
    req.flash_safe = flashSafe ? 1U : 0U;
    GunkStatusRsp sr = {};
    uint16_t got = 0;
    return sendCmdWaitRspLocked(GD_CMD_SET_DIAG_LOCK, &req, sizeof(req),
                                GD_RSP_STATUS, &sr, sizeof(sr), got, 350U) &&
           (got >= sizeof(GunkStatusRsp)) && (sr.status == GD_STATUS_OK);
  }

  void setExclusiveWriteBusy(bool busy) {
    m_exclusiveWriteBusy.store(busy, std::memory_order_relaxed);
  }

  bool isExclusiveWriteBusy() const {
    return m_exclusiveWriteBusy.load(std::memory_order_relaxed);
  }

  bool hasActiveCarProfile() const {
    std::lock_guard<std::mutex> plk(m_profileMtx);
    return m_carProfileReadThisSession && m_fastCarManifest.ok;
  }

  gunk_vtis::FastCarManifestResult getActiveCarManifest() const {
    std::lock_guard<std::mutex> plk(m_profileMtx);
    return m_fastCarManifest;
  }

  void clearActiveCarProfile() {
    std::lock_guard<std::mutex> plk(m_profileMtx);
    m_carProfileReadThisSession = false;
    m_fastCarManifest = gunk_vtis::FastCarManifestResult{};
    m_gpackReadiness  = gunk_gpack::GpackCarReadinessReport{};
  }

  gunk_vtis::LiveVehicleGateState buildLiveGateState() {
    gunk_vtis::LiveVehicleGateState st{};
    st.link_active = isConnected();
    if (!st.link_active) {
      clearActiveCarProfile();
      return st;
    }
    GunkHelloInfoRsp hi{};
    GunkDongTelemetryRsp tl{};
    if (!pollTelemetry(&hi, &tl)) {
      st.link_active = false;
      clearActiveCarProfile();
      return st;
    }
    if (tl.vbat_mv < 6000U) {
      clearActiveCarProfile();
    }
    st.live_vbat_mv     = tl.vbat_mv;
    st.live_rpm         = tl.rpm;
    st.live_speed_kph10 = tl.speed_kph10;
    {
      std::lock_guard<std::mutex> plk(m_profileMtx);
      st.car_profile_loaded = m_carProfileReadThisSession && m_fastCarManifest.ok;
      st.ign_on_hint        = (m_fastCarManifest.scan.ign_on != 0U) || (tl.vbat_mv >= 10500U);
      memcpy(st.profile_vin, m_fastCarManifest.scan.vin, sizeof(st.profile_vin));
    }
    return st;
  }

  bool getClusterHudConfig(GdClusterHudCfg &outCfg) {
    memset(&outCfg, 0, sizeof(outCfg));
    uint16_t got = 0U;
    return exchangeCustomRpc(GD_CMD_CLUSTER_HUD_GET, nullptr, 0U,
                             GD_RSP_CLUSTER_HUD_CFG, &outCfg, sizeof(outCfg), got, 600U) &&
           got >= sizeof(GdClusterHudCfg);
  }

  bool setClusterHudConfig(const GdClusterHudCfg &inCfg, GdClusterHudCfg *outAck = nullptr) {
    GdClusterHudCfg ack{};
    uint16_t got = 0U;
    const bool ok = exchangeCustomRpc(GD_CMD_CLUSTER_HUD_CFG, &inCfg, sizeof(inCfg),
                                      GD_RSP_CLUSTER_HUD_CFG, &ack, sizeof(ack), got, 750U) &&
                    got >= sizeof(GdClusterHudCfg);
    if (ok && outAck) *outAck = ack;
    return ok;
  }

  // Two-Stage <250ms READ CAR + On-CIM DID 0xF8 Gunk Registry Detector & Auto-Heal
  bool runFastReadCarAndManifest(bool autoSyncRegistryF8,
                                 const gunk_vtis::SeedKeySolverFn &keySolver,
                                 gunk_vtis::FastCarManifestResult &outManifest,
                                 std::wstring &outSummary) {
    outManifest = gunk_vtis::FastCarManifestResult{};
    if (!isConnected()) {
      clearActiveCarProfile();
      outSummary = L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON";
      return false;
    }
    GunkHelloInfoRsp hi{};
    GunkDongTelemetryRsp tl{};
    if (!pollTelemetry(&hi, &tl) || tl.vbat_mv < 10500U) {
      clearActiveCarProfile();
      outSummary = L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON";
      return false;
    }

    outManifest = gunk_vtis::gunkFastReadCarAndManifest(
        [this](uint8_t cmd, const void *pl, uint16_t plen, uint8_t &rspCmd, std::vector<uint8_t> &rsp, uint32_t tms) {
          return exchangeCustomRpc(cmd, pl, plen, rspCmd, rsp, tms);
        },
        [this](uint8_t bus, uint16_t txId, uint16_t rxId, const uint8_t *tx, uint16_t txLen,
               std::vector<uint8_t> &rxOut, uint8_t *outNrc, uint32_t tms) {
          if (bus == GD_BUS_PBUS_500K) {
            (void)configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, false);
          } else {
            (void)setSwcanMode(3U, true);
            (void)configureCanBus(GD_BUS_IBUS_33K3, 33333UL, true, false, false);
          }
          return transceiveHwIsotp(bus, txId, rxId, tx, txLen, rxOut, tms, true, outNrc);
        },
        keySolver,
        [](uint32_t ms) { Sleep(ms); },
        tl.vbat_mv,
        true,
        autoSyncRegistryF8);

    if (!outManifest.ok) {
      clearActiveCarProfile();
      outSummary = outManifest.summary.empty()
                       ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON"
                       : gunk_vtis::utf8ToWideStr(outManifest.summary);
      return false;
    }
    {
      std::lock_guard<std::mutex> plk(m_profileMtx);
      m_fastCarManifest           = outManifest;
      m_carProfileReadThisSession = true;
    }
    outSummary = gunk_vtis::utf8ToWideStr(outManifest.summary);

    // Evaluate onboard/local sps_cache\gunk_my03_11.gpack immediately on READ CAR!
    {
      gunk_gpack::GpackReader gp;
      const std::wstring gpPathW = gunk_vtis::getWindowsGunkSuiteSpsCacheDir(false) + L"\\gunk_my03_11.gpack";
      if (gp.openStdioFile(gunk_vtis::wideToUtf8Str(gpPathW).c_str(), false, nullptr)) {
        const auto rep = gunk_gpack::evaluateCarAgainstGpack(gp, outManifest.scan);
        {
          std::lock_guard<std::mutex> plk(m_profileMtx);
          m_gpackReadiness = rep;
        }
        if (rep.stock_updates_ready_cnt > 0U || rep.gunk_upgrades_ready_cnt > 0U) {
          outSummary += L" | " + gunk_vtis::utf8ToWideStr(rep.headline);
        }
      }
    }
    return true;
  }

  gunk_gpack::GpackCarReadinessReport getLastGpackReadiness() const {
    std::lock_guard<std::mutex> plk(m_profileMtx);
    return m_gpackReadiness;
  }

  // Updates cached manifest & writes updated DID 0xF8 back to Gunked 03_CIM Data Flash (0x00F000..0x00FFFF)
  bool syncPostWriteRegistryF8(uint16_t maskBitsToSet,
                               uint16_t maskBitsToClear,
                               int modIdx0To9,
                               uint8_t revAndOptsByte,
                               const gunk_vtis::SeedKeySolverFn &keySolver) {
    GunkCarRegistry regToSync{};
    bool cimIsGunked = false;
    {
      std::lock_guard<std::mutex> plk(m_profileMtx);
      if (!m_carProfileReadThisSession || !m_fastCarManifest.ok) return false;
      m_fastCarManifest.scan.live_gunked_mask16 =
          static_cast<uint16_t>((m_fastCarManifest.scan.live_gunked_mask16 | maskBitsToSet) & ~maskBitsToClear);
      m_fastCarManifest.resolved_reg.gunkedMask16 = m_fastCarManifest.scan.live_gunked_mask16;
      if (modIdx0To9 >= 0 && modIdx0To9 < 10) {
        m_fastCarManifest.scan.mods[modIdx0To9].rev_and_opts      = revAndOptsByte;
        m_fastCarManifest.resolved_reg.moduleRevAndOpts[modIdx0To9] = revAndOptsByte;
        if ((m_fastCarManifest.scan.live_gunked_mask16 & (1U << modIdx0To9)) != 0U) {
          m_fastCarManifest.scan.mods[modIdx0To9].flags |= GD_FMOD_FLG_GUNKED;
        } else {
          m_fastCarManifest.scan.mods[modIdx0To9].flags &= static_cast<uint8_t>(~GD_FMOD_FLG_GUNKED);
        }
      }
      finalizeGunkCarRegistry(m_fastCarManifest.resolved_reg, m_fastCarManifest.scan.vin);
      memcpy(m_fastCarManifest.scan.cim_reg_f8, &m_fastCarManifest.resolved_reg, sizeof(GunkCarRegistry));
      m_fastCarManifest.scan.f8_valid = 1U;
      cimIsGunked = (m_fastCarManifest.scan.live_gunked_mask16 & kGunkRegBitCim) != 0U;
      regToSync   = m_fastCarManifest.resolved_reg;
    }
    if (!cimIsGunked || !keySolver) return true;
    (void)configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, false);
    std::string syncErr;
    return gunk_vtis::syncCimGunkRegistryF8OverCan(
        [this](uint8_t bus, uint16_t txId, uint16_t rxId, const uint8_t *tx, uint16_t txLen,
               std::vector<uint8_t> &rxOut, uint8_t *outNrc, uint32_t tms) {
          return transceiveHwIsotp(bus, txId, rxId, tx, txLen, rxOut, tms, true, outNrc);
        },
        keySolver,
        [](uint32_t ms) { Sleep(ms); },
        regToSync,
        &syncErr);
  }

  // Centralized Strict Live-Vehicle Connection Gate (enforced at Step 0 AND pre-commit across ALL wizards & writes)
  bool requireLiveVehicleReady(uint8_t targetBus,
                               uint16_t targetEcuTxId,
                               uint16_t targetEcuRxId,
                               bool requireIgnOn,
                               bool isFlashWrite,
                               std::wstring &outErr) {
    const auto st = buildLiveGateState();
    gunk_vtis::LiveVehicleGateReq req{};
    req.target_bus       = targetBus;
    req.target_tx_id     = targetEcuTxId;
    req.target_rx_id     = targetEcuRxId;
    req.require_ign_on   = requireIgnOn;
    req.require_car_read = true;
    req.is_flash_op      = isFlashWrite;

    if (st.link_active && st.live_vbat_mv >= 10500U && targetEcuTxId != 0U) {
      if (targetBus == GD_BUS_PBUS_500K) {
        (void)configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, false);
      } else if (targetBus == GD_BUS_IBUS_33K3) {
        (void)setSwcanMode(3U, true);
        (void)configureCanBus(GD_BUS_IBUS_33K3, 33333UL, true, false, false);
      }
    }

    const auto res = gunk_vtis::evaluateLiveVehicleReady(
        req,
        st,
        [this](uint8_t bus, uint16_t txId, uint16_t rxId, const uint8_t *tx, uint16_t txLen,
               std::vector<uint8_t> &rxOut, uint8_t *outNrc, uint32_t tms) {
          return transceiveHwIsotp(bus, txId, rxId, tx, txLen, rxOut, tms, true, outNrc);
        });
    if (!res.ok) {
      outErr = res.ui_message.empty()
                   ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON"
                   : gunk_vtis::utf8ToWideStr(res.ui_message);
      return false;
    }
    return true;
  }

  bool isBleLinkMode() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_usingBle || (m_telem.active_mode == GD_PROTO_COBS_BLE);
  }

  uint64_t connectedBleAddress() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_usingBle ? m_bleAddr : 0ULL;
  }

  int16_t liveBleRssiDbm() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (!m_usingBle) return 0;
    if (m_telem.ble_rssi < 0 && m_telem.ble_rssi > -115) return m_telem.ble_rssi;
    return m_bleClient.lastRssiDbm();
  }

  int liveBleSignalBars() const {
    const int16_t r = liveBleRssiDbm();
    return (r == 0) ? 0 : winrt_ble::rssiToSignalBars0To4(r);
  }

  uint16_t negotiatedBleMaxPdu() const {
    return m_bleClient.negotiatedMaxPduSize();
  }

  bool queryBlkxStageHello(GdBlkxHelloRsp &outRsp) {
    memset(&outRsp, 0, sizeof(outRsp));
    const bool ble = isBleLinkMode();
    const uint16_t pdu = ble ? std::max<uint16_t>(23U, m_bleClient.negotiatedMaxPduSize()) : 0U;
    GdBlkxHelloReq req{};
    req.host_ver = GD_BLKX_VERSION;
    req.link     = ble ? 1U : 0U;
    req.link_mtu = pdu;
    req.phy_2m   = ble ? 1U : 0U;
    uint16_t got = 0U;
    return exchangeCustomRpc(GD_CMD_BLKX_HELLO, &req, sizeof(req),
                             GD_RSP_BLKX_HELLO, &outRsp, sizeof(outRsp), got, 1400U) &&
           got >= sizeof(GdBlkxHelloRsp) &&
           (outRsp.features & GD_BLKX_FEAT_STAGE_FLASH) != 0U &&
           outRsp.stage_max_bytes >= GD_BLKX_MIN_CAPABLE_STAGE_BYTES;
  }

  bool executeDongleDualOtaUpdate(const uint8_t *fwBytes,
                                  uint32_t fwLen,
                                  uint8_t commitFlags,
                                  const gunk_vtis::SpsProgressFn &progressFn,
                                  gunk_vtis::HostFwOtaStats &outStats) {
    const bool ble = isBleLinkMode();
    const uint16_t bleMtu = ble ? std::max<uint16_t>(23U, m_bleClient.negotiatedMaxPduSize()) : 0U;
    return gunk_vtis::runHostDongleFwOtaCobs(
        [this](uint8_t cmd, const void *pl, uint16_t plen, uint8_t &rspCmd, std::vector<uint8_t> &rsp, uint32_t tms) {
          return exchangeCustomRpc(cmd, pl, plen, rspCmd, rsp, tms);
        },
        nullptr,
        ble,
        bleMtu,
        fwBytes,
        fwLen,
        commitFlags,
        progressFn,
        outStats);
  }

  bool supportsBlkxStageV2() {
    GdBlkxHelloRsp rsp{};
    return queryBlkxStageHello(rsp);
  }

  bool executeBlkxStageJobV2(uint8_t jobKind,
                             const uint8_t *gdj2Img,
                             uint32_t gdj2Len,
                             bool benchOverride,
                             uint16_t minVbatMv,
                             const gunk_vtis::SeedKeySolverFn &keySolver,
                             const gunk_vtis::SpsProgressFn &progressFn,
                             std::string &outErr) {
    outErr.clear();
    if (!gdj2Img || gdj2Len < sizeof(GdBlkxJobImgHdrV2)) {
      outErr = "Invalid GDJ2 staging image.";
      return false;
    }
    const bool ble = isBleLinkMode();
    std::mutex seedMtx;
    std::deque<GdBlkxJobSeedEvt> seedQ;
    AsyncEventCallback prevHook;
    {
      std::lock_guard<std::mutex> hlk(m_hookMtx);
      prevHook = m_asyncEvtHook;
      m_asyncEvtHook = [&](uint8_t cmd, uint8_t seq, const uint8_t *pay, uint16_t len) {
        if (cmd == GD_EVT_BLKX_JOB_SEED && pay && len >= sizeof(GdBlkxJobSeedEvt)) {
          GdBlkxJobSeedEvt ev{};
          memcpy(&ev, pay, sizeof(ev));
          std::lock_guard<std::mutex> slk(seedMtx);
          seedQ.push_back(ev);
        }
        if (prevHook) prevHook(cmd, seq, pay, len);
      };
    }

    gunk_vtis::HostStageRunStats stats{};
    const bool ok = gunk_vtis::runHostBlkxStageJobV2(
        [this](uint8_t cmd, const void *pl, uint16_t plen, uint8_t &rspCmd, std::vector<uint8_t> &rsp, uint32_t tms) {
          return exchangeCustomRpc(cmd, pl, plen, rspCmd, rsp, tms);
        },
        [&](GdBlkxJobSeedEvt &ev) {
          std::lock_guard<std::mutex> slk(seedMtx);
          if (seedQ.empty()) return false;
          ev = seedQ.front();
          seedQ.pop_front();
          return true;
        },
        ble, jobKind, gdj2Img, gdj2Len, benchOverride, minVbatMv,
        keySolver,
        [](uint32_t ms) { Sleep(ms); },
        progressFn,
        stats);

    {
      std::lock_guard<std::mutex> hlk(m_hookMtx);
      m_asyncEvtHook = prevHook;
    }
    if (!ok) {
      outErr = stats.error.empty() ? "Dongle staged update failed." : stats.error;
    }
    return ok;
  }

  bool stageVerifyAndAbortV2(uint8_t jobKind,
                             const uint8_t *gdj2Img,
                             uint32_t gdj2Len,
                             uint32_t &outElapsedMs,
                             std::string &outErr) {
    outElapsedMs = 0U;
    outErr.clear();
    if (!gdj2Img || gdj2Len < sizeof(GdBlkxJobImgHdrV2) || gdj2Len > GD_BLKX_STAGE_MAX_BYTES) {
      outErr = "Invalid GDJ2 staging buffer size.";
      return false;
    }
    GdBlkxHelloRsp hRsp{};
    if (!queryBlkxStageHello(hRsp)) {
      outErr = "Connected GunkDong lacks 4 MB blkx_stage support.";
      return false;
    }
    const double t0 = qpcNowMs();
    static uint8_t s_stageSeqId = 0x60U;
    const uint8_t jobId = ++s_stageSeqId ? s_stageSeqId : ++s_stageSeqId;

    GdBlkxJobBeginV2Req jb{};
    jb.job_id         = jobId;
    jb.kind           = jobKind;
    jb.flags          = GD_BLKX_JBF_BENCH_OVERRIDE;
    jb.rsv            = 0U;
    jb.total_len      = gdj2Len;
    jb.crc32          = gunk_vtis::crc32Ieee(gdj2Img, gdj2Len);
    gunk_vtis::sha256Compute(gdj2Img, gdj2Len, jb.sha256);
    jb.key_timeout_ms = 6000U;
    jb.min_vbat_mv    = 10700U;

    GdBlkxJobRsp jRsp{};
    uint16_t got = 0U;
    if (!exchangeCustomRpc(GD_CMD_BLKX_JOB_BEGIN, &jb, sizeof(jb),
                           GD_RSP_BLKX_JOB, &jRsp, sizeof(jRsp), got, 5000U) ||
        got < sizeof(GdBlkxJobRsp) || jRsp.status != GD_BLKX_OK) {
      outErr = "GD_CMD_BLKX_JOB_BEGIN failed.";
      return false;
    }

    const uint32_t chunkMax = isBleLinkMode() ? 480UL : 1024UL;
    uint32_t off = 0U;
    uint16_t chunkSeq = 0U;
    std::vector<uint8_t> pkt;
    while (off < gdj2Len) {
      const uint16_t take = (uint16_t)std::min<uint32_t>(chunkMax, gdj2Len - off);
      GdBlkxJobDataV2Hdr dh{};
      dh.job_id = jobId;
      dh.flags  = GD_BLKX_JDF_ACK_NOW;
      dh.len    = take;
      dh.offset = off;
      dh.crc16  = gunk_vtis::crc16CcittFalse(gdj2Img + off, take);
      dh.seq16  = ++chunkSeq;
      pkt.resize(sizeof(dh) + take);
      memcpy(pkt.data(), &dh, sizeof(dh));
      memcpy(pkt.data() + sizeof(dh), gdj2Img + off, take);
      if (!exchangeCustomRpc(GD_CMD_BLKX_JOB_DATA, pkt.data(), (uint16_t)pkt.size(),
                             GD_RSP_BLKX_JOB, &jRsp, sizeof(jRsp), got, 2500U) ||
          got < sizeof(GdBlkxJobRsp) || jRsp.status != GD_BLKX_OK) {
        GdBlkxJobCtlReq ab{jobId, 0U};
        (void)exchangeCustomRpc(GD_CMD_BLKX_JOB_ABORT, &ab, sizeof(ab), GD_RSP_BLKX_JOB, &jRsp, sizeof(jRsp), got, 600U);
        outErr = "GD_CMD_BLKX_JOB_DATA failed at offset " + std::to_string(off);
        return false;
      }
      off += take;
    }

    GdBlkxJobCtlReq ctl{jobId, 0U};
    const bool commitOk = exchangeCustomRpc(GD_CMD_BLKX_JOB_COMMIT, &ctl, sizeof(ctl),
                                            GD_RSP_BLKX_JOB, &jRsp, sizeof(jRsp), got, 5000U) &&
                          got >= sizeof(GdBlkxJobRsp) &&
                          jRsp.status == GD_BLKX_OK &&
                          jRsp.state == GD_BLKX_JS_VERIFIED;
    outElapsedMs = (uint32_t)std::max(1.0, qpcNowMs() - t0);

    GdBlkxJobRsp abRsp{};
    uint16_t abGot = 0U;
    (void)exchangeCustomRpc(GD_CMD_BLKX_JOB_ABORT, &ctl, sizeof(ctl),
                            GD_RSP_BLKX_JOB, &abRsp, sizeof(abRsp), abGot, 1000U);
    if (!commitOk) {
      outErr = "On-chip CRC-32 / SHA-256 commit verification failed (status=" + std::to_string(jRsp.status) + ").";
      return false;
    }
    return true;
  }

  bool readLedConfig(GdLedConfig &outCfg) {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (!readLedLocked(outCfg)) return false;
    m_led = outCfg;
    return true;
  }

  bool saveLedConfig(const GdLedConfig &cfg, GdLedConfig &outAck) {
    std::lock_guard<std::mutex> lk(m_mtx);
    makeFactoryLedDefaults(outAck);
    outAck.txrx_rgb = cfg.txrx_rgb;
    uint16_t got = 0;
    if (!sendCmdWaitRspLocked(GD_CMD_LED_SET_CFG, &cfg, sizeof(cfg),
                              GD_RSP_LED_CFG, &outAck, sizeof(outAck), got, 450) ||
        got < GD_LED_CFG_LEGACY_SIZE) {
      return false;
    }
    if (got < sizeof(GdLedConfig)) {
      outAck.txrx_rgb = cfg.txrx_rgb;
    }
    m_led = outAck;
    return true;
  }

  bool resetLedDefaults(GdLedConfig &outAck) {
    std::lock_guard<std::mutex> lk(m_mtx);
    makeFactoryLedDefaults(outAck);
    uint16_t got = 0;
    if (!sendCmdWaitRspLocked(GD_CMD_LED_SET_CFG, nullptr, 0,
                              GD_RSP_LED_CFG, &outAck, sizeof(outAck), got, 450) ||
        got < GD_LED_CFG_LEGACY_SIZE) {
      return false;
    }
    if (got < sizeof(GdLedConfig)) {
      outAck.txrx_rgb = 0x00C8FFUL;
    }
    m_led = outAck;
    return true;
  }

  bool previewLedRgb(uint32_t rgb24, uint16_t holdMs = 1600) {
    std::lock_guard<std::mutex> lk(m_mtx);
    GdLedPreviewReq req = {};
    req.rgb24   = rgb24 & 0x80FFFFFFUL; // bit 31 = 32ms/48ms TX/RX strobe preview
    req.hold_ms = holdMs;
    GunkStatusRsp st = {};
    uint16_t got = 0;
    return sendCmdWaitRspLocked(GD_CMD_PREVIEW_LED_RGB, &req, sizeof(req),
                                GD_RSP_STATUS, &st, sizeof(st), got, 250) &&
           (got >= sizeof(GunkStatusRsp)) && (st.status == GD_STATUS_OK);
  }

  bool readBleConfig(GdBleConfig &outCfg) {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (!readBleLocked(outCfg)) return false;
    m_ble = outCfg;
    return true;
  }

  bool saveBleConfig(const GdBleConfig &cfg, GdBleConfig &outAck) {
    std::lock_guard<std::mutex> lk(m_mtx);
    uint16_t got = 0;
    if (!sendCmdWaitRspLocked(GD_CMD_BLE_SET_CFG, &cfg, sizeof(cfg),
                              GD_RSP_BLE_CFG, &outAck, sizeof(outAck), got, 500) ||
        got < sizeof(GdBleConfig)) {
      return false;
    }
    m_ble = outAck;
    return true;
  }

  bool unpairAllPhones(GdBleConfig &outAck) {
    std::lock_guard<std::mutex> lk(m_mtx);
    GdBleConfig req = m_ble;
    req.clear_bonds = 2U;
    uint16_t got = 0;
    if (!sendCmdWaitRspLocked(GD_CMD_BLE_SET_CFG, &req, sizeof(req),
                              GD_RSP_BLE_CFG, &outAck, sizeof(outAck), got, 600) ||
        got < sizeof(GdBleConfig)) {
      return false;
    }
    m_ble = outAck;
    return true;
  }

  bool readAutoConfig(GdAutonomousConfig &outCfg) {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (!readAutoLocked(outCfg)) return false;
    m_auto = outCfg;
    return true;
  }

  bool readVbatCal(GdVbatCalConfig &outCal) {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (!readVbatCalLocked(outCal)) return false;
    m_vbatCal = outCal;
    return true;
  }

  bool saveVbatCal(uint32_t ratioMilli, uint16_t diodeOffsetMv, GdVbatCalConfig &outAck) {
    std::lock_guard<std::mutex> lk(m_mtx);
    uint8_t req[6] = {};
    memcpy(&req[0], &ratioMilli, sizeof(uint32_t));
    memcpy(&req[4], &diodeOffsetMv, sizeof(uint16_t));
    uint16_t got = 0;
    if (!sendCmdWaitRspLocked(GD_CMD_VBAT_SET_CAL, req, sizeof(req),
                              GD_RSP_VBAT_CAL, &outAck, sizeof(outAck), got, 450) ||
        got < sizeof(GdVbatCalConfig)) {
      return false;
    }
    m_vbatCal = outAck;
    return true;
  }

  bool resetVbatCalDefault(GdVbatCalConfig &outAck) {
    return saveVbatCal(15667UL, 0U, outAck);
  }

  bool saveAutoConfig(const GdAutonomousConfig &cfg, GdAutonomousConfig &outAck, uint8_t *outStatus = nullptr) {
    std::lock_guard<std::mutex> lk(m_mtx);
    uint8_t rspCmd = 0;
    uint8_t rspBuf[256] = {};
    uint16_t got = 0;
    if (!exchangeAnyLocked(GD_CMD_AUTO_SET_CFG, &cfg, sizeof(cfg), rspCmd, rspBuf, sizeof(rspBuf), got, 500)) {
      if (outStatus) *outStatus = GD_STATUS_ERR_TIMEOUT;
      return false;
    }
    if (rspCmd == GD_RSP_AUTO_CFG && got >= GD_AUTO_CFG_LEGACY_SIZE) {
      makeFactoryAutoDefaults(outAck);
      outAck.win_mask        = cfg.win_mask;
      outAck.win_open_mode   = cfg.win_open_mode;
      outAck.win_parked_only = cfg.win_parked_only;
      memcpy(&outAck, rspBuf, std::min<size_t>(got, sizeof(outAck)));
      m_auto = outAck;
      if (outStatus) *outStatus = GD_STATUS_OK;
      return true;
    }
    if (rspCmd == GD_RSP_STATUS && got >= sizeof(GunkStatusRsp)) {
      GunkStatusRsp st = {};
      memcpy(&st, rspBuf, sizeof(st));
      if (outStatus) *outStatus = st.status;
    }
    return false;
  }

  CableTestResult runCableTest200(std::function<void(uint32_t, uint32_t)> onProgress = nullptr) {
    std::lock_guard<std::mutex> lk(m_mtx);
    CableTestResult res;
    res.ran          = true;
    res.frames_total = 200;

    if (!m_connected || m_hSerial == INVALID_HANDLE_VALUE || m_ioDropped.load()) {
      res.verdict = L"FAIL \u2014 CHARGE-ONLY CABLE, LOOSE CONNECTOR, OR CORRUPT FRAMES";
      res.detail  = L"No USB-C data connection detected. Connect Gunk Dongle on a data-capable USB-C cable first.";
      return res;
    }

    // Reset stream benchmark counters on C6 (seq16 = 0)
    {
      GdCableStreamReq rst = {};
      rst.seq16     = 0U;
      rst.chunk_len = 0U;
      rst.echo_back = 0U;
      GdCableStreamRsp rstRsp = {};
      uint16_t got = 0;
      if (!sendCmdWaitRspLocked(GD_CMD_CABLE_BENCH_STREAM, &rst, sizeof(rst),
                                GD_RSP_CABLE_BENCH_STREAM, &rstRsp, sizeof(rstRsp), got, 350) ||
          got < sizeof(GdCableStreamRsp)) {
        res.verdict = L"FAIL \u2014 CHARGE-ONLY CABLE, LOOSE CONNECTOR, OR CORRUPT FRAMES";
        res.detail  = L"Failed to initialize C6 USB-C cable benchmark stream.";
        return res;
      }
    }

    double minMs = 1e9;
    double maxMs = 0.0;
    double sumMs = 0.0;
    uint64_t totalWireBytes = 0;
    uint16_t streamSeq = 1U;

    const double tStartMs = qpcNowMs();

    for (uint32_t idx = 0; idx < 200U; ++idx) {
      bool frameOk = false;
      const double f0 = qpcNowMs();

      if (idx < 40U) {
        GdCablePingPayload ping = {};
        ping.seq32      = idx + 1U;
        ping.host_tx_us = (uint32_t)(f0 * 1000.0);
        for (uint8_t k = 0; k < sizeof(ping.pad); ++k) {
          ping.pad[k] = (uint8_t)((idx * 17U + k * 31U) ^ 0x5AU);
        }

        GdCablePingPayload pong = {};
        uint16_t got = 0;
        if (sendCmdWaitRspLocked(GD_CMD_CABLE_BENCH_PING, &ping, sizeof(ping),
                                 GD_RSP_CABLE_BENCH_PING, &pong, sizeof(pong), got, 300) &&
            got >= sizeof(GdCablePingPayload) &&
            pong.seq32 == ping.seq32 &&
            memcmp(pong.pad, ping.pad, sizeof(ping.pad)) == 0) {
          frameOk = true;
          totalWireBytes += (sizeof(GunkCobsHdr) + sizeof(GdCablePingPayload) + 4U) * 2ULL;
        } else {
          res.retries++;
          if (sendCmdWaitRspLocked(GD_CMD_CABLE_BENCH_PING, &ping, sizeof(ping),
                                   GD_RSP_CABLE_BENCH_PING, &pong, sizeof(pong), got, 350) &&
              got >= sizeof(GdCablePingPayload) && pong.seq32 == ping.seq32) {
            frameOk = true;
            totalWireBytes += (sizeof(GunkCobsHdr) + sizeof(GdCablePingPayload) + 4U) * 2ULL;
          } else {
            res.crc_errors++;
          }
        }
      } else {
        uint16_t chunkLen = 64U;
        if (idx >= 160U)      chunkLen = 1024U;
        else if (idx >= 120U) chunkLen = 512U;
        else if (idx >= 80U)  chunkLen = 256U;

        uint8_t reqWire[sizeof(GdCableStreamReq) + 1024U] = {};
        uint8_t rspWire[sizeof(GdCableStreamRsp) + 1024U] = {};
        uint8_t expEcho[1024U] = {};

        GdCableStreamReq req = {};
        req.seq16     = streamSeq++;
        req.chunk_len = chunkLen;
        req.prng_seed = 0x9E3779B9UL ^ ((uint32_t)req.seq16 * 0x85EBCA6BUL);
        req.echo_back = 1U;

        uint8_t *txChunk = &reqWire[sizeof(GdCableStreamReq)];
        fillPrngBytes(txChunk, chunkLen, req.prng_seed);
        req.expected_crc32 = gunkdong_crc32_ieee(txChunk, chunkLen);
        memcpy(reqWire, &req, sizeof(req));

        uint16_t got = 0;
        const uint16_t txLen = (uint16_t)(sizeof(GdCableStreamReq) + chunkLen);
        if (sendCmdWaitRspLocked(GD_CMD_CABLE_BENCH_STREAM, reqWire, txLen,
                                 GD_RSP_CABLE_BENCH_STREAM, rspWire, sizeof(rspWire), got, 400) &&
            got >= sizeof(GdCableStreamRsp)) {
          GdCableStreamRsp sr = {};
          memcpy(&sr, rspWire, sizeof(sr));
          fillPrngBytes(expEcho, chunkLen, req.prng_seed ^ 0x55AA55AAUL);
          const uint32_t expEchoCrc = gunkdong_crc32_ieee(expEcho, chunkLen);
          const uint8_t *rxEcho = &rspWire[sizeof(GdCableStreamRsp)];

          if (sr.seq16 == req.seq16 &&
              sr.echo_len == chunkLen &&
              got >= (sizeof(GdCableStreamRsp) + chunkLen) &&
              sr.echo_crc32 == expEchoCrc &&
              gunkdong_crc32_ieee(rxEcho, chunkLen) == expEchoCrc &&
              memcmp(rxEcho, expEcho, chunkLen) == 0 &&
              sr.rx_crc_errors == 0U &&
              sr.seq_drops == 0U) {
            frameOk = true;
            totalWireBytes += (uint64_t)(sizeof(GunkCobsHdr) + txLen + 4U) +
                              (uint64_t)(sizeof(GunkCobsHdr) + sizeof(GdCableStreamRsp) + chunkLen + 4U);
          } else {
            res.crc_errors += (sr.rx_crc_errors > 0U) ? sr.rx_crc_errors : 1U;
            res.seq_drops  += sr.seq_drops;
          }
        } else {
          res.crc_errors++;
        }
      }

      const double rttMs = qpcNowMs() - f0;
      if (frameOk) {
        res.frames_passed++;
        if (rttMs < minMs) minMs = rttMs;
        if (rttMs > maxMs) maxMs = rttMs;
        sumMs += rttMs;
      }

      if (onProgress && (((idx + 1U) % 5U) == 0U || idx == 199U)) {
        onProgress(idx + 1U, 200U);
      }
    }

    const double elapsedSec = std::max(0.001, (qpcNowMs() - tStartMs) / 1000.0);
    if (res.frames_passed > 0U) {
      res.min_rtt_ms = minMs;
      res.avg_rtt_ms = sumMs / (double)res.frames_passed;
      res.max_rtt_ms = maxMs;
    }
    res.throughput_kbps = ((double)totalWireBytes / 1024.0) / elapsedSec;

    if (res.frames_passed == 200U && res.crc_errors == 0U && res.seq_drops == 0U) {
      if (res.retries == 0U && res.avg_rtt_ms <= 20.0 && res.max_rtt_ms <= 60.0) {
        res.passed  = true;
        res.verdict = L"PASS \u2014 HIGH-INTEGRITY USB-C DATA CABLE (200/200 FRAMES, 0 CRC ERRORS)";
        res.detail  = L"All 200 ascending COBS frames (32 B to 1024 B) verified with 0 CRC-16/CRC-32 errors.";
      } else {
        res.warn    = true;
        res.verdict = L"WARN \u2014 ELEVATED LATENCY / RETRIES DETECTED (CHECK USB HUB OR CABLE)";
        res.detail  = L"200/200 frames completed, but USB latency or retries were elevated.";
      }
    } else {
      res.passed  = false;
      res.verdict = L"FAIL \u2014 CHARGE-ONLY CABLE, LOOSE CONNECTOR, OR CORRUPT FRAMES";
      res.detail  = L"Frame loss or CRC mismatch detected during burst. Replace USB-C cable before flashing.";
    }
    return res;
  }

  // Live test helper: pipelines PING (stale seq) + HELLO_INFO (expected seq) in one USB write
  // so both replies arrive back-to-back and verifies strict rx_seq == expected_seq filtering.
  bool verifyStaleSeqFiltering() {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (!m_connected || m_hSerial == INVALID_HANDLE_VALUE || m_ioDropped.load()) return false;

    const uint8_t staleSeq    = ++m_seq;
    const uint8_t expectedSeq = ++m_seq;

    auto buildFrame = [](uint8_t cmd, uint8_t seq, const uint8_t *pl, uint16_t plen, std::vector<uint8_t> &appendTo) {
      const size_t rawLen = sizeof(GunkCobsHdr) + plen + sizeof(uint16_t);
      std::vector<uint8_t> raw(rawLen);
      std::vector<uint8_t> enc(rawLen + 16U);
      GunkCobsHdr h = {GD_COBS_MAGIC0, GD_COBS_MAGIC1, GD_COBS_MAGIC2, GD_COBS_VERSION, cmd, seq, plen};
      memcpy(raw.data(), &h, sizeof(h));
      if (pl && plen > 0U) memcpy(raw.data() + sizeof(h), pl, plen);
      const uint16_t crc = gunkdong_crc16_ccitt(raw.data(), (uint32_t)(sizeof(h) + plen));
      raw[sizeof(h) + plen]     = (uint8_t)(crc & 0xFFU);
      raw[sizeof(h) + plen + 1] = (uint8_t)((crc >> 8) & 0xFFU);
      const size_t encLen = cobsEncode(raw.data(), rawLen, enc.data());
      enc[encLen] = 0x00U;
      appendTo.insert(appendTo.end(), enc.begin(), enc.begin() + encLen + 1U);
    };

    std::vector<uint8_t> burst;
    const uint8_t pingPl[4] = {0x11, 0x22, 0x33, 0x44};
    buildFrame(GD_CMD_PING, staleSeq, pingPl, sizeof(pingPl), burst);
    buildFrame(GD_CMD_HELLO_INFO, expectedSeq, nullptr, 0U, burst);

    {
      std::lock_guard<std::mutex> rlk(m_rpcMtx);
      m_rpcWaiting     = true;
      m_rpcReady       = false;
      m_rpcWaitSeq     = expectedSeq;
      m_rpcExpectedCmd = GD_RSP_HELLO_INFO;
      m_rpcGotCmd      = 0U;
      m_rpcPayload.clear();
    }

    if (!writeRawBytesLocked(burst.data(), (DWORD)burst.size())) {
      std::lock_guard<std::mutex> rlk(m_rpcMtx);
      m_rpcWaiting = false;
      return false;
    }

    uint8_t gotCmd = 0;
    GunkHelloInfoRsp hello = {};
    uint16_t gotLen = 0;
    return waitCobsReplyLocked(expectedSeq, GD_RSP_HELLO_INFO, gotCmd, &hello, sizeof(hello), gotLen, 450) &&
           gotCmd == GD_RSP_HELLO_INFO &&
           gotLen >= sizeof(GunkHelloInfoRsp) &&
           gunkdong_ver_tuple(hello.fw_major, hello.fw_minor, hello.fw_patch) >= 20408UL;
  }

private:
  mutable std::mutex          m_mtx;
  std::mutex                  m_txMtx;
  HANDLE                      m_hSerial         = INVALID_HANDLE_VALUE;
  HANDLE                      m_hStopReader     = nullptr;
  HANDLE                      m_hWriteEvent     = nullptr;
  std::thread                 m_readerThread;
  std::atomic<bool>           m_stopReader{false};
  std::atomic<bool>           m_ioDropped{false};
  std::mutex                  m_decMtx;
  std::vector<uint8_t>        m_rxEnc;

  // Synchronous RPC Wait Slot
  std::mutex                  m_rpcMtx;
  std::condition_variable     m_rpcCv;
  bool                        m_rpcWaiting      = false;
  bool                        m_rpcReady        = false;
  uint8_t                     m_rpcWaitSeq      = 0;
  uint8_t                     m_rpcExpectedCmd  = 0;
  uint8_t                     m_rpcGotCmd       = 0;
  std::vector<uint8_t>        m_rpcPayload;

  // Async ISO-TP Events (GD_EVT_ISOTP_DONE 0xE8 + GD_EVT_ISOTP_RX 0xE7)
  std::mutex                  m_isotpMtx;
  std::condition_variable     m_isotpCv;
  bool                        m_isotpDoneReady  = false;
  GunkStatusRsp               m_isotpDoneRsp{};
  std::deque<IsotpRxEvent>    m_isotpRxQueue;
  bool                        m_isotpTpEnable     = false;
  uint16_t                    m_isotpTpIntervalMs = 2000U;

  // Async K-Line RX Buffer (GD_EVT_KLINE_RX 0xEA)
  std::mutex                  m_klineMtx;
  std::condition_variable     m_klineCv;
  std::vector<uint8_t>        m_klineRxBytes;

  // Passive ECM / Raw CAN RX Tracking (GD_EVT_RAW_CAN_RX 0xE5)
  std::atomic<bool>           m_ecmTrafficSeen{false};
  std::atomic<double>         m_lastEcmTrafficQpcMs{0.0};
  std::mutex                  m_hookMtx;
  RawCanRxCallback            m_rawCanHook;
  AsyncEventCallback          m_asyncEvtHook;

  winrt_ble::WinRtBleClient   m_bleClient;
  bool                        m_usingBle        = false;
  uint64_t                    m_bleAddr         = 0ULL;
  bool                        m_connected       = false;
  bool                        m_dongleJobActive = false;
  std::atomic<bool>           m_exclusiveWriteBusy{false};
  mutable std::mutex          m_profileMtx;
  bool                        m_carProfileReadThisSession = false;
  gunk_vtis::FastCarManifestResult m_fastCarManifest{};
  gunk_gpack::GpackCarReadinessReport m_gpackReadiness{};
  std::wstring                m_port;
  uint8_t                     m_seq             = 1;
  GunkHelloInfoRsp            m_hello{};
  GunkDongTelemetryRsp        m_telem{};
  GdLedConfig                 m_led{};
  GdBleConfig                 m_ble{};
  GdAutonomousConfig          m_auto{};
  GdVbatCalConfig             m_vbatCal{};
  GdJobRecoveryState          m_lastJobState{};

  void resetDecoderStateLocked() {
    std::lock_guard<std::mutex> dlk(m_decMtx);
    m_rxEnc.clear();
  }

  void startReaderLocked() {
    stopReaderLocked();
    m_stopReader.store(false);
    m_ioDropped.store(false);
    resetDecoderStateLocked();
    m_hStopReader = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_hWriteEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);

    HANDLE hSer = m_hSerial;
    HANDLE hStop = m_hStopReader;
    m_readerThread = std::thread([this, hSer, hStop]() {
      readerLoop(hSer, hStop);
    });
  }

  void stopReaderLocked() {
    m_stopReader.store(true);
    if (m_hStopReader) {
      SetEvent(m_hStopReader);
    }
    if (m_hSerial != INVALID_HANDLE_VALUE) {
      CancelIoEx(m_hSerial, nullptr);
    }
    m_rpcCv.notify_all();
    m_isotpCv.notify_all();
    if (m_readerThread.joinable()) {
      m_readerThread.join();
    }
    if (m_hStopReader) {
      CloseHandle(m_hStopReader);
      m_hStopReader = nullptr;
    }
    if (m_hWriteEvent) {
      CloseHandle(m_hWriteEvent);
      m_hWriteEvent = nullptr;
    }
  }

  void markLinkDroppedFromReader() {
    if (!m_stopReader.load()) {
      m_ioDropped.store(true);
      m_rpcCv.notify_all();
      m_isotpCv.notify_all();
    }
  }

  void readerLoop(HANDLE hSer, HANDLE hStop) {
    HANDLE hReadEvt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!hReadEvt) {
      markLinkDroppedFromReader();
      return;
    }

    std::vector<uint8_t> rxDec(4608U);
    uint8_t chunk[1024];

    while (!m_stopReader.load()) {
      ResetEvent(hReadEvt);
      OVERLAPPED ov = {};
      ov.hEvent = hReadEvt;
      DWORD gotBytes = 0;

      BOOL ok = ReadFile(hSer, chunk, sizeof(chunk), &gotBytes, &ov);
      if (!ok) {
        const DWORD err = GetLastError();
        if (err == ERROR_IO_PENDING) {
          HANDLE waits[2] = {hStop, hReadEvt};
          const DWORD w = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
          if (w == WAIT_OBJECT_0 || m_stopReader.load()) {
            CancelIo(hSer);
            GetOverlappedResult(hSer, &ov, &gotBytes, TRUE);
            break;
          }
          if (!GetOverlappedResult(hSer, &ov, &gotBytes, FALSE)) {
            const DWORD ovErr = GetLastError();
            if (ovErr != ERROR_OPERATION_ABORTED || !m_stopReader.load()) {
              markLinkDroppedFromReader();
            }
            break;
          }
        } else {
          markLinkDroppedFromReader();
          break;
        }
      }

      if (gotBytes == 0U) {
        DWORD commErr = 0;
        COMSTAT cst = {};
        if (!ClearCommError(hSer, &commErr, &cst)) {
          markLinkDroppedFromReader();
          break;
        }
        continue;
      }

      feedIncomingCobsBytes(chunk, gotBytes);
    }

    CloseHandle(hReadEvt);
  }

  void feedIncomingCobsBytes(const uint8_t *chunk, size_t gotBytes) {
    if (!chunk || gotBytes == 0U) return;
    std::vector<uint8_t> rxDec(4608U);
    for (size_t i = 0; i < gotBytes; ++i) {
      const uint8_t b = chunk[i];
      if (b == 0x00U) {
        size_t decLen = 0U;
        {
          std::lock_guard<std::mutex> dlk(m_decMtx);
          if (m_rxEnc.size() >= 10U) {
            decLen = cobsDecode(m_rxEnc.data(), m_rxEnc.size(), rxDec.data(), rxDec.size());
          }
          m_rxEnc.clear();
        }
        if (decLen >= (sizeof(GunkCobsHdr) + sizeof(uint16_t))) {
          GunkCobsHdr rh = {};
          memcpy(&rh, rxDec.data(), sizeof(rh));
          if (rh.magic0 == GD_COBS_MAGIC0 && rh.magic1 == GD_COBS_MAGIC1 &&
              rh.magic2 == GD_COBS_MAGIC2 && rh.version == GD_COBS_VERSION &&
              decLen == (sizeof(GunkCobsHdr) + rh.payload_len + sizeof(uint16_t))) {
            const uint16_t rxCrc = (uint16_t)rxDec[decLen - 2U] |
                                   ((uint16_t)rxDec[decLen - 1U] << 8);
            const uint16_t calcCrc = gunkdong_crc16_ccitt(rxDec.data(), (uint32_t)(decLen - 2U));
            if (rxCrc == calcCrc) {
              dispatchDecodedFrame(rh, rxDec.data() + sizeof(GunkCobsHdr));
            }
          }
        }
      } else {
        std::lock_guard<std::mutex> dlk(m_decMtx);
        if (m_rxEnc.size() < 4600U) {
          m_rxEnc.push_back(b);
        } else {
          m_rxEnc.clear();
        }
      }
    }
  }

  void dispatchDecodedFrame(const GunkCobsHdr &rh, const uint8_t *pay) {
    // 1. Async Raw CAN RX (0xE5) & Coalesced BLE Raw CAN Batch (0xEC)
    if (rh.cmd == GD_EVT_RAW_CAN_RX || rh.cmd == GD_EVT_RAW_CAN_BATCH) {
      RawCanRxCallback cb;
      {
        std::lock_guard<std::mutex> hlk(m_hookMtx);
        cb = m_rawCanHook;
      }
      auto handleOneRaw = [&](const GunkRawCanFrame &f) {
        if (f.bus == 0U && (f.flags & 0x01U) == 0U) {
          const uint32_t cid = f.can_id & 0x7FFUL;
          if (cid == 0x110UL || cid == 0x7E8UL) {
            m_ecmTrafficSeen.store(true);
            m_lastEcmTrafficQpcMs.store(qpcNowMs());
          }
        }
        if (cb) cb(f);
      };
      if (rh.cmd == GD_EVT_RAW_CAN_RX) {
        if (rh.payload_len >= sizeof(GunkRawCanFrame)) {
          GunkRawCanFrame f = {};
          memcpy(&f, pay, sizeof(f));
          handleOneRaw(f);
        }
      } else if (rh.payload_len >= sizeof(GunkRawCanBatchHdr)) {
        GunkRawCanBatchHdr bh = {};
        memcpy(&bh, pay, sizeof(bh));
        const size_t maxCnt = (rh.payload_len - sizeof(bh)) / sizeof(GunkRawCanFrame);
        const size_t cnt = (bh.count <= maxCnt) ? bh.count : maxCnt;
        for (size_t i = 0U; i < cnt; ++i) {
          GunkRawCanFrame f = {};
          memcpy(&f, pay + sizeof(bh) + i * sizeof(GunkRawCanFrame), sizeof(f));
          handleOneRaw(f);
        }
      }
      return;
    }

    // 2. Async Hardware ISO-TP TX Done (0xE8)
    if (rh.cmd == GD_EVT_ISOTP_DONE) {
      if (rh.payload_len >= sizeof(GunkStatusRsp)) {
        std::lock_guard<std::mutex> elk(m_isotpMtx);
        memcpy(&m_isotpDoneRsp, pay, sizeof(GunkStatusRsp));
        m_isotpDoneReady = true;
        m_isotpCv.notify_all();
      }
      return;
    }

    // 3. Async Hardware ISO-TP Reassembled RX PDU (0xE7, up to 4,128 B)
    if (rh.cmd == GD_EVT_ISOTP_RX) {
      if (rh.payload_len >= sizeof(GunkIsotpPduHdr)) {
        GunkIsotpPduHdr ph = {};
        memcpy(&ph, pay, sizeof(ph));
        if (ph.pdu_len <= GD_ISOTP_MAX_LEN &&
            rh.payload_len >= (sizeof(GunkIsotpPduHdr) + ph.pdu_len)) {
          if (ph.bus == 0U && (ph.can_id & 0x7FFUL) == 0x7E8UL) {
            m_ecmTrafficSeen.store(true);
            m_lastEcmTrafficQpcMs.store(qpcNowMs());
          }
          IsotpRxEvent ev;
          ev.bus    = ph.bus;
          ev.flags  = ph.flags;
          ev.can_id = ph.can_id;
          ev.pdu.assign(pay + sizeof(ph), pay + sizeof(ph) + ph.pdu_len);
          {
            std::lock_guard<std::mutex> elk(m_isotpMtx);
            if (m_isotpRxQueue.size() >= 32U) {
              m_isotpRxQueue.pop_front();
            }
            m_isotpRxQueue.push_back(std::move(ev));
          }
          m_isotpCv.notify_all();
        }
      }
      return;
    }

    // 4. Async K-Line RX (0xEA) & BLKX Events (0xF0..0xF3) — forwarded cleanly without touching sync RPC slot
    if (rh.cmd >= 0xE0U) {
      if (rh.cmd == GD_EVT_KLINE_RX && rh.payload_len >= sizeof(GunkKlineDataHdr)) {
        GunkKlineDataHdr kh = {};
        memcpy(&kh, pay, sizeof(kh));
        if (rh.payload_len >= sizeof(kh) + kh.data_len && kh.data_len > 0U) {
          std::lock_guard<std::mutex> klk(m_klineMtx);
          const uint8_t *kd = pay + sizeof(kh);
          if (m_klineRxBytes.size() + kh.data_len <= 4096U) {
            m_klineRxBytes.insert(m_klineRxBytes.end(), kd, kd + kh.data_len);
          }
          m_klineCv.notify_all();
        }
      }
      AsyncEventCallback ecb;
      {
        std::lock_guard<std::mutex> hlk(m_hookMtx);
        ecb = m_asyncEvtHook;
      }
      if (ecb) {
        ecb(rh.cmd, rh.seq, pay, rh.payload_len);
      }
      return;
    }

    // 5. Synchronous Command Response (< 0xE0)
    if (rh.cmd == GD_RSP_HEARTBEAT_STATUS && rh.payload_len >= sizeof(GunkDongTelemetryRsp)) {
      GunkDongTelemetryRsp t = {};
      memcpy(&t, pay, sizeof(t));
      if (t.rpm > 0U) {
        m_ecmTrafficSeen.store(true);
        m_lastEcmTrafficQpcMs.store(qpcNowMs());
      }
    }

    std::lock_guard<std::mutex> rlk(m_rpcMtx);
    if (m_rpcWaiting && rh.seq == m_rpcWaitSeq &&
        (m_rpcExpectedCmd == 0U || rh.cmd == m_rpcExpectedCmd)) {
      m_rpcGotCmd = rh.cmd;
      m_rpcPayload.assign(pay, pay + rh.payload_len);
      m_rpcReady = true;
      m_rpcCv.notify_all();
    }
  }

  bool writeRawBytesLocked(const void *data, DWORD len) {
    if (m_ioDropped.load() || !data || len == 0U) return false;
    if (m_usingBle) {
      std::lock_guard<std::mutex> tlk(m_txMtx);
      if (!m_bleClient.writeChunked(reinterpret_cast<const uint8_t *>(data), len)) {
        m_ioDropped.store(true);
        m_rpcCv.notify_all();
        m_isotpCv.notify_all();
        return false;
      }
      return true;
    }
    if (m_hSerial == INVALID_HANDLE_VALUE || !m_hWriteEvent) {
      return false;
    }
    std::lock_guard<std::mutex> tlk(m_txMtx);
    ResetEvent(m_hWriteEvent);
    OVERLAPPED ov = {};
    ov.hEvent = m_hWriteEvent;
    DWORD written = 0;
    BOOL ok = WriteFile(m_hSerial, data, len, &written, &ov);
    if (!ok) {
      const DWORD err = GetLastError();
      if (err == ERROR_IO_PENDING) {
        const DWORD w = WaitForSingleObject(m_hWriteEvent, 1200);
        if (w != WAIT_OBJECT_0 || !GetOverlappedResult(m_hSerial, &ov, &written, FALSE)) {
          CancelIo(m_hSerial);
          m_ioDropped.store(true);
          m_rpcCv.notify_all();
          m_isotpCv.notify_all();
          return false;
        }
      } else {
        m_ioDropped.store(true);
        m_rpcCv.notify_all();
        m_isotpCv.notify_all();
        return false;
      }
    }
    return written == len;
  }

  void closeLocked(bool sendIdleBurst) {
    if (m_usingBle) {
      m_bleClient.disconnect();
      m_usingBle = false;
      m_bleAddr  = 0ULL;
    }
    if (m_hSerial != INVALID_HANDLE_VALUE) {
      // NEVER send 0x00x8 idle-handoff burst if a power-loss/flash job is armed on the dongle!
      if (sendIdleBurst && m_connected && !m_ioDropped.load() && !m_dongleJobActive) {
        const uint8_t releaseBurst[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        writeRawBytesLocked(releaseBurst, sizeof(releaseBurst));
      }
      stopReaderLocked();
      CloseHandle(m_hSerial);
      m_hSerial = INVALID_HANDLE_VALUE;
    } else {
      stopReaderLocked();
    }
    m_connected       = false;
    m_isotpTpEnable   = false;
    m_port.clear();
    {
      std::lock_guard<std::mutex> plk(m_profileMtx);
      m_carProfileReadThisSession = false;
      m_fastCarManifest = gunk_vtis::FastCarManifestResult{};
      m_gpackReadiness  = gunk_gpack::GpackCarReadinessReport{};
    }
  }

  bool configureHwIsotpLocked(uint8_t bus, uint32_t txId, uint32_t rxId,
                              bool enable, bool padEnable, uint8_t padByte,
                              bool tpEnable, uint16_t tpIntervalMs) {
    GunkIsotpCfgReq req = {};
    req.bus            = bus;
    req.enable         = enable ? 1U : 0U;
    req.is_ext         = 0U;
    req.pad_enable     = padEnable ? 1U : 0U;
    req.pad_byte       = padByte;
    req.fc_bs          = 0U;
    req.fc_stmin       = (bus == 0U) ? 0x02U : 0x05U;
    req.tp_enable      = tpEnable ? 1U : 0U;
    req.tx_id          = txId;
    req.rx_id          = rxId;
    req.stmin_floor_us = (bus == 0U) ? 1500U : 5000U;
    req.tp_interval_ms = tpIntervalMs;
    req.tp_len         = 8U;
    req.tp_data[0]     = 0x02U;
    req.tp_data[1]     = 0x3EU;
    req.tp_data[2]     = 0x00U;

    GunkStatusRsp sr = {};
    uint16_t got = 0;
    return sendCmdWaitRspLocked(GD_CMD_ISOTP_CFG, &req, sizeof(req),
                                GD_RSP_STATUS, &sr, sizeof(sr), got, 400U) &&
           (got >= sizeof(GunkStatusRsp)) && (sr.status == GD_STATUS_OK);
  }

  bool queryPowerlossStateLocked(GdJobRecoveryState &out) {
    uint16_t got = 0;
    return sendCmdWaitRspLocked(GD_CMD_JOB_QUERY, nullptr, 0U,
                                GD_RSP_JOB_STATE, &out, sizeof(out), got, 380U) &&
           (got >= sizeof(GdJobRecoveryState));
  }

  bool pollTelemetryLocked() {
    uint16_t got = 0;
    GunkDongTelemetryRsp t = {};
    const uint32_t tmo = m_usingBle ? 950U : 350U;
    if (!sendCmdWaitRspLocked(GD_CMD_HEARTBEAT_STATUS, nullptr, 0,
                              GD_RSP_HEARTBEAT_STATUS, &t, sizeof(t), got, tmo) ||
        got < sizeof(GunkDongTelemetryRsp)) {
      return false;
    }
    m_telem = t;
    m_hello.vbat_mv = t.vbat_mv;
    if (t.vbat_mv < 6000U) {
      std::lock_guard<std::mutex> plk(m_profileMtx);
      m_carProfileReadThisSession = false;
    }
    m_dongleJobActive = (m_lastJobState.job_armed != 0U) ||
                        (m_lastJobState.recovery_pending != 0U) ||
                        ((t.hb_flags & (GD_HB_FLG_JOB_ARMED | GD_HB_FLG_RECOVERY_PENDING)) != 0U);
    return true;
  }

  bool readLedLocked(GdLedConfig &out) {
    makeFactoryLedDefaults(out);
    uint16_t got = 0;
    if (!sendCmdWaitRspLocked(GD_CMD_LED_GET_CFG, nullptr, 0,
                              GD_RSP_LED_CFG, &out, sizeof(out), got, 350) ||
        got < GD_LED_CFG_LEGACY_SIZE) {
      return false;
    }
    if (got < sizeof(GdLedConfig)) {
      out.txrx_rgb = 0x00C8FFUL;
    }
    return true;
  }

  bool readBleLocked(GdBleConfig &out) {
    uint16_t got = 0;
    return sendCmdWaitRspLocked(GD_CMD_BLE_GET_CFG, nullptr, 0,
                                GD_RSP_BLE_CFG, &out, sizeof(out), got, 350) &&
           (got >= sizeof(GdBleConfig));
  }

  bool readAutoLocked(GdAutonomousConfig &out) {
    makeFactoryAutoDefaults(out);
    uint16_t got = 0;
    return sendCmdWaitRspLocked(GD_CMD_AUTO_GET_CFG, nullptr, 0,
                                GD_RSP_AUTO_CFG, &out, sizeof(out), got, 350) &&
           (got >= GD_AUTO_CFG_LEGACY_SIZE);
  }

  bool readVbatCalLocked(GdVbatCalConfig &out) {
    uint16_t got = 0;
    return sendCmdWaitRspLocked(GD_CMD_VBAT_GET_CAL, nullptr, 0,
                                GD_RSP_VBAT_CAL, &out, sizeof(out), got, 350) &&
           (got >= sizeof(GdVbatCalConfig));
  }

  bool waitCobsReplyLocked(uint8_t expectedSeq, uint8_t expectedRsp,
                           uint8_t &outRspCmd, void *outRsp, uint16_t rspCap,
                           uint16_t &outGot, uint32_t timeoutMs) {
    (void)expectedSeq;
    (void)expectedRsp;
    outGot    = 0;
    outRspCmd = 0;
    std::unique_lock<std::mutex> rlk(m_rpcMtx);
    const bool matched = m_rpcCv.wait_for(
        rlk, std::chrono::milliseconds(timeoutMs),
        [this]() { return m_rpcReady || m_ioDropped.load() || m_stopReader.load(); });
    m_rpcWaiting = false;
    if (!matched || !m_rpcReady || m_ioDropped.load() || m_stopReader.load()) {
      return false;
    }
    outRspCmd = m_rpcGotCmd;
    outGot    = (uint16_t)m_rpcPayload.size();
    const uint16_t copyN = std::min<uint16_t>(outGot, rspCap);
    if (outRsp && copyN > 0U) {
      memcpy(outRsp, m_rpcPayload.data(), copyN);
    }
    return true;
  }

  bool exchangeAnyLocked(uint8_t cmd, const void *payload, uint16_t payloadLen,
                         uint8_t &outRspCmd, void *outRsp, uint16_t rspCap,
                         uint16_t &outGot, uint32_t timeoutMs, uint8_t expectedRsp = 0U) {
    outGot    = 0;
    outRspCmd = 0;
    if (!isTransportOpenLocked()) return false;
    if (m_usingBle && timeoutMs < 1100U) timeoutMs = 1100U;

    const size_t rawLen = sizeof(GunkCobsHdr) + payloadLen + sizeof(uint16_t);
    std::vector<uint8_t> txRaw(rawLen);
    std::vector<uint8_t> txEnc(rawLen + (rawLen / 254U) + 8U);

    const uint8_t expectedSeq = ++m_seq;
    GunkCobsHdr hdr = {};
    hdr.magic0      = GD_COBS_MAGIC0;
    hdr.magic1      = GD_COBS_MAGIC1;
    hdr.magic2      = GD_COBS_MAGIC2;
    hdr.version     = GD_COBS_VERSION;
    hdr.cmd         = cmd;
    hdr.seq         = expectedSeq;
    hdr.payload_len = payloadLen;

    memcpy(txRaw.data(), &hdr, sizeof(hdr));
    if (payload && payloadLen > 0U) {
      memcpy(txRaw.data() + sizeof(hdr), payload, payloadLen);
    }
    const uint16_t crc = gunkdong_crc16_ccitt(txRaw.data(), (uint32_t)(sizeof(hdr) + payloadLen));
    txRaw[sizeof(hdr) + payloadLen]     = (uint8_t)(crc & 0xFFU);
    txRaw[sizeof(hdr) + payloadLen + 1] = (uint8_t)((crc >> 8) & 0xFFU);

    const size_t encLen = cobsEncode(txRaw.data(), rawLen, txEnc.data());
    txEnc[encLen] = 0x00U;

    {
      std::lock_guard<std::mutex> rlk(m_rpcMtx);
      m_rpcWaiting     = true;
      m_rpcReady       = false;
      m_rpcWaitSeq     = expectedSeq;
      m_rpcExpectedCmd = expectedRsp;
      m_rpcGotCmd      = 0U;
      m_rpcPayload.clear();
    }

    if (!writeRawBytesLocked(txEnc.data(), (DWORD)(encLen + 1U))) {
      std::lock_guard<std::mutex> rlk(m_rpcMtx);
      m_rpcWaiting = false;
      return false;
    }

    return waitCobsReplyLocked(expectedSeq, expectedRsp, outRspCmd, outRsp, rspCap, outGot, timeoutMs);
  }

  bool sendCmdWaitRspLocked(uint8_t cmd, const void *payload, uint16_t payloadLen,
                            uint8_t expectedRsp, void *outRsp, uint16_t rspCap,
                            uint16_t &outGot, uint32_t timeoutMs) {
    uint8_t gotCmd = 0;
    return exchangeAnyLocked(cmd, payload, payloadLen, gotCmd, outRsp, rspCap, outGot, timeoutMs, expectedRsp) &&
           (gotCmd == expectedRsp);
  }
};

// RAII Exclusive Write / Wizard Lock: suspends background telemetry polling, passive DTC sweeps,
// and GunkDong Cluster Info HUD CAN traffic while any flash, EEPROM write, settings write, or key wizard runs.
class ScopedStudioExclusiveWriteLock {
public:
  explicit ScopedStudioExclusiveWriteLock(DongleSession *sess, bool flashSafe = true)
      : m_sess(sess) {
    if (m_sess) {
      m_sess->setExclusiveWriteBusy(true);
      if (m_sess->isConnected()) {
        (void)m_sess->setDiagLock(true, flashSafe);
      }
    }
  }
  ~ScopedStudioExclusiveWriteLock() {
    release();
  }
  void release() {
    if (m_sess) {
      if (m_sess->isConnected()) {
        (void)m_sess->setDiagLock(false, false);
      }
      m_sess->setExclusiveWriteBusy(false);
      m_sess = nullptr;
    }
  }
  ScopedStudioExclusiveWriteLock(const ScopedStudioExclusiveWriteLock &) = delete;
  ScopedStudioExclusiveWriteLock &operator=(const ScopedStudioExclusiveWriteLock &) = delete;

private:
  DongleSession *m_sess = nullptr;
};

// ============================================================================
// ESP32-P4 Handheld USB-C (`p4push`) & High-Speed Wi-Fi 6 HTTP Updater / .gpack Sync
// ============================================================================
namespace p4_remote {

inline std::string encodeBase64(const uint8_t *src, size_t len) {
  static constexpr char kTbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve(((len + 2U) / 3U) * 4U);
  size_t i = 0U;
  while (i + 3U <= len) {
    const uint32_t v = (static_cast<uint32_t>(src[i]) << 16U) |
                       (static_cast<uint32_t>(src[i + 1U]) << 8U) |
                       static_cast<uint32_t>(src[i + 2U]);
    out.push_back(kTbl[(v >> 18U) & 0x3FU]);
    out.push_back(kTbl[(v >> 12U) & 0x3FU]);
    out.push_back(kTbl[(v >> 6U) & 0x3FU]);
    out.push_back(kTbl[v & 0x3FU]);
    i += 3U;
  }
  if (i < len) {
    const uint32_t v = (static_cast<uint32_t>(src[i]) << 16U) |
                       (((i + 1U) < len) ? (static_cast<uint32_t>(src[i + 1U]) << 8U) : 0UL);
    out.push_back(kTbl[(v >> 18U) & 0x3FU]);
    out.push_back(kTbl[(v >> 12U) & 0x3FU]);
    out.push_back(((i + 1U) < len) ? kTbl[(v >> 6U) & 0x3FU] : '=');
    out.push_back('=');
  }
  return out;
}

inline std::string bytesToHexLower(const uint8_t *b, size_t n) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string s;
  s.reserve(n * 2U);
  for (size_t i = 0U; i < n; ++i) {
    s.push_back(kHex[(b[i] >> 4U) & 0x0FU]);
    s.push_back(kHex[b[i] & 0x0FU]);
  }
  return s;
}

inline bool validateP4PushPayload(const char *kindTag,
                                  const uint8_t *bytes,
                                  uint32_t totalLen,
                                  std::wstring &outErr) {
  if (!kindTag || !bytes || totalLen < 64U) {
    outErr = L"Selected file is empty or too small.";
    return false;
  }
  std::string errUtf8;
  if (_stricmp(kindTag, "fw") == 0 || _stricmp(kindTag, "p4fw") == 0) {
    if (!gunk_vtis::validateEspFirmwareImage(bytes, totalLen, GD_ESP_CHIP_ID_P4, &errUtf8)) {
      outErr = gunk_vtis::utf8ToWideStr(errUtf8);
      return false;
    }
  } else if (_stricmp(kindTag, "c6fw") == 0) {
    if (!gunk_vtis::validateEspFirmwareImage(bytes, totalLen, GD_ESP_CHIP_ID_C6, &errUtf8)) {
      outErr = gunk_vtis::utf8ToWideStr(errUtf8);
      return false;
    }
  } else if (_stricmp(kindTag, "gpack") == 0) {
    gunk_gpack::GpackReader vr;
    if (!vr.openMemory(bytes, totalLen, true, &errUtf8)) {
      outErr = L"Invalid .gpack container: " + gunk_vtis::utf8ToWideStr(errUtf8);
      return false;
    }
  } else {
    outErr = L"Unknown P4 push target kind.";
    return false;
  }
  return true;
}

inline bool waitForSerialTagLine(HANDLE h, const char *tagPrefix, uint32_t timeoutMs, std::string &outLine) {
  outLine.clear();
  std::string acc;
  const double deadline = qpcNowMs() + static_cast<double>(timeoutMs);
  uint8_t buf[256];
  while (qpcNowMs() < deadline) {
    DWORD got = 0;
    if (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got > 0) {
      acc.append(reinterpret_cast<const char *>(buf), got);
      size_t nl = 0;
      while ((nl = acc.find('\n')) != std::string::npos) {
        std::string ln = acc.substr(0, nl);
        acc.erase(0, nl + 1U);
        while (!ln.empty() && (ln.back() == '\r' || ln.back() == ' ')) ln.pop_back();
        if (ln.find(tagPrefix) != std::string::npos) {
          outLine = ln;
          return true;
        }
      }
    } else {
      Sleep(1);
    }
  }
  return false;
}

inline bool pushPayloadToHandheldUsb(const std::wstring &comPort,
                                     const char *kindTag,
                                     const uint8_t *bytes,
                                     uint32_t totalLen,
                                     bool noReboot,
                                     bool dryRun,
                                     const std::function<void(int, const std::wstring &)> &onProg,
                                     std::wstring &outMsg) {
  if (!validateP4PushPayload(kindTag, bytes, totalLen, outMsg)) {
    return false;
  }
  DWORD winErr = 0;
  HANDLE h = openSerialNoReset(comPort, 115200, &winErr, false);
  if (h == INVALID_HANDLE_VALUE) {
    outMsg = L"Cannot open Handheld USB port " + comPort + L" (error " + std::to_wstring(winErr) + L").";
    return false;
  }

  const uint32_t crc32 = gunk_vtis::crc32Ieee(bytes, totalLen);
  uint8_t sha[32]{};
  gunk_vtis::sha256Compute(bytes, totalLen, sha);
  const std::string shaHex = bytesToHexLower(sha, 32U);

  auto writeLine = [&](const std::string &s) -> bool {
    DWORD totalWr = 0;
    while (totalWr < s.size()) {
      DWORD wr = 0;
      if (!WriteFile(h, s.data() + totalWr, static_cast<DWORD>(s.size() - totalWr), &wr, nullptr) || wr == 0) {
        return false;
      }
      totalWr += wr;
    }
    return true;
  };

  PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR);

  // Negotiate 921600 high-speed UART burst mode (falls back to 115200 transparently if unsupported)
  bool switched921k = false;
  auto setHostComBaud = [&](DWORD newBaud) {
    DCB dcb{};
    dcb.DCBlength = sizeof(dcb);
    if (GetCommState(h, &dcb)) {
      dcb.BaudRate = newBaud;
      SetCommState(h, &dcb);
    }
    PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR);
  };
  {
    std::string baudRsp;
    if (writeLine("\r\np4push baud 921600\r\n") &&
        waitForSerialTagLine(h, "[P4PUSH_BAUD]", 800U, baudRsp) &&
        baudRsp.find("ok=1") != std::string::npos) {
      Sleep(40);
      setHostComBaud(921600);
      switched921k = true;
    }
  }
  auto closeAndRestoreBaud = [&]() {
    if (switched921k) {
      std::string br;
      (void)writeLine("\r\np4push baud 115200\r\n");
      (void)waitForSerialTagLine(h, "[P4PUSH_BAUD]", 600U, br);
      Sleep(35);
      setHostComBaud(115200);
      switched921k = false;
    }
    CloseHandle(h);
  };

  char beginCmd[192];
  std::snprintf(beginCmd, sizeof(beginCmd), "\r\np4push begin %s %lu %08lx %s\r\n",
                kindTag, static_cast<unsigned long>(totalLen),
                static_cast<unsigned long>(crc32), shaHex.c_str());

  std::string rspLine;
  if (!writeLine(beginCmd) || !waitForSerialTagLine(h, "[P4PUSH_BEGIN]", 6000U, rspLine) ||
      rspLine.find("ok=1") == std::string::npos) {
    closeAndRestoreBaud();
    outMsg = rspLine.empty()
               ? (L"Handheld on " + comPort + L" did not answer p4push (check COM port & v3.0.0 firmware).")
               : (L"Handheld rejected start: " + gunk_vtis::utf8ToWideStr(rspLine));
    return false;
  }

  uint32_t off = 0UL;
  int lastPct = -1;
  while (off < totalLen) {
    const uint32_t step = std::min<uint32_t>(1024UL, totalLen - off);
    const uint16_t crc16 = gunkdong_crc16_ccitt(bytes + off, step);
    const std::string b64 = encodeBase64(bytes + off, step);

    std::string chunkCmd;
    chunkCmd.reserve(40U + b64.size());
    char hdr[48];
    std::snprintf(hdr, sizeof(hdr), "p4push b64 %lu %04x ",
                  static_cast<unsigned long>(off), static_cast<unsigned>(crc16));
    chunkCmd += hdr;
    chunkCmd += b64;
    chunkCmd += "\r\n";

    if (!writeLine(chunkCmd) || !waitForSerialTagLine(h, "[P4PUSH_CHUNK]", 4000U, rspLine) ||
        rspLine.find("ok=1") == std::string::npos) {
      (void)writeLine("p4push abort\r\n");
      closeAndRestoreBaud();
      outMsg = L"USB chunk transfer failed at offset " + std::to_wstring(off) + L": " +
               gunk_vtis::utf8ToWideStr(rspLine);
      return false;
    }
    off += step;
    if (onProg) {
      const int pct = 5 + static_cast<int>((static_cast<uint64_t>(off) * 85ULL) / totalLen);
      if (pct != lastPct) {
        lastPct = pct;
        wchar_t pbuf[96];
        swprintf(pbuf, 96, L"Streaming to Handheld over USB-C (%lu / %lu KB)...",
                 static_cast<unsigned long>(off / 1024UL),
                 static_cast<unsigned long>(totalLen / 1024UL));
        onProg(pct, pbuf);
      }
    }
  }

  if (onProg) onProg(94, L"Verifying Handheld Flash / SPIFFS SHA-256...");
  std::string commitCmd = "p4push commit";
  if (noReboot) commitCmd += " noreboot";
  if (dryRun)   commitCmd += " dryrun";
  commitCmd += "\r\n";

  if (!writeLine(commitCmd) || !waitForSerialTagLine(h, "[P4PUSH_COMMIT]", 35000U, rspLine) ||
      rspLine.find("ok=1") == std::string::npos) {
    closeAndRestoreBaud();
    outMsg = L"Handheld SHA-256 commit failed: " + gunk_vtis::utf8ToWideStr(rspLine);
    return false;
  }

  closeAndRestoreBaud();
  if (onProg) onProg(100, L"Handheld Verified & Updated!");
  outMsg = L"Handheld USB push verified: " + gunk_vtis::utf8ToWideStr(rspLine);
  return true;
}

inline bool pushPayloadToHandheldWifiHttp(const std::wstring &hostOrUrl,
                                          const char *kindTag,
                                          const uint8_t *bytes,
                                          uint32_t totalLen,
                                          bool noReboot,
                                          bool dryRun,
                                          const std::function<void(int, const std::wstring &)> &onProg,
                                          std::wstring &outMsg) {
  if (!validateP4PushPayload(kindTag, bytes, totalLen, outMsg)) {
    return false;
  }
  std::wstring host = hostOrUrl;
  if (host.rfind(L"http://", 0) == 0) host.erase(0, 7);
  else if (host.rfind(L"https://", 0) == 0) host.erase(0, 8);
  while (!host.empty() && (host.back() == L'/' || host.back() == L' ')) host.pop_back();
  INTERNET_PORT port = INTERNET_DEFAULT_HTTP_PORT;
  const size_t colon = host.find(L':');
  if (colon != std::wstring::npos) {
    port = static_cast<INTERNET_PORT>(_wtoi(host.substr(colon + 1U).c_str()));
    host.resize(colon);
  }
  if (host.empty()) {
    outMsg = L"Enter the Handheld Wi-Fi IP address shown on GunkDiag (e.g. 192.168.4.1).";
    return false;
  }

  const uint32_t crc32 = gunk_vtis::crc32Ieee(bytes, totalLen);
  uint8_t sha[32]{};
  gunk_vtis::sha256Compute(bytes, totalLen, sha);
  const std::wstring shaW = gunk_vtis::utf8ToWideStr(bytesToHexLower(sha, 32U));

  const wchar_t *ep = (_stricmp(kindTag, "gpack") == 0) ? L"/api/gpack_upload"
                    : (_stricmp(kindTag, "c6fw") == 0)  ? L"/api/c6fw_upload"
                                                        : L"/api/ota_p4";
  wchar_t pathBuf[320];
  swprintf(pathBuf, 320, L"%ls?bytes=%lu&crc32=%08lx&sha256=%ls&noreboot=%d&dryrun=%d",
           ep, static_cast<unsigned long>(totalLen), static_cast<unsigned long>(crc32),
           shaW.c_str(), noReboot ? 1 : 0, dryRun ? 1 : 0);

  const std::string boundary = "----GunkSuiteWifiPushBoundary300";
  const char *fname = (_stricmp(kindTag, "gpack") == 0) ? "gunk_my03_11.gpack"
                    : (_stricmp(kindTag, "c6fw") == 0)  ? "gunkdong_c6.bin"
                                                        : "GunkDiag.ino.bin";
  std::string mpHead = "--" + boundary + "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"" +
                       fname + "\"\r\nContent-Type: application/octet-stream\r\n\r\n";
  std::string mpTail = "\r\n--" + boundary + "--\r\n";
  const DWORD totalHttpBytes = static_cast<DWORD>(mpHead.size() + totalLen + mpTail.size());

  HINTERNET hSess = WinHttpOpen(L"DongleSuite93BLS/3.0.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!hSess) { outMsg = L"WinHttpOpen failed."; return false; }
  WinHttpSetTimeouts(hSess, 4000, 5000, 20000, 30000);

  HINTERNET hConn = WinHttpConnect(hSess, host.c_str(), port, 0);
  if (!hConn) { WinHttpCloseHandle(hSess); outMsg = L"WinHttpConnect failed to " + host; return false; }

  HINTERNET hReq = WinHttpOpenRequest(hConn, L"POST", pathBuf, nullptr,
                                      WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
  if (!hReq) {
    WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess);
    outMsg = L"WinHttpOpenRequest failed.";
    return false;
  }

  std::wstring ctHdr = L"Content-Type: multipart/form-data; boundary=" + gunk_vtis::utf8ToWideStr(boundary);
  BOOL ok = WinHttpSendRequest(hReq, ctHdr.c_str(), static_cast<DWORD>(-1),
                               WINHTTP_NO_REQUEST_DATA, 0, totalHttpBytes, 0);
  DWORD wr = 0;
  if (ok) ok = WinHttpWriteData(hReq, mpHead.data(), static_cast<DWORD>(mpHead.size()), &wr);

  uint32_t off = 0UL;
  while (ok && off < totalLen) {
    const DWORD step = static_cast<DWORD>(std::min<uint32_t>(16384UL, totalLen - off));
    ok = WinHttpWriteData(hReq, bytes + off, step, &wr);
    off += step;
    if (ok && onProg) {
      const int pct = 5 + static_cast<int>((static_cast<uint64_t>(off) * 85ULL) / totalLen);
      wchar_t pbuf[96];
      swprintf(pbuf, 96, L"Wi-Fi 6 High-Speed Push (%lu / %lu KB)...",
               static_cast<unsigned long>(off / 1024UL),
               static_cast<unsigned long>(totalLen / 1024UL));
      onProg(pct, pbuf);
    }
  }
  if (ok) ok = WinHttpWriteData(hReq, mpTail.data(), static_cast<DWORD>(mpTail.size()), &wr);
  if (ok) {
    if (onProg) onProg(94, L"Verifying Handheld SHA-256...");
    ok = WinHttpReceiveResponse(hReq, nullptr);
  }

  DWORD statusCode = 0, scSz = sizeof(statusCode);
  std::string body;
  if (ok) {
    WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &scSz, WINHTTP_NO_HEADER_INDEX);
    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
      std::vector<char> tmp(avail);
      DWORD rd = 0;
      if (!WinHttpReadData(hReq, tmp.data(), avail, &rd) || rd == 0) break;
      body.append(tmp.data(), rd);
    }
  }

  WinHttpCloseHandle(hReq);
  WinHttpCloseHandle(hConn);
  WinHttpCloseHandle(hSess);

  if (!ok || statusCode != 200 || body.find("\"ok\":true") == std::string::npos) {
    outMsg = L"Wi-Fi 6 push failed (HTTP " + std::to_wstring(statusCode) + L"): " +
             gunk_vtis::utf8ToWideStr(body);
    return false;
  }
  if (onProg) onProg(100, L"Handheld Wi-Fi 6 Update Complete!");
  outMsg = L"Wi-Fi 6 push verified: " + gunk_vtis::utf8ToWideStr(body);
  return true;
}

} // namespace p4_remote

// ============================================================================
// Commercial Windows App, 32-Bit SAE J2534-1/2 & Native ISO 22900-2 D-PDU Installer
// ============================================================================
namespace j2534 {

static constexpr const wchar_t *kInstallDirW           = L"C:\\ProgramData\\GunkDongle";
static constexpr const wchar_t *kRootXmlPathW          = L"C:\\ProgramData\\GunkDongle\\gunk_pdu_root.xml";
static constexpr const wchar_t *kIniPathW              = L"C:\\ProgramData\\GunkDongle\\gunkdongle.ini";
static constexpr const wchar_t *kLogPathW              = L"C:\\ProgramData\\GunkDongle\\dpdu_debug.log";
static constexpr const wchar_t *kAppVendorDirW         = L"C:\\Program Files (x86)\\Sanderson Tech";
static constexpr const wchar_t *kAppInstallDirW        = L"C:\\Program Files (x86)\\Sanderson Tech\\Gunk Dongle Suite";
static constexpr const wchar_t *kAppExePathW           = L"C:\\Program Files (x86)\\Sanderson Tech\\Gunk Dongle Suite\\GunkDongleSuite_9440.exe";

static constexpr const wchar_t *kPassThruSubkeyPrimary = L"SOFTWARE\\PassThruSupport.04.04\\Gunk Dongle";
static constexpr const wchar_t *kPassThruSubkeyLegacy  = L"SOFTWARE\\PassThruSupport.04.04\\GunkDong";
static constexpr const wchar_t *kDpduApiSubkey         = L"SOFTWARE\\D-PDU API";
static constexpr const wchar_t *kGunkBackupSubkey      = L"SOFTWARE\\SandersonTech\\GunkDongle";
static constexpr const wchar_t *kUninstallSubkey       = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\SandersonTech_GunkDongleStudio";
static constexpr const wchar_t *kUninstallSubkeyLegacy = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\GunkDongle_J2534";

inline std::wstring dpduIniPathW() { return kIniPathW; }
inline std::wstring dpduLogPathW() { return kLogPathW; }

inline void grantUsersModifyDacl(const std::wstring &dirPath) {
  PSECURITY_DESCRIPTOR pSD = nullptr;
  if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
          L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;BU)",
          SDDL_REVISION_1, &pSD, nullptr)) {
    SetFileSecurityW(dirPath.c_str(), DACL_SECURITY_INFORMATION, pSD);
    LocalFree(pSD);
  }
}

inline std::wstring resolveKnownFolderOrEnv(int csidl, const wchar_t *envVar, const wchar_t *suffix) {
  wchar_t path[MAX_PATH] = {};
  if (SUCCEEDED(SHGetFolderPathW(nullptr, csidl, nullptr, SHGFP_TYPE_CURRENT, path)) && path[0] != L'\0') {
    return std::wstring(path);
  }
  if (envVar && GetEnvironmentVariableW(envVar, path, MAX_PATH) > 0) {
    return std::wstring(path) + (suffix ? suffix : L"");
  }
  return L"";
}

inline std::wstring startMenuShortcutPathW() {
  std::wstring dir = resolveKnownFolderOrEnv(CSIDL_COMMON_PROGRAMS, L"ProgramData",
                                             L"\\Microsoft\\Windows\\Start Menu\\Programs");
  return dir.empty() ? L"" : (dir + L"\\Gunk Dongle Suite (9440).lnk");
}

inline std::wstring desktopShortcutPathW() {
  std::wstring dir = resolveKnownFolderOrEnv(CSIDL_COMMON_DESKTOPDIRECTORY, L"PUBLIC", L"\\Desktop");
  return dir.empty() ? L"" : (dir + L"\\Gunk Dongle Suite (9440).lnk");
}

inline bool createShellShortcut(const std::wstring &lnkPath, const std::wstring &targetExe,
                                const std::wstring &workDir, const std::wstring &desc) {
  if (lnkPath.empty()) return false;
  HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  IShellLinkW *psl = nullptr;
  bool ok = false;
  if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                 IID_IShellLinkW, reinterpret_cast<void **>(&psl))) && psl) {
    psl->SetPath(targetExe.c_str());
    psl->SetWorkingDirectory(workDir.c_str());
    psl->SetDescription(desc.c_str());
    psl->SetIconLocation(targetExe.c_str(), 0);
    IPersistFile *ppf = nullptr;
    if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void **>(&ppf))) && ppf) {
      ok = SUCCEEDED(ppf->Save(lnkPath.c_str(), TRUE));
      ppf->Release();
    }
    psl->Release();
  }
  if (SUCCEEDED(hrCo)) {
    CoUninitialize();
  }
  return ok;
}

inline int sanitizeKlinePinVal(int v, int defVal) {
  return (v == 7 || v == 8 || v == 78) ? v : defVal;
}

inline std::string normalizeFastInitPins(const std::string &raw) {
  std::string s = raw;
  std::replace(s.begin(), s.end(), ',', ' ');
  std::istringstream in(s);
  std::vector<std::pair<unsigned, int>> entries;
  for (std::string tok; in >> tok;) {
    unsigned addr = 0;
    int pin = 0;
    if (sscanf(tok.c_str(), "%x:%d", &addr, &pin) == 2 &&
        addr < 0x100U && (pin == 7 || pin == 8 || pin == 78)) {
      bool updated = false;
      for (auto &kv : entries) {
        if (kv.first == addr) { kv.second = pin; updated = true; break; }
      }
      if (!updated) entries.push_back({addr, pin});
    }
  }
  std::sort(entries.begin(), entries.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
  std::string out;
  char b[16];
  for (const auto &kv : entries) {
    snprintf(b, sizeof(b), "%s%02X:%d", out.empty() ? "" : " ", kv.first, kv.second);
    out += b;
  }
  return out;
}

inline void applyProfilePreset(GunkDpduConfig &cfg, int profileIdx) {
  cfg.profile = std::clamp(profileIdx, 0, 3);
  if (cfg.profile == KLINE_PROF_CAN_ONLY) {
    cfg.pin7              = 7;
    cfg.pin8              = 8;
    cfg.pin7and8          = 7;
    cfg.fast_init_pins    = "24:8 28:8 70:8";
    cfg.kline_reg_enabled = false;
  } else if (cfg.profile == KLINE_PROF_DUAL_AUTOSWITCH) {
    cfg.pin7              = 7;
    cfg.pin8              = 8;
    cfg.pin7and8          = 7;
    cfg.fast_init_pins    = "24:8 28:8 70:8";
    cfg.kline_reg_enabled = true;
  } else if (cfg.profile == KLINE_PROF_BRIDGED_78) {
    cfg.pin7              = 7;
    cfg.pin8              = 7;
    cfg.pin7and8          = 7;
    cfg.fast_init_pins    = "";
    cfg.kline_reg_enabled = true;
  } else {
    cfg.kline_reg_enabled = true;
    cfg.fast_init_pins    = normalizeFastInitPins(cfg.fast_init_pins);
  }
}

inline GunkDpduConfig loadDpduConfig() {
  GunkDpduConfig cfg;
  applyProfilePreset(cfg, KLINE_PROF_DUAL_AUTOSWITCH); // Out-of-the-box default = Profile #2!

  std::string iniA = wideToUtf8(dpduIniPathW());
  if (GetFileAttributesA(iniA.c_str()) == INVALID_FILE_ATTRIBUTES) {
    return cfg;
  }

  cfg.pin7     = sanitizeKlinePinVal(GetPrivateProfileIntA("kline", "Pin7", 7, iniA.c_str()), 7);
  cfg.pin8     = sanitizeKlinePinVal(GetPrivateProfileIntA("kline", "Pin8", 8, iniA.c_str()), 8);
  cfg.pin7and8 = sanitizeKlinePinVal(GetPrivateProfileIntA("kline", "Pin7and8", 7, iniA.c_str()), 7);
  char fbuf[512] = {};
  GetPrivateProfileStringA("kline", "FastInitPins", "24:8 28:8 70:8", fbuf, sizeof(fbuf), iniA.c_str());
  cfg.fast_init_pins = normalizeFastInitPins(fbuf);
  cfg.write_log      = GetPrivateProfileIntA("settings", "Log", 0, iniA.c_str()) != 0;

  int savedProf = GetPrivateProfileIntA("adapter", "Profile", -1, iniA.c_str());
  if (savedProf >= 0 && savedProf <= 3) {
    cfg.profile           = savedProf;
    cfg.kline_reg_enabled = (savedProf != KLINE_PROF_CAN_ONLY);
  } else {
    if (cfg.pin7 == 7 && cfg.pin8 == 7 && cfg.pin7and8 == 7 && cfg.fast_init_pins.empty()) {
      cfg.profile = KLINE_PROF_BRIDGED_78;
    } else if (cfg.pin7 == 7 && cfg.pin8 == 8 && cfg.pin7and8 == 7 && cfg.fast_init_pins == "24:8 28:8 70:8") {
      cfg.profile = KLINE_PROF_DUAL_AUTOSWITCH;
    } else {
      cfg.profile = KLINE_PROF_CUSTOM;
    }
    cfg.kline_reg_enabled = (cfg.profile != KLINE_PROF_CAN_ONLY);
  }
  return cfg;
}

inline bool saveDpduConfig(const GunkDpduConfig &inCfg) {
  CreateDirectoryW(kInstallDirW, nullptr);
  GunkDpduConfig cfg = inCfg;
  cfg.pin7           = sanitizeKlinePinVal(cfg.pin7, 7);
  cfg.pin8           = sanitizeKlinePinVal(cfg.pin8, 8);
  cfg.pin7and8       = sanitizeKlinePinVal(cfg.pin7and8, 7);
  cfg.fast_init_pins = normalizeFastInitPins(cfg.fast_init_pins);

  std::string iniA = wideToUtf8(dpduIniPathW());
  const char *f = iniA.c_str();
  return WritePrivateProfileStringA("adapter",  "Name",          "Gunk Dongle", f) &&
         WritePrivateProfileStringA("adapter",  "Profile",       std::to_string(cfg.profile).c_str(), f) &&
         WritePrivateProfileStringA("adapter",  "KlineRegistry", cfg.kline_reg_enabled ? "1" : "0", f) &&
         WritePrivateProfileStringA("settings", "Log",           cfg.write_log ? "1" : "0", f) &&
         WritePrivateProfileStringA("kline",    "Pin7",          std::to_string(cfg.pin7).c_str(), f) &&
         WritePrivateProfileStringA("kline",    "Pin8",          std::to_string(cfg.pin8).c_str(), f) &&
         WritePrivateProfileStringA("kline",    "Pin7and8",      std::to_string(cfg.pin7and8).c_str(), f) &&
         WritePrivateProfileStringA("kline",    "FastInitPins",  cfg.fast_init_pins.c_str(), f);
}

inline bool isProcessElevated() {
  BOOL isAdmin = FALSE;
  PSID adminGroup = nullptr;
  SID_IDENTIFIER_AUTHORITY ntAuth = SECURITY_NT_AUTHORITY;
  if (AllocateAndInitializeSid(&ntAuth, 2, SECURITY_BUILTIN_DOMAIN_RID,
                               DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &adminGroup)) {
    CheckTokenMembership(nullptr, adminGroup, &isAdmin);
    FreeSid(adminGroup);
  }
  return isAdmin != FALSE;
}

inline std::wstring readPeFileVersion(const std::wstring &filePath) {
  DWORD dummy = 0;
  DWORD sz = GetFileVersionInfoSizeW(filePath.c_str(), &dummy);
  if (sz == 0) return L"2.1.0.0";
  std::vector<BYTE> data(sz);
  if (!GetFileVersionInfoW(filePath.c_str(), 0, sz, data.data())) return L"2.1.0.0";
  VS_FIXEDFILEINFO *ffi = nullptr;
  UINT ffiLen = 0;
  if (VerQueryValueW(data.data(), L"\\", reinterpret_cast<LPVOID *>(&ffi), &ffiLen) &&
      ffi && ffiLen >= sizeof(VS_FIXEDFILEINFO)) {
    wchar_t vbuf[48];
    swprintf(vbuf, 48, L"%u.%u.%u.%u",
             (unsigned)HIWORD(ffi->dwFileVersionMS),
             (unsigned)LOWORD(ffi->dwFileVersionMS),
             (unsigned)HIWORD(ffi->dwFileVersionLS),
             (unsigned)LOWORD(ffi->dwFileVersionLS));
    return vbuf;
  }
  return L"2.1.0.0";
}

inline std::wstring regReadSz32(const wchar_t *subkey, const wchar_t *valName) {
  HKEY hk = nullptr;
  std::wstring out;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, subkey, 0, KEY_READ | KEY_WOW64_32KEY, &hk) == ERROR_SUCCESS) {
    wchar_t buf[1024] = {};
    DWORD type = 0, cb = sizeof(buf) - sizeof(wchar_t);
    if (RegQueryValueExW(hk, valName, nullptr, &type, (LPBYTE)buf, &cb) == ERROR_SUCCESS &&
        type == REG_SZ && buf[0] != L'\0') {
      out = buf;
    }
    RegCloseKey(hk);
  }
  return out;
}

inline bool regWriteSz32(const wchar_t *subkey, const wchar_t *valName, const std::wstring &val) {
  HKEY hk = nullptr;
  if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, subkey, 0, nullptr, 0,
                      KEY_WRITE | KEY_WOW64_32KEY, nullptr, &hk, nullptr) != ERROR_SUCCESS) {
    return false;
  }
  bool ok = RegSetValueExW(hk, valName, 0, REG_SZ, (const BYTE *)val.c_str(),
                           (DWORD)((val.size() + 1U) * sizeof(wchar_t))) == ERROR_SUCCESS;
  RegCloseKey(hk);
  return ok;
}

inline J2534Status queryStatus() {
  J2534Status st;
  st.app_exe_path  = kAppExePathW;
  st.app_installed = (GetFileAttributesW(kAppExePathW) != INVALID_FILE_ATTRIBUTES);

  HKEY hk = nullptr;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kPassThruSubkeyPrimary, 0,
                    KEY_READ | KEY_WOW64_32KEY, &hk) == ERROR_SUCCESS) {
    wchar_t buf[MAX_PATH] = {};
    DWORD type = 0, cb = sizeof(buf) - sizeof(wchar_t);
    if (RegQueryValueExW(hk, L"FunctionLibrary", nullptr, &type, (LPBYTE)buf, &cb) == ERROR_SUCCESS &&
        type == REG_SZ && wcslen(buf) > 0) {
      st.registered  = true;
      st.dll_path    = buf;
      st.dll_exists  = (GetFileAttributesW(buf) != INVALID_FILE_ATTRIBUTES);
      st.dll_version = st.dll_exists ? readPeFileVersion(buf) : L"MISSING ON DISK";
    }
    wchar_t cbuf[64] = {};
    cb = sizeof(cbuf) - sizeof(wchar_t);
    if (RegQueryValueExW(hk, L"ComPort", nullptr, &type, (LPBYTE)cbuf, &cb) == ERROR_SUCCESS &&
        type == REG_SZ && wcslen(cbuf) > 0) {
      st.com_port = cbuf;
    }
    DWORD kDw = 1, dwSz = sizeof(kDw);
    if (RegQueryValueExW(hk, L"ISO14230", nullptr, &type, (LPBYTE)&kDw, &dwSz) == ERROR_SUCCESS &&
        type == REG_DWORD) {
      st.kline_reg_enabled = (kDw != 0);
    }
    RegCloseKey(hk);
  }

  st.dpdu_root_path   = regReadSz32(kDpduApiSubkey, L"Root File");
  st.dpdu_registered  = (_wcsicmp(st.dpdu_root_path.c_str(), kRootXmlPathW) == 0);
  st.dpdu_root_exists = !st.dpdu_root_path.empty() &&
                        (GetFileAttributesW(st.dpdu_root_path.c_str()) != INVALID_FILE_ATTRIBUTES);

  st.mdi_backup_path    = regReadSz32(kGunkBackupSubkey, L"PrevDpduRootFile");
  st.mdi_backup_present = !st.mdi_backup_path.empty();
  return st;
}

inline bool extractResourceToFile(WORD resId, const std::wstring &dstPath) {
  HMODULE hMod = GetModuleHandleW(nullptr);
  HRSRC hRes = FindResourceW(hMod, MAKEINTRESOURCEW(resId), RT_RCDATA);
  if (!hRes) return false;
  DWORD sz = SizeofResource(hMod, hRes);
  HGLOBAL hGlob = LoadResource(hMod, hRes);
  const void *pData = hGlob ? LockResource(hGlob) : nullptr;
  if (!pData || sz == 0) return false;

  HANDLE hf = CreateFileW(dstPath.c_str(), GENERIC_WRITE, 0, nullptr,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  DWORD wr = 0;
  bool ok = WriteFile(hf, pData, sz, &wr, nullptr) && (wr == sz);
  CloseHandle(hf);
  return ok;
}

inline bool writeAsciiFile(const std::wstring &dstPath, const std::string &content) {
  HANDLE hf = CreateFileW(dstPath.c_str(), GENERIC_WRITE, 0, nullptr,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  DWORD wr = 0;
  bool ok = WriteFile(hf, content.data(), (DWORD)content.size(), &wr, nullptr) &&
            (wr == (DWORD)content.size());
  CloseHandle(hf);
  return ok;
}

inline bool installElevatedNow(const std::wstring &comPortOverride, std::wstring *outMsg = nullptr) {
  // 1. Create C:\ProgramData\GunkDongle\ with Users write/modify ACL & default gunkdongle.ini
  std::wstring installDir(kInstallDirW);
  CreateDirectoryW(installDir.c_str(), nullptr);
  grantUsersModifyDacl(installDir);

  GunkDpduConfig dpduCfg = loadDpduConfig();
  saveDpduConfig(dpduCfg);

  // 2. Install GunkDongleStudio.exe into C:\Program Files (x86)\Sanderson Tech\Gunk Dongle Studio
  CreateDirectoryW(kAppVendorDirW, nullptr);
  CreateDirectoryW(kAppInstallDirW, nullptr);
  std::wstring appExeDst(kAppExePathW);

  wchar_t selfPath[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
  std::wstring selfDir(selfPath);
  size_t slash = selfDir.find_last_of(L"\\/");
  std::wstring sidecarJ2534 = (slash != std::wstring::npos)
                                  ? (selfDir.substr(0, slash + 1) + L"GunkDongleJ2534.dll")
                                  : L"";
  std::wstring sidecarDpdu  = (slash != std::wstring::npos)
                                  ? (selfDir.substr(0, slash + 1) + L"GunkDongleDPDU.dll")
                                  : L"";

  // If running from GunkDongleSetup_v2.1.0.exe, extract embedded asInvoker GunkDongleStudio.exe;
  // otherwise copy selfPath directly when not already running from kAppExePathW.
  if (!extractResourceToFile(IDR_STUDIO_EXE, appExeDst)) {
    if (_wcsicmp(selfPath, appExeDst.c_str()) != 0) {
      if (!CopyFileW(selfPath, appExeDst.c_str(), FALSE) &&
          GetFileAttributesW(appExeDst.c_str()) == INVALID_FILE_ATTRIBUTES) {
        if (outMsg) *outMsg = L"Failed to install GunkDongleStudio.exe to Program Files (x86) (close running Studio first).";
        return false;
      }
    }
  }

  // 3. Extract 32-bit GunkDongleJ2534.dll, GunkDongleDPDU.dll, GunkDongleJ2534Probe32.exe, and gunk_pdu_root.xml (43 chars)
  std::wstring j2534DllPath = installDir + L"\\GunkDongleJ2534.dll";
  std::wstring dpduDllPath  = installDir + L"\\GunkDongleDPDU.dll";
  std::wstring rootXmlPath  = kRootXmlPathW;
  std::wstring probeDstPath = installDir + L"\\GunkDongleJ2534Probe32.exe";

  // Clean up any obsolete legacy root xml file if present
  DeleteFileW((installDir + L"\\pdu_api_root.xml").c_str());

  bool wroteJ2534 = extractResourceToFile(IDR_J2534_DLL, j2534DllPath);
  if (!wroteJ2534 && !sidecarJ2534.empty() && GetFileAttributesW(sidecarJ2534.c_str()) != INVALID_FILE_ATTRIBUTES) {
    wroteJ2534 = CopyFileW(sidecarJ2534.c_str(), j2534DllPath.c_str(), FALSE) != FALSE;
  }
  if (!wroteJ2534) {
    if (outMsg) *outMsg = L"Failed to write C:\\ProgramData\\GunkDongle\\GunkDongleJ2534.dll (is a 32-bit diagnostic client running?).";
    return false;
  }

  bool wroteDpdu = extractResourceToFile(IDR_DPDU_DLL, dpduDllPath);
  if (!wroteDpdu && !sidecarDpdu.empty() && GetFileAttributesW(sidecarDpdu.c_str()) != INVALID_FILE_ATTRIBUTES) {
    wroteDpdu = CopyFileW(sidecarDpdu.c_str(), dpduDllPath.c_str(), FALSE) != FALSE;
  }
  if (!wroteDpdu) {
    if (outMsg) *outMsg = L"Failed to write C:\\ProgramData\\GunkDongle\\GunkDongleDPDU.dll (is a 32-bit diagnostic client running?).";
    return false;
  }

  (void)extractResourceToFile(IDR_J2534_PROBE32, probeDstPath);

  const std::string rootXml =
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\r\n"
      "<MVCI_PDU_API_ROOT MVCI_PART2_STANDARD_VERSION=\"2.2.0\">\r\n"
      "  <MVCI_PDU_API>\r\n"
      "    <SHORT_NAME>GUNKDONGLE_DPDU</SHORT_NAME>\r\n"
      "    <DESCRIPTION>Gunk Dongle Native ISO 22900-2 D-PDU API Driver</DESCRIPTION>\r\n"
      "    <SUPPLIER_NAME>Sanderson Tech LLC</SUPPLIER_NAME>\r\n"
      "    <LIBRARY_FILE URI=\"file:///C:/ProgramData/GunkDongle/GunkDongleDPDU.dll\"/>\r\n"
      "  </MVCI_PDU_API>\r\n"
      "</MVCI_PDU_API_ROOT>\r\n";
  if (!writeAsciiFile(rootXmlPath, rootXml)) {
    if (outMsg) *outMsg = L"Failed to write C:\\ProgramData\\GunkDongle\\gunk_pdu_root.xml.";
    return false;
  }

  // 4. Register 32-bit SAE J2534-1/2 under HKLM\SOFTWARE\WOW6432Node\PassThruSupport.04.04\Gunk Dongle
  RegDeleteKeyExW(HKEY_LOCAL_MACHINE, kPassThruSubkeyLegacy, KEY_WOW64_32KEY, 0);
  HKEY hk = nullptr;
  if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, kPassThruSubkeyPrimary, 0, nullptr, 0,
                      KEY_WRITE | KEY_WOW64_32KEY, nullptr, &hk, nullptr) != ERROR_SUCCESS) {
    if (outMsg) *outMsg = L"Failed to open HKLM\\Software\\WOW6432Node\\PassThruSupport.04.04\\Gunk Dongle.";
    return false;
  }

  auto setSz = [&](const wchar_t *name, const std::wstring &val) {
    RegSetValueExW(hk, name, 0, REG_SZ, (const BYTE *)val.c_str(),
                   (DWORD)((val.size() + 1U) * sizeof(wchar_t)));
  };
  auto setDw = [&](const wchar_t *name, DWORD val) {
    RegSetValueExW(hk, name, 0, REG_DWORD, (const BYTE *)&val, sizeof(DWORD));
  };

  const std::wstring comVal = comPortOverride.empty() ? L"AUTO" : comPortOverride;
  const DWORD klineDw = dpduCfg.kline_reg_enabled ? 1UL : 0UL;
  setSz(L"Name",              L"Gunk Dongle");
  setSz(L"Vendor",            L"Sanderson Tech LLC");
  setSz(L"FunctionLibrary",   j2534DllPath);
  setSz(L"ConfigApplication", appExeDst);
  setSz(L"ComPort",           comVal);
  setDw(L"CAN",               1);
  setDw(L"ISO15765",          1);
  setDw(L"CAN_PS",            1);
  setDw(L"SW_CAN_PS",         1);
  setDw(L"SW_ISO15765_PS",    1);
  setDw(L"ISO9141",           klineDw);
  setDw(L"ISO14230",          klineDw);
  setDw(L"ISO9141_PS",        klineDw);
  setDw(L"ISO14230_PS",       klineDw);
  setDw(L"PS_J1850VPW",       0);
  setDw(L"J1850VPW",          0);
  setDw(L"J1850PWM",          0);
  RegCloseKey(hk);

  // 5. Back up any existing GM MDI D-PDU API Root File and register C:\ProgramData\GunkDongle\gunk_pdu_root.xml (43 chars)
  std::wstring curRoot = regReadSz32(kDpduApiSubkey, L"Root File");
  std::wstring existingBackup = regReadSz32(kGunkBackupSubkey, L"PrevDpduRootFile");
  if (_wcsicmp(curRoot.c_str(), rootXmlPath.c_str()) != 0) {
    bool isPrevGunk = (StrStrIW(curRoot.c_str(), L"GunkDongle\\") != nullptr);
    if (!isPrevGunk) {
      regWriteSz32(kGunkBackupSubkey, L"PrevDpduRootFile", curRoot);
    } else if (existingBackup.empty()) {
      regWriteSz32(kGunkBackupSubkey, L"PrevDpduRootFile", L"");
    }
  }
  if (!regWriteSz32(kDpduApiSubkey, L"Root File", rootXmlPath)) {
    if (outMsg) *outMsg = L"Failed to write HKLM\\Software\\WOW6432Node\\D-PDU API\\Root File.";
    return false;
  }

  // 6. Create Start Menu and Desktop shortcuts
  createShellShortcut(startMenuShortcutPathW(), appExeDst, kAppInstallDirW,
                      L"Gunk Dongle Suite (9440 & 9460 Edition) v3.0.0 - Companion App, SAE J2534 & ISO 22900-2 D-PDU Manager");
  createShellShortcut(desktopShortcutPathW(), appExeDst, kAppInstallDirW,
                      L"Gunk Dongle Suite (9440 & 9460 Edition) v3.0.0 - Companion App, SAE J2534 & ISO 22900-2 D-PDU Manager");

  // 7. Register in Windows Installed Apps (Add/Remove Programs)
  RegDeleteKeyExW(HKEY_LOCAL_MACHINE, kUninstallSubkeyLegacy, KEY_WOW64_32KEY, 0);
  HKEY hUn = nullptr;
  if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, kUninstallSubkey, 0, nullptr, 0,
                      KEY_WRITE | KEY_WOW64_32KEY, nullptr, &hUn, nullptr) == ERROR_SUCCESS) {
    auto setUnSz = [&](const wchar_t *nm, const std::wstring &v) {
      RegSetValueExW(hUn, nm, 0, REG_SZ, (const BYTE *)v.c_str(),
                     (DWORD)((v.size() + 1U) * sizeof(wchar_t)));
    };
    auto setUnDw = [&](const wchar_t *nm, DWORD v) {
      RegSetValueExW(hUn, nm, 0, REG_DWORD, (const BYTE *)&v, sizeof(DWORD));
    };
    setUnSz(L"DisplayName",     L"Gunk Dongle Suite & SAE J2534 / ISO 22900-2 Drivers v3.0.0");
    setUnSz(L"Publisher",       L"Sanderson Tech LLC");
    setUnSz(L"DisplayVersion",  L"3.0.0");
    setUnSz(L"DisplayIcon",     appExeDst + L",0");
    setUnSz(L"InstallLocation", kAppInstallDirW);
    setUnSz(L"UninstallString", L"\"" + appExeDst + L"\" /uninstall");
    setUnSz(L"QuietUninstallString", L"\"" + appExeDst + L"\" /uninstall");
    setUnDw(L"EstimatedSize",   4800UL);
    setUnDw(L"NoModify",        1UL);
    setUnDw(L"NoRepair",        1UL);
    RegCloseKey(hUn);
  }

  if (outMsg) {
    *outMsg = L"Installed Gunk Dongle Suite (Program Files x86 + Shortcuts) + J2534 + ISO 22900-2 MVCI D-PDU (GunkDongleDPDU.dll).";
  }
  return true;
}

inline bool uninstallElevatedNow(std::wstring *outMsg = nullptr) {
  // 1. Remove Start Menu & Desktop shortcuts
  std::wstring smLnk = startMenuShortcutPathW();
  std::wstring dtLnk = desktopShortcutPathW();
  if (!smLnk.empty()) DeleteFileW(smLnk.c_str());
  if (!dtLnk.empty()) DeleteFileW(dtLnk.c_str());

  // 2. Remove J2534 PassThruSupport.04.04 & Windows Installed Apps entries
  LONG r1 = RegDeleteKeyExW(HKEY_LOCAL_MACHINE, kPassThruSubkeyPrimary, KEY_WOW64_32KEY, 0);
  RegDeleteKeyExW(HKEY_LOCAL_MACHINE, kPassThruSubkeyLegacy, KEY_WOW64_32KEY, 0);
  RegDeleteKeyExW(HKEY_LOCAL_MACHINE, kUninstallSubkey, KEY_WOW64_32KEY, 0);
  RegDeleteKeyExW(HKEY_LOCAL_MACHINE, kUninstallSubkeyLegacy, KEY_WOW64_32KEY, 0);
  if (r1 != ERROR_SUCCESS && r1 != ERROR_FILE_NOT_FOUND) {
    if (outMsg) *outMsg = L"Failed to remove J2534 registry key (Administrator rights required).";
    return false;
  }

  // 3. Restore any backed-up GM MDI D-PDU API Root File cleanly
  std::wstring prevRoot = regReadSz32(kGunkBackupSubkey, L"PrevDpduRootFile");
  std::wstring curRoot  = regReadSz32(kDpduApiSubkey, L"Root File");
  if (_wcsicmp(curRoot.c_str(), kRootXmlPathW) == 0 || StrStrIW(curRoot.c_str(), L"GunkDongle\\") != nullptr) {
    if (!prevRoot.empty()) {
      regWriteSz32(kDpduApiSubkey, L"Root File", prevRoot);
    } else {
      HKEY hDp = nullptr;
      if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kDpduApiSubkey, 0,
                        KEY_SET_VALUE | KEY_WOW64_32KEY, &hDp) == ERROR_SUCCESS) {
        RegDeleteValueW(hDp, L"Root File");
        RegCloseKey(hDp);
      }
    }
  }
  RegDeleteKeyExW(HKEY_LOCAL_MACHINE, kGunkBackupSubkey, KEY_WOW64_32KEY, 0);

  // 4. Clean up C:\ProgramData\GunkDongle driver files
  std::wstring dir(kInstallDirW);
  DeleteFileW((dir + L"\\gunk_pdu_root.xml").c_str());
  DeleteFileW((dir + L"\\pdu_api_root.xml").c_str());
  DeleteFileW((dir + L"\\GunkDongleDPDU.dll").c_str());
  DeleteFileW((dir + L"\\GunkDongleJ2534.dll").c_str());
  DeleteFileW((dir + L"\\GunkDongleJ2534Probe32.exe").c_str());
  DeleteFileW((dir + L"\\gunkdongle.ini").c_str());
  DeleteFileW((dir + L"\\dpdu_debug.log").c_str());
  DeleteFileW((dir + L"\\GunkDongleStudio.exe").c_str());
  RemoveDirectoryW(dir.c_str());

  // 5. Remove C:\Program Files (x86)\Sanderson Tech\Gunk Dongle Studio\GunkDongleStudio.exe
  wchar_t selfPath[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
  if (_wcsicmp(selfPath, kAppExePathW) == 0) {
    std::wstring cmd = L"/c ping 127.0.0.1 -n 2 > nul & del /f /q \"" + std::wstring(kAppExePathW) +
                       L"\" & rmdir \"" + std::wstring(kAppInstallDirW) +
                       L"\" & rmdir \"" + std::wstring(kAppVendorDirW) + L"\"";
    ShellExecuteW(nullptr, L"open", L"cmd.exe", cmd.c_str(), nullptr, SW_HIDE);
  } else {
    DeleteFileW(kAppExePathW);
    RemoveDirectoryW(kAppInstallDirW);
    RemoveDirectoryW(kAppVendorDirW);
  }

  if (outMsg) {
    *outMsg = prevRoot.empty()
                  ? L"Uninstalled Gunk Dongle Suite, shortcuts, J2534 & ISO 22900-2 D-PDU drivers cleanly."
                  : (L"Uninstalled Gunk Dongle Suite and restored previous D-PDU Root File: " + prevRoot);
  }
  return true;
}

inline bool runWithUacIfNeeded(HWND hwndParent, bool installAction, const std::wstring &comPortOverride,
                               std::wstring &outMsg) {
  if (isProcessElevated()) {
    return installAction ? installElevatedNow(comPortOverride, &outMsg)
                         : uninstallElevatedNow(&outMsg);
  }

  wchar_t selfPath[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
  std::wstring args = installAction
                          ? (L"--j2534-install \"" + (comPortOverride.empty() ? L"AUTO" : comPortOverride) + L"\"")
                          : L"--j2534-uninstall";

  SHELLEXECUTEINFOW sei = {};
  sei.cbSize       = sizeof(sei);
  sei.fMask        = SEE_MASK_NOCLOSEPROCESS;
  sei.hwnd         = hwndParent;
  sei.lpVerb       = L"runas";
  sei.lpFile       = selfPath;
  sei.lpParameters = args.c_str();
  sei.nShow        = SW_SHOWNORMAL;

  if (!ShellExecuteExW(&sei)) {
    outMsg = L"UAC elevation cancelled or declined.";
    return false;
  }
  if (sei.hProcess) {
    WaitForSingleObject(sei.hProcess, 25000);
    DWORD exitCode = 1;
    GetExitCodeProcess(sei.hProcess, &exitCode);
    CloseHandle(sei.hProcess);
    if (exitCode == 0) {
      outMsg = installAction
                   ? L"Installed Gunk Dongle Suite (Program Files x86 + Shortcuts) + 32-bit J2534 & ISO 22900-2 MVCI D-PDU."
                   : L"Uninstalled Gunk Dongle Suite, J2534 & ISO 22900-2 D-PDU cleanly (restored any prior GM MDI setup).";
      return true;
    }
  }
  outMsg = L"Elevated installer helper returned an error.";
  return false;
}

// Execute the real 32-bit GunkDongleJ2534Probe32.exe subprocess testing BOTH J2534 & GunkDongleDPDU.dll
inline J2534ProbeResult runLiveProbe32(const std::wstring &comPort, bool preferEmbeddedDll = false) {
  J2534ProbeResult res;
  res.ran = true;

  wchar_t tmpRoot[MAX_PATH] = {};
  if (!GetTempPathW(MAX_PATH, tmpRoot)) {
    res.verdict = L"FAIL \u2014 COULD NOT RESOLVE WINDOWS TEMP DIRECTORY";
    return res;
  }
  wchar_t probeDirBuf[MAX_PATH] = {};
  swprintf(probeDirBuf, MAX_PATH, L"%lsGunkDongleJ2534Probe_%lu", tmpRoot, GetCurrentProcessId());
  std::wstring probeDir(probeDirBuf);
  CreateDirectoryW(probeDir.c_str(), nullptr);

  std::wstring probeExe     = probeDir + L"\\GunkDongleJ2534Probe32.exe";
  std::wstring fallbackDll  = probeDir + L"\\GunkDongleJ2534.dll";
  std::wstring fallbackDpdu = probeDir + L"\\GunkDongleDPDU.dll";

  if (!extractResourceToFile(IDR_J2534_PROBE32, probeExe) ||
      !extractResourceToFile(IDR_J2534_DLL, fallbackDll) ||
      !extractResourceToFile(IDR_DPDU_DLL, fallbackDpdu)) {
    res.lines.push_back(L"[FAIL] Failed extracting embedded 32-bit J2534 / GunkDongleDPDU self-test binaries.");
    res.verdict = L"FAIL \u2014 EMBEDDED 32-BIT PROBE EXTRACTION FAILED";
    return res;
  }

  SECURITY_ATTRIBUTES sa = {};
  sa.nLength        = sizeof(sa);
  sa.bInheritHandle = TRUE;

  HANDLE hRead = nullptr, hWrite = nullptr;
  if (!CreatePipe(&hRead, &hWrite, &sa, 0)) {
    res.verdict = L"FAIL \u2014 PIPE CREATION ERROR";
    return res;
  }
  SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

  std::wstring cmdLine = L"\"" + probeExe + L"\" --com \"" +
                         (comPort.empty() ? L"AUTO" : comPort) +
                         (preferEmbeddedDll ? (L"\" --force-dll \"" + fallbackDll + L"\"")
                                            : (L"\" --fallback-dll \"" + fallbackDll + L"\"")) +
                         L" --fallback-dpdu \"" + fallbackDpdu + L"\"";
  std::vector<wchar_t> cmdMutable(cmdLine.begin(), cmdLine.end());
  cmdMutable.push_back(L'\0');

  STARTUPINFOW si = {};
  si.cb          = sizeof(si);
  si.dwFlags     = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  si.hStdOutput  = hWrite;
  si.hStdError   = hWrite;
  si.hStdInput   = GetStdHandle(STD_INPUT_HANDLE);

  PROCESS_INFORMATION pi = {};
  BOOL started = CreateProcessW(probeExe.c_str(), cmdMutable.data(), nullptr, nullptr,
                                TRUE, CREATE_NO_WINDOW, nullptr, probeDir.c_str(), &si, &pi);
  CloseHandle(hWrite);

  std::string rawOut;
  if (started) {
    char buf[512];
    DWORD got = 0;
    while (ReadFile(hRead, buf, sizeof(buf), &got, nullptr) && got > 0) {
      rawOut.append(buf, got);
    }
    WaitForSingleObject(pi.hProcess, 15000);
    DWORD exitCode = 99;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    res.passed       = (exitCode == 0 || exitCode == 10);
    res.vehicle_live = (exitCode == 0);
  } else {
    res.lines.push_back(L"[FAIL] Could not launch 32-bit GunkDongleJ2534Probe32.exe.");
  }
  CloseHandle(hRead);

  DeleteFileW(probeExe.c_str());
  DeleteFileW(fallbackDll.c_str());
  DeleteFileW(fallbackDpdu.c_str());
  RemoveDirectoryW(probeDir.c_str());

  std::wstring customVerdict;
  std::istringstream iss(rawOut);
  std::string line;
  while (std::getline(iss, line)) {
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
    if (!line.empty()) {
      if (line.rfind("[VERDICT] ", 0) == 0) {
        customVerdict = utf8ToWide(line.c_str() + 10);
      } else {
        res.lines.push_back(utf8ToWide(line.c_str()));
      }
    }
  }

  if (!customVerdict.empty()) {
    res.verdict = customVerdict;
  } else if (res.passed) {
    res.verdict = L"J2534 + ISO 22900-2 MVCI D-PDU: PASS";
  } else {
    res.verdict = L"FAIL \u2014 32-BIT J2534 / ISO 22900-2 D-PDU SELF-TEST FAILED";
  }
  return res;
}

} // namespace j2534

// ============================================================================
// Zero-Dependency Native C++ ESP32-C6 ROM SLIP .bin Firmware Updater
// ============================================================================
namespace c6_flasher {

static constexpr uint8_t  ESP_CMD_FLASH_BEGIN    = 0x02U;
static constexpr uint8_t  ESP_CMD_FLASH_DATA     = 0x03U;
static constexpr uint8_t  ESP_CMD_SYNC           = 0x08U;
static constexpr uint8_t  ESP_CMD_SPI_SET_PARAMS = 0x0BU;
static constexpr uint8_t  ESP_CMD_SPI_ATTACH     = 0x0DU;
static constexpr uint32_t FLASH_BLOCK_SIZE       = 1024U;
static constexpr uint16_t ESP32C6_CHIP_ID        = 13U;

inline HANDLE openFlasherSerial(const std::wstring &comPort) {
  std::wstring path = L"\\\\.\\" + comPort;
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                         OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return INVALID_HANDLE_VALUE;

  SetupComm(h, 32768, 32768);
  DCB dcb = {};
  dcb.DCBlength = sizeof(dcb);
  if (GetCommState(h, &dcb)) {
    dcb.BaudRate    = 115200;
    dcb.ByteSize    = 8;
    dcb.Parity      = NOPARITY;
    dcb.StopBits    = ONESTOPBIT;
    dcb.fBinary     = TRUE;
    dcb.fDtrControl = DTR_CONTROL_DISABLE;
    dcb.fRtsControl = RTS_CONTROL_DISABLE;
    SetCommState(h, &dcb);
  }
  COMMTIMEOUTS to = {};
  to.ReadIntervalTimeout         = MAXDWORD;
  to.ReadTotalTimeoutMultiplier  = MAXDWORD;
  to.ReadTotalTimeoutConstant    = 5;
  to.WriteTotalTimeoutMultiplier = 0;
  to.WriteTotalTimeoutConstant   = 500;
  SetCommTimeouts(h, &to);
  PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR);
  return h;
}

inline void usbJtagEnterRomBootloader(HANDLE h) {
  EscapeCommFunction(h, CLRRTS);
  EscapeCommFunction(h, CLRDTR);
  EscapeCommFunction(h, CLRDTR);
  Sleep(100);
  EscapeCommFunction(h, SETDTR);
  EscapeCommFunction(h, CLRRTS);
  EscapeCommFunction(h, SETDTR);
  Sleep(100);
  EscapeCommFunction(h, SETRTS);
  EscapeCommFunction(h, SETDTR);
  EscapeCommFunction(h, CLRDTR);
  EscapeCommFunction(h, SETRTS);
  EscapeCommFunction(h, CLRDTR);
  Sleep(100);
  EscapeCommFunction(h, CLRDTR);
  EscapeCommFunction(h, CLRRTS);
  EscapeCommFunction(h, CLRDTR);
  Sleep(90);
  PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR);
}

inline void usbJtagHardResetToApp(HANDLE h) {
  EscapeCommFunction(h, SETRTS);
  EscapeCommFunction(h, CLRDTR);
  Sleep(200);
  EscapeCommFunction(h, CLRRTS);
  EscapeCommFunction(h, CLRDTR);
  Sleep(250);
}

inline bool slipWritePacket(HANDLE h, const uint8_t *raw, size_t len) {
  std::vector<uint8_t> out;
  out.reserve(len + 32U);
  out.push_back(0xC0U);
  for (size_t i = 0; i < len; ++i) {
    const uint8_t b = raw[i];
    if (b == 0xC0U) {
      out.push_back(0xDBU);
      out.push_back(0xDCU);
    } else if (b == 0xDBU) {
      out.push_back(0xDBU);
      out.push_back(0xDDU);
    } else {
      out.push_back(b);
    }
  }
  out.push_back(0xC0U);

  size_t off = 0;
  while (off < out.size()) {
    DWORD wr = 0;
    const DWORD chunk = (DWORD)std::min<size_t>(out.size() - off, 4096U);
    if (!WriteFile(h, out.data() + off, chunk, &wr, nullptr) || wr == 0) {
      return false;
    }
    off += wr;
  }
  return true;
}

inline bool slipReadResponse(HANDLE h, uint8_t expectedOp, uint32_t timeoutMs) {
  std::vector<uint8_t> pkt;
  pkt.reserve(128);
  bool inFrame = false;
  bool esc     = false;
  uint8_t buf[256];

  const double deadline = qpcNowMs() + (double)timeoutMs;
  while (qpcNowMs() <= deadline) {
    DWORD got = 0;
    if (!ReadFile(h, buf, sizeof(buf), &got, nullptr)) return false;
    if (got == 0) continue;

    for (DWORD i = 0; i < got; ++i) {
      const uint8_t b = buf[i];
      if (b == 0xC0U) {
        if (inFrame && !pkt.empty()) {
          if (pkt.size() >= 10U && pkt[0] == 0x01U && pkt[1] == expectedOp) {
            const uint16_t paySz = (uint16_t)pkt[2] | ((uint16_t)pkt[3] << 8);
            if (paySz >= 2U && pkt.size() >= 10U) {
              return (pkt[8] == 0U);
            }
          }
          pkt.clear();
        }
        inFrame = true;
        esc     = false;
        pkt.clear();
      } else if (inFrame) {
        if (esc) {
          esc = false;
          if (b == 0xDCU) pkt.push_back(0xC0U);
          else if (b == 0xDDU) pkt.push_back(0xDBU);
          else pkt.push_back(b);
        } else if (b == 0xDBU) {
          esc = true;
        } else {
          if (pkt.size() < 2048U) pkt.push_back(b);
        }
      }
    }
  }
  return false;
}

inline bool romCommand(HANDLE h, uint8_t op, const void *data, uint16_t dataLen,
                       uint32_t checksum, uint32_t timeoutMs) {
  std::vector<uint8_t> pkt(8U + dataLen);
  pkt[0] = 0x00U;
  pkt[1] = op;
  pkt[2] = (uint8_t)(dataLen & 0xFFU);
  pkt[3] = (uint8_t)((dataLen >> 8) & 0xFFU);
  memcpy(&pkt[4], &checksum, 4);
  if (data && dataLen > 0U) {
    memcpy(&pkt[8], data, dataLen);
  }
  if (!slipWritePacket(h, pkt.data(), pkt.size())) return false;
  return slipReadResponse(h, op, timeoutMs);
}

inline bool validateAndDetectOffset(const std::vector<uint8_t> &img, uint32_t &outOffset,
                                    size_t &outTrimmedLen, std::wstring &outErr) {
  if (img.size() < 4096U) {
    outErr = L"Selected .bin file is too small to be a valid ESP32-C6 firmware image.";
    return false;
  }
  if (img[0] != 0xE9U) {
    outErr = L"Invalid ESP image magic (expected 0xE9 at byte 0).";
    return false;
  }
  uint16_t chipId = (uint16_t)img[12] | ((uint16_t)img[13] << 8);
  if (chipId != ESP32C6_CHIP_ID) {
    outErr = L"Firmware image is not built for ESP32-C6 (chip ID mismatch).";
    return false;
  }

  if (img.size() >= 0x20000U &&
      img[0x8000] == 0xAAU && img[0x8001] == 0x50U &&
      img[0x10000] == 0xE9U) {
    uint16_t appChip = (uint16_t)img[0x10000 + 12] | ((uint16_t)img[0x10000 + 13] << 8);
    if (appChip != ESP32C6_CHIP_ID) {
      outErr = L"Merged image app partition at 0x10000 is not an ESP32-C6 image.";
      return false;
    }
    outOffset = 0x00000000UL;
    size_t lastNonFF = img.size();
    while (lastNonFF > 0x20000U && img[lastNonFF - 1U] == 0xFFU) {
      lastNonFF--;
    }
    outTrimmedLen = std::min(img.size(), ((lastNonFF + 4095U) / 4096U) * 4096U);
    return true;
  }

  if (img.size() < 0x18000U) {
    outErr = L"File appears to be a bare bootloader/partition fragment rather than an app (.app.bin) or merged (.merged.bin) image.";
    return false;
  }
  outOffset     = 0x00010000UL;
  outTrimmedLen = img.size();
  return true;
}

inline bool flashEsp32C6Bin(const std::wstring &comPort, const std::wstring &binPath,
                            std::function<void(int, const std::wstring &)> onProgress,
                            std::wstring &outMsg) {
  if (!isVid303aComPort(comPort)) {
    outMsg = comPort + L" is not an attached Gunk Dongle (USB VID_303A).";
    return false;
  }
  HANDLE hf = CreateFileW(binPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) {
    outMsg = L"Could not open selected .bin file.";
    return false;
  }
  LARGE_INTEGER fsz = {};
  if (!GetFileSizeEx(hf, &fsz) || fsz.QuadPart <= 0 || fsz.QuadPart > 16 * 1024 * 1024) {
    CloseHandle(hf);
    outMsg = L"Invalid .bin file size.";
    return false;
  }
  std::vector<uint8_t> img((size_t)fsz.QuadPart);
  DWORD rd = 0;
  if (!ReadFile(hf, img.data(), (DWORD)img.size(), &rd, nullptr) || rd != (DWORD)img.size()) {
    CloseHandle(hf);
    outMsg = L"Failed reading .bin file from disk.";
    return false;
  }
  CloseHandle(hf);

  uint32_t flashOffset = 0x10000UL;
  size_t   writeBytes  = img.size();
  if (!validateAndDetectOffset(img, flashOffset, writeBytes, outMsg)) {
    return false;
  }

  if (onProgress) onProgress(2, L"Entering ESP32-C6 USB-JTAG ROM bootloader on " + comPort + L"...");

  HANDLE hSer = openFlasherSerial(comPort);
  if (hSer == INVALID_HANDLE_VALUE) {
    outMsg = L"Could not open " + comPort + L" for flashing.";
    return false;
  }

  uint8_t syncPayload[36];
  syncPayload[0] = 0x07U; syncPayload[1] = 0x07U; syncPayload[2] = 0x12U; syncPayload[3] = 0x20U;
  memset(&syncPayload[4], 0x55U, 32U);

  bool synced = false;
  for (int attempt = 0; attempt < 3 && !synced; ++attempt) {
    usbJtagEnterRomBootloader(hSer);
    for (int s = 0; s < 6; ++s) {
      if (romCommand(hSer, ESP_CMD_SYNC, syncPayload, sizeof(syncPayload), 0U, 150)) {
        synced = true;
        Sleep(35);
        PurgeComm(hSer, PURGE_RXCLEAR);
        break;
      }
      Sleep(30);
    }
  }

  if (!synced) {
    CloseHandle(hSer);
    outMsg = L"Failed to sync with ESP32-C6 ROM bootloader on " + comPort + L".";
    return false;
  }

  if (onProgress) onProgress(5, L"Attaching ESP32-C6 SPI flash...");
  const uint8_t spiAttach[8] = {0, 0, 0, 0, 0, 0, 0, 0};
  if (!romCommand(hSer, ESP_CMD_SPI_ATTACH, spiAttach, sizeof(spiAttach), 0U, 800)) {
    CloseHandle(hSer);
    outMsg = L"ESP32-C6 ROM SPI_ATTACH failed.";
    return false;
  }

  uint32_t spiParams[6] = {0U, 4U * 1024U * 1024U, 65536U, 4096U, 256U, 0xFFFFU};
  if (!romCommand(hSer, ESP_CMD_SPI_SET_PARAMS, spiParams, sizeof(spiParams), 0U, 800)) {
    CloseHandle(hSer);
    outMsg = L"ESP32-C6 ROM SPI_SET_PARAMS failed.";
    return false;
  }

  const uint32_t numBlocks = (uint32_t)((writeBytes + FLASH_BLOCK_SIZE - 1U) / FLASH_BLOCK_SIZE);
  const uint32_t eraseSize = (uint32_t)(((writeBytes + 4095U) / 4096U) * 4096U);
  uint32_t beginParams[5]  = {eraseSize, numBlocks, FLASH_BLOCK_SIZE, flashOffset, 0U};

  wchar_t eraseStatus[128];
  swprintf(eraseStatus, 128, L"Erasing %u KB at 0x%05X...", (unsigned)(eraseSize / 1024U), (unsigned)flashOffset);
  if (onProgress) onProgress(8, eraseStatus);

  if (!romCommand(hSer, ESP_CMD_FLASH_BEGIN, beginParams, sizeof(beginParams), 0U, 25000)) {
    CloseHandle(hSer);
    outMsg = L"ESP32-C6 ROM FLASH_BEGIN erase failed.";
    return false;
  }

  std::vector<uint8_t> dataPkt(16U + FLASH_BLOCK_SIZE);
  for (uint32_t seq = 0; seq < numBlocks; ++seq) {
    const size_t srcOff = (size_t)seq * FLASH_BLOCK_SIZE;
    const size_t copyN  = std::min<size_t>(FLASH_BLOCK_SIZE, writeBytes - srcOff);

    uint32_t hdr4[4] = {FLASH_BLOCK_SIZE, seq, 0U, 0U};
    memcpy(dataPkt.data(), hdr4, 16U);
    memcpy(dataPkt.data() + 16U, img.data() + srcOff, copyN);
    if (copyN < FLASH_BLOCK_SIZE) {
      memset(dataPkt.data() + 16U + copyN, 0xFFU, FLASH_BLOCK_SIZE - copyN);
    }

    uint8_t chk = 0xEFU;
    for (size_t k = 0; k < FLASH_BLOCK_SIZE; ++k) {
      chk ^= dataPkt[16U + k];
    }

    if (!romCommand(hSer, ESP_CMD_FLASH_DATA, dataPkt.data(), (uint16_t)dataPkt.size(), chk, 3000)) {
      CloseHandle(hSer);
      wchar_t errBuf[128];
      swprintf(errBuf, 128, L"FLASH_DATA failed at block %u / %u.", (unsigned)seq, (unsigned)numBlocks);
      outMsg = errBuf;
      return false;
    }

    if (onProgress && ((seq % 12U) == 0U || (seq + 1U) == numBlocks)) {
      const int pct = 10 + (int)((seq + 1U) * 86U / numBlocks);
      wchar_t pmsg[128];
      swprintf(pmsg, 128, L"Flashing 0x%05X... %u / %u KB (%d%%)",
               (unsigned)flashOffset,
               (unsigned)(((seq + 1U) * FLASH_BLOCK_SIZE) / 1024U),
               (unsigned)((numBlocks * FLASH_BLOCK_SIZE) / 1024U),
               pct);
      onProgress(pct, pmsg);
    }
  }

  if (onProgress) onProgress(98, L"Finalizing flash & hard-resetting ESP32-C6...");
  usbJtagHardResetToApp(hSer);
  CloseHandle(hSer);

  if (onProgress) onProgress(100, L"Firmware update complete! Waiting for USB re-enumeration...");
  wchar_t okBuf[160];
  swprintf(okBuf, 160, L"Flashed %u KB at 0x%05X and rebooted Gunk Dongle cleanly.",
           (unsigned)(writeBytes / 1024U), (unsigned)flashOffset);
  outMsg = okBuf;
  return true;
}

} // namespace c6_flasher

// ============================================================================
// Automated Live Hardware CLI Smoke Test (--selftest COMxx)
// Verifies instant 0 ms protocol handoff, Cooperative J2534 Preemption, NVS, & Cable Test
// ============================================================================
inline int runCliSelfTest(const std::wstring &portArg) {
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
  auto logLine = [&](const char *fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    size_t len = (size_t)std::min<int>(n, (int)sizeof(line) - 1);
    if (hasPipeOut) {
      DWORD wr = 0;
      WriteFile(hStdOut, line, (DWORD)len, &wr, nullptr);
    } else {
      fwrite(line, 1, len, stdout);
      fflush(stdout);
    }
  };

  std::wstring comPort = portArg;
  if (comPort.empty() || _wcsicmp(comPort.c_str(), L"AUTO") == 0) {
    auto ports = enumerateComPorts();
    for (const auto &p : ports) {
      if (p.is_vid_303a) { comPort = p.port; break; }
    }
  }
  if (comPort.empty()) {
    logLine("[FAIL] No VID_303A Gunk Dongle COM port detected.\n");
    return 2;
  }

  logLine("======================================================================\n");
  logLine(" GunkDongleStudio v2.1.0 - Automated Live Hardware Smoke Test (%s)\n", wideToUtf8(comPort).c_str());
  logLine("======================================================================\n");

  int failures = 0;
  auto check = [&](bool cond, const char *label, const char *detail = "") {
    if (cond) {
      logLine("[PASS] %s %s\n", label, detail);
    } else {
      logLine("[FAIL] %s %s\n", label, detail);
      failures++;
    }
  };

  // 0. Verify VID_303A-only SetupAPI enumeration touches zero non-Espressif COM ports
  {
    auto allEnum = enumerateComPorts();
    bool all303a = !allEnum.empty();
    for (const auto &pe : allEnum) {
      if (!pe.is_vid_303a) all303a = false;
    }
    DongleSession non303aSess;
    std::wstring rejErr;
    bool rejectedNon303a = !non303aSess.connect(L"COM99", &rejErr);
    check(all303a && rejectedNon303a, "VID_303A-Only SetupAPI Enumeration (0 non-Espressif COM ports touched)");
  }

  // 1. Verify ZERO stray [C6-BLE] debug lines on idle USB Serial over 3.2 seconds
  {
    HANDLE hIdle = openSerialNoReset(comPort, 115200);
    check(hIdle != INVALID_HANDLE_VALUE, "Open USB-C Serial Port (Idle Noise Listen)");
    if (hIdle != INVALID_HANDLE_VALUE) {
      std::string idleRx;
      const double tEnd = qpcNowMs() + 3200.0;
      uint8_t buf[256];
      while (qpcNowMs() < tEnd) {
        DWORD got = 0;
        if (ReadFile(hIdle, buf, sizeof(buf), &got, nullptr) && got > 0) {
          idleRx.append((const char *)buf, got);
        }
      }
      CloseHandle(hIdle);
      const bool hasBleDbg = (idleRx.find("[C6-BLE") != std::string::npos);
      char msg[96];
      snprintf(msg, sizeof(msg), "(rx_idle_bytes=%zu, has_c6_ble_dbg=%d)", idleRx.size(), hasBleDbg ? 1 : 0);
      check(!hasBleDbg && idleRx.empty(), "Silenced Idle USB Serial ([C6-BLE] 0 bytes over 3.2s)", msg);
    }
  }

  // 2. Native COBS Connect, HELLO_INFO ("2.0.0", "Gunk Dongle-XX"), and USB-First Priority check
  DongleSession sess;
  std::wstring err;
  bool connOk = sess.connect(comPort, &err);
  check(connOk, "Native COBS Connect", wideToUtf8(err).c_str());
  if (!connOk) return 3;

  GunkHelloInfoRsp hello = {};
  GunkDongTelemetryRsp telem = {};
  GdLedConfig origLed = {};
  GdBleConfig bleCfg = {};
  GdAutonomousConfig origAuto = {};
  sess.getSnapshot(hello, telem, origLed, bleCfg, origAuto);

  bool sawLiveBlePreempt = (bleCfg.ble_connected != 0U);
  double tPreempt0 = qpcNowMs();
  while ((bleCfg.ble_connected != 0U || (telem.hb_flags & GD_HB_FLG_BLE_CONNECTED) != 0U) &&
         (qpcNowMs() - tPreempt0) < 400.0) {
    Sleep(25);
    sess.pollTelemetry(&hello, &telem);
    sess.readBleConfig(bleCfg);
  }
  double preemptMs = qpcNowMs() - tPreempt0;

  char fwStr[32];
  snprintf(fwStr, sizeof(fwStr), "%u.%u.%u", hello.fw_major, hello.fw_minor, hello.fw_patch);
  char helloSummary[192];
  snprintf(helloSummary, sizeof(helloSummary),
           "(fw=%s, vbat=%u mV, ble_name=\"%s\", active_mode=%u, ble_conn=%u)",
           fwStr, (unsigned)telem.vbat_mv, bleCfg.ble_name, (unsigned)telem.active_mode, (unsigned)bleCfg.ble_connected);

  check(gunkdong_ver_tuple(hello.fw_major, hello.fw_minor, hello.fw_patch) >= 30000UL,
        "HELLO_INFO Firmware Version >= 3.0.0", helloSummary);
  check(hello.vbat_mv != 12600U && telem.vbat_mv != 12600U,
        "Truthful Bench VBAT Telemetry (no hardcoded 12600 mV)", helloSummary);
  check(sess.verifyStaleSeqFiltering(),
        "Strict COBS Sequence Number Verification (stale seq discarded cleanly)");
  check(strncmp(bleCfg.ble_name, "Gunk Dongle-", 12) == 0, "BLE Name Format == \"Gunk Dongle-XX\"", bleCfg.ble_name);
  char prioDetail[96] = {};
  if (sawLiveBlePreempt) {
    snprintf(prioDetail, sizeof(prioDetail), "(live BLE peer disconnected in %.1f ms)", preemptMs);
  }
  check(telem.active_mode == GD_PROTO_COBS_USB && bleCfg.ble_connected == 0U &&
            ((telem.hb_flags & GD_HB_FLG_BLE_CONNECTED) == 0U),
        "USB-First Priority Active (active_mode=COBS_USB, BLE auto-muted)", prioDetail);

  // 3. GdLedConfig NVS Read/Write Round-Trip + Restore
  {
    GdLedConfig modLed = origLed;
    modLed.brightness_pct     = (origLed.brightness_pct == 75U) ? 85U : 75U;
    modLed.idle_style         = (uint8_t)(origLed.idle_style ^ GD_LED_STYLE_STATIC_BIT);
    modLed.blink_with_comfort = (uint8_t)(origLed.blink_with_comfort ? 0U : 1U);
    modLed.idle_rgb           = (origLed.idle_rgb == 0x12AB56UL) ? 0x2468ACUL : 0x12AB56UL;

    GdLedConfig ackLed = {}, verifyLed = {}, restAck = {};
    bool w1 = sess.saveLedConfig(modLed, ackLed);
    bool r1 = sess.readLedConfig(verifyLed);
    bool match1 = w1 && r1 &&
                  verifyLed.brightness_pct == modLed.brightness_pct &&
                  verifyLed.idle_style == modLed.idle_style &&
                  verifyLed.blink_with_comfort == modLed.blink_with_comfort &&
                  verifyLed.idle_rgb == modLed.idle_rgb;
    bool rest = sess.saveLedConfig(origLed, restAck);
    check(match1 && rest, "GdLedConfig NVS Read/Write Round-Trip & Restore");
  }

  // 4. v2.4.5 Zero Autonomous Bus-Spoofing Invariant (C6 Permanently Rejects/Zeroes Auto-Spoofing)
  {
    GdAutonomousConfig modAuto = origAuto;
    modAuto.comfort_enable    = 1U;
    modAuto.comfort_flashes   = 4U;
    modAuto.acc_master_enable = 1U;

    GdAutonomousConfig ackAuto = {}, verifyAuto = {};
    uint8_t st = 0xFFU;
    bool w1 = sess.saveAutoConfig(modAuto, ackAuto, &st);
    bool r1 = sess.readAutoConfig(verifyAuto);
    bool zeroed = w1 && r1 &&
                  ackAuto.comfort_enable == 0U &&
                  ackAuto.acc_master_enable == 0U &&
                  verifyAuto.comfort_enable == 0U &&
                  verifyAuto.acc_master_enable == 0U;
    check(zeroed, "v2.4.5 Zero Autonomous Bus-Spoofing Invariant (C6 Zeroes Comfort/ACC Spoofing)");
  }

  // 5. 200-Frame Ascending-Payload USB-C Cable Tester
  {
    CableTestResult cb = sess.runCableTest200();
    char cbInfo[180];
    snprintf(cbInfo, sizeof(cbInfo),
             "(%u/%u frames, %u CRC err, %u drops, RTT min/avg/max=%.2f/%.2f/%.2f ms, %.1f KB/s)",
             cb.frames_passed, cb.frames_total, cb.crc_errors, cb.seq_drops,
             cb.min_rtt_ms, cb.avg_rtt_ms, cb.max_rtt_ms, cb.throughput_kbps);
    check(cb.frames_passed == 200U && cb.crc_errors == 0U && cb.seq_drops == 0U,
          "200-Frame USB-C Cable Tester (32B..1024B)", cbInfo);
  }

  // 6. INSTANT (0 ms Wait!) Protocol Handoff After Studio Releases COM Port
  auto sendSingleToolCmd = [&](const void *tx, size_t n, uint32_t waitMs) -> std::string {
    HANDLE h = openSerialNoReset(comPort, 115200);
    if (h == INVALID_HANDLE_VALUE) return "";
    DWORD wr = 0;
    WriteFile(h, tx, (DWORD)n, &wr, nullptr);
    std::string out;
    const double dl = qpcNowMs() + (double)waitMs;
    uint8_t b[256];
    while (qpcNowMs() < dl) {
      DWORD got = 0;
      if (ReadFile(h, b, sizeof(b), &got, nullptr) && got > 0) {
        out.append((const char *)b, got);
      }
    }
    const char escAtz[] = "\rATZ\r";
    WriteFile(h, escAtz, 5, &wr, nullptr);
    CloseHandle(h);
    return out;
  };

  // 6a. COBS -> Instant Yield -> Lawicel SLCAN ("V\r") with ZERO sleep
  sess.disconnect();
  {
    std::string slcanRsp = sendSingleToolCmd("V\r", 2, 180);
    bool slcanOk = (!slcanRsp.empty() && slcanRsp.find('V') != std::string::npos &&
                    slcanRsp.find("[C6-BLE") == std::string::npos);
    for (char &c : slcanRsp) { if (c == '\r' || c == '\n') c = ' '; }
    check(slcanOk, "Instant 0ms COBS -> Lawicel SLCAN Handoff (V\\r)", slcanRsp.c_str());
  }

  // 6b. Reconnect COBS -> Instant Yield -> ELM327 ("ATI\r") with ZERO sleep
  check(sess.connect(comPort), "Instant Reconnect to COBS After SLCAN");
  sess.disconnect();
  {
    std::string elmRsp = sendSingleToolCmd("ATI\r", 4, 180);
    bool elmOk = (elmRsp.find("ELM327") != std::string::npos &&
                  elmRsp.find("[C6-BLE") == std::string::npos);
    for (char &c : elmRsp) { if (c == '\r' || c == '\n') c = ' '; }
    check(elmOk, "Instant 0ms COBS -> ELM327 Handoff (ATI\\r)", elmRsp.c_str());
  }

  // 6c. Reconnect COBS -> Instant Yield -> SavvyCAN GVRET (E7 E7 F1 09) with ZERO sleep
  check(sess.connect(comPort), "Instant Reconnect to COBS After ELM327");
  sess.disconnect();
  {
    const uint8_t gvretReq[4] = {0xE7U, 0xE7U, 0xF1U, 0x09U};
    std::string gvretRsp = sendSingleToolCmd(gvretReq, sizeof(gvretReq), 180);
    bool gvretOk = (gvretRsp.size() >= 2U &&
                    (uint8_t)gvretRsp[0] == 0xF1U && (uint8_t)gvretRsp[1] == 0x09U);
    char gvHex[64] = {};
    size_t p = 0;
    for (size_t i = 0; i < std::min<size_t>(gvretRsp.size(), 8U); ++i) {
      p += (size_t)snprintf(gvHex + p, sizeof(gvHex) - p, "%02X ", (uint8_t)gvretRsp[i]);
    }
    check(gvretOk, "Instant 0ms COBS -> SavvyCAN GVRET Handoff (E7 E7 F1 09)", gvHex);
  }

  // 6d. Cooperative J2534 Preemption Test: Hold COBS open in Studio while 32-bit J2534 Probe calls PassThruOpen()!
  {
    HANDLE hYieldEvt = CreateEventW(nullptr, FALSE, FALSE, kYieldComEventNameW);
    bool cobsHeld = sess.connect(comPort);
    std::atomic<bool> yieldedByEvent{false};
    double yieldLatencyMs = 0.0;

    std::thread watcher([&]() {
      if (hYieldEvt && WaitForSingleObject(hYieldEvt, 4000) == WAIT_OBJECT_0) {
        const double t0 = qpcNowMs();
        sess.disconnect();
        yieldLatencyMs = qpcNowMs() - t0;
        yieldedByEvent = true;
      }
    });

    J2534ProbeResult probeRes = j2534::runLiveProbe32(comPort, true);
    if (watcher.joinable()) watcher.join();
    if (hYieldEvt) CloseHandle(hYieldEvt);

    char jDetail[128];
    snprintf(jDetail, sizeof(jDetail), "(preempted_cobs=%d, yield_close=%.2f ms, verdict=\"%s\")",
             yieldedByEvent.load() ? 1 : 0, yieldLatencyMs, wideToUtf8(probeRes.verdict).c_str());
    check(cobsHeld && yieldedByEvent.load() && probeRes.passed,
          "Cooperative J2534 Preemption & Live 32-Bit Bench Probe", jDetail);
    for (const auto &ln : probeRes.lines) {
      logLine("       %s\n", wideToUtf8(ln).c_str());
    }

    // Also verify the registered WOW6432Node PassThruSupport.04.04 entry directly
    J2534ProbeResult regRes = j2534::runLiveProbe32(comPort, false);
    check(regRes.passed, "32-Bit WOW64 Registered J2534 Live Probe (PassThruOpen..Close)");
  }

  // 6e. Immediate 0 ms Reconnect to COBS right after J2534 PassThruClose()
  {
    bool okAfterJ2534 = sess.connect(comPort);
    sess.disconnect();
    check(okAfterJ2534, "Instant 0ms J2534 PassThruClose -> Native COBS Reconnect");
  }

  logLine("======================================================================\n");
  logLine(" SELF-TEST RESULT: %s (%d failures)\n", (failures == 0) ? "ALL CHECKS PASSED" : "FAILED", failures);
  logLine("======================================================================\n");
  return (failures == 0) ? 0 : 1;
}

} // namespace gd_studio
