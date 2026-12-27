/*
 * GunkDong(TM) v2.0 - Dependency-Free 32-Bit Windows SAE J2534-1/2 PassThru DLL
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Talks directly over Windows' inbox usbser.sys driver (VID 0x303A) using the
 * GunkDong [0xA5, 0x5A, op, seq, len16_le, payload..., crc16_le] binary RPC.
 * Pulses Local\GunkDongleYieldComPort in PassThruOpen() so GunkDongleStudio.exe
 * yields the COM port automatically in < 25 ms with zero manual disconnect needed.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <setupapi.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "j2534_v0404.h"

#define GD_MAGIC0 0xA5U
#define GD_MAGIC1 0x5AU

#define GD_YIELD_EVENT_NAME "Local\\GunkDongleYieldComPort"

#define OP_OPEN             0x01U
#define OP_CLOSE            0x02U
#define OP_CONNECT          0x03U
#define OP_DISCONNECT       0x04U
#define OP_READ_MSGS        0x05U
#define OP_WRITE_MSGS       0x06U
#define OP_START_PERIODIC   0x07U
#define OP_STOP_PERIODIC    0x08U
#define OP_START_FILTER     0x09U
#define OP_STOP_FILTER      0x0AU
#define OP_SET_PROG_VOLT    0x0BU
#define OP_READ_VERSION     0x0CU
#define OP_IOCTL            0x0DU

#pragma pack(push, 1)
typedef struct {
  uint8_t  magic0;
  uint8_t  magic1;
  uint8_t  op;
  uint8_t  seq;
  uint16_t payload_len;
} RpcHdr;

typedef struct {
  int32_t  j2534_err;
  uint32_t detail;
} RpcRspHdr;

typedef struct {
  uint32_t protocol_id;
  uint32_t flags;
  uint32_t baudrate;
} RpcConnectReq;

typedef struct {
  uint32_t protocol_id;
  uint32_t rx_status;
  uint32_t tx_flags;
  uint32_t timestamp_us;
  uint32_t extra_data_index;
  uint16_t data_size;
} RpcWireMsg;

typedef struct {
  uint32_t channel_id;
  uint32_t filter_type;
  uint16_t mask_len;
  uint16_t pattern_len;
  uint16_t fc_len;
  uint8_t  mask[12];
  uint8_t  pattern[12];
  uint8_t  flow_control[12];
} RpcFilterReq;

typedef struct {
  uint32_t channel_id;
  uint32_t interval_ms;
  uint32_t tx_flags;
  uint16_t data_size;
  uint8_t  data[16];
} RpcPeriodicReq;

typedef struct {
  uint32_t channel_id;
  uint32_t ioctl_id;
  uint32_t param_id;
  uint32_t param_val;
  uint8_t  extra[32];
  uint16_t extra_len;
} RpcIoctlReq;
#pragma pack(pop)

static CRITICAL_SECTION g_lock;
static BOOL             g_lock_init = FALSE;
static HANDLE           g_hSerial = INVALID_HANDLE_VALUE;
static unsigned long    g_device_id = 0;
static uint8_t          g_seq = 1;
static char             g_last_err[80] = "No error";

static void set_err(const char *msg) {
  strncpy(g_last_err, msg ? msg : "Unknown error", sizeof(g_last_err) - 1);
  g_last_err[sizeof(g_last_err) - 1] = '\0';
}

static void signal_studio_yield_event(void) {
  HANDLE hEvt = OpenEventA(EVENT_MODIFY_STATE, FALSE, GD_YIELD_EVENT_NAME);
  if (hEvt != NULL) {
    SetEvent(hEvt);
    CloseHandle(hEvt);
  }
}

static uint16_t crc16_ccitt(const uint8_t *data, uint32_t len) {
  uint16_t crc = 0xFFFFU;
  uint32_t i;
  uint8_t b;
  for (i = 0; i < len; ++i) {
    crc ^= (uint16_t)((uint16_t)data[i] << 8);
    for (b = 0; b < 8; ++b) {
      crc = (crc & 0x8000U) ? (uint16_t)((crc << 1) ^ 0x1021U) : (uint16_t)(crc << 1);
    }
  }
  return crc;
}

static BOOL read_reg_com_override_key(const char *subkey, char *out_port, size_t max_len) {
  HKEY hk;
  DWORD type = 0, cb = (DWORD)max_len;
  if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, subkey, 0, KEY_READ, &hk) == ERROR_SUCCESS) {
    if (RegQueryValueExA(hk, "ComPort", NULL, &type, (LPBYTE)out_port, &cb) == ERROR_SUCCESS &&
        (type == REG_SZ) && (_strnicmp(out_port, "COM", 3) == 0)) {
      RegCloseKey(hk);
      return TRUE;
    }
    RegCloseKey(hk);
  }
  return FALSE;
}

static BOOL read_reg_com_override(char *out_port, size_t max_len) {
  if (read_reg_com_override_key("SOFTWARE\\PassThruSupport.04.04\\Gunk Dongle", out_port, max_len)) {
    return TRUE;
  }
  return read_reg_com_override_key("SOFTWARE\\PassThruSupport.04.04\\GunkDong", out_port, max_len);
}

static int contains_vid_303a_ci(const char *s) {
  size_t i;
  if (!s) return 0;
  for (i = 0; s[i] != '\0'; ++i) {
    if (_strnicmp(&s[i], "VID_303A", 8) == 0) return 1;
  }
  return 0;
}

static void add_unique_com_port(char ports[][16], int *inout_count, int max_ports, const char *pName) {
  int k;
  if (!pName || _strnicmp(pName, "COM", 3) != 0 || *inout_count >= max_ports) return;
  for (k = 0; k < *inout_count; ++k) {
    if (_stricmp(ports[k], pName) == 0) return;
  }
  strncpy(ports[*inout_count], pName, 15);
  ports[*inout_count][15] = '\0';
  (*inout_count)++;
}

static int is_port_active_in_serialcomm(const char *want_port) {
  HKEY hMap = NULL;
  DWORD idx = 0;
  char valName[256];
  char valData[64];
  int found = 0;
  if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DEVICEMAP\\SERIALCOMM",
                    0, KEY_READ, &hMap) != ERROR_SUCCESS) {
    return 0;
  }
  while (!found) {
    DWORD cchName = sizeof(valName);
    DWORD cbData  = sizeof(valData) - 1;
    DWORD type    = 0;
    memset(valData, 0, sizeof(valData));
    if (RegEnumValueA(hMap, idx++, valName, &cchName, NULL, &type, (LPBYTE)valData, &cbData) != ERROR_SUCCESS) {
      break;
    }
    if (type == REG_SZ && _stricmp(valData, want_port) == 0) {
      found = 1;
    }
  }
  RegCloseKey(hMap);
  return found;
}

static int collect_vid_303a_ports(char ports[][16], int max_ports) {
  int count = 0;

  /* 1. Primary enumeration via Windows SetupAPI (DIGCF_PRESENT + SPDRP_HARDWAREID VID_303A) */
  HDEVINFO hInfo = SetupDiGetClassDevsA(NULL, "USB", NULL, DIGCF_ALLCLASSES | DIGCF_PRESENT);
  if (hInfo != INVALID_HANDLE_VALUE) {
    DWORD devIdx = 0;
    SP_DEVINFO_DATA devData;
    memset(&devData, 0, sizeof(devData));
    devData.cbSize = sizeof(devData);
    while (count < max_ports && SetupDiEnumDeviceInfo(hInfo, devIdx++, &devData)) {
      char hwIds[512];
      DWORD regType = 0, reqSz = 0;
      int is303a = 0;
      memset(hwIds, 0, sizeof(hwIds));
      if (SetupDiGetDeviceRegistryPropertyA(hInfo, &devData, SPDRP_HARDWAREID,
                                            &regType, (PBYTE)hwIds, sizeof(hwIds) - 2, &reqSz)) {
        const char *p = hwIds;
        while (*p != '\0') {
          if (contains_vid_303a_ci(p)) { is303a = 1; break; }
          if (regType != REG_MULTI_SZ) break;
          p += strlen(p) + 1;
        }
      }
      if (!is303a) continue;

      HKEY hDevKey = SetupDiOpenDevRegKey(hInfo, &devData, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
      if (hDevKey != INVALID_HANDLE_VALUE && hDevKey != NULL) {
        char pName[32] = {0};
        DWORD pType = 0, pCb = sizeof(pName) - 1;
        if (RegQueryValueExA(hDevKey, "PortName", NULL, &pType, (LPBYTE)pName, &pCb) == ERROR_SUCCESS &&
            pType == REG_SZ && _strnicmp(pName, "COM", 3) == 0) {
          add_unique_com_port(ports, &count, max_ports, pName);
        }
        RegCloseKey(hDevKey);
      }
    }
    SetupDiDestroyDeviceInfoList(hInfo);
  }

  /* 2. Registry Enum\USB\VID_303A* intersected with active HARDWARE\DEVICEMAP\SERIALCOMM */
  if (count < max_ports) {
    HKEY hUsb = NULL;
    DWORD idxVid = 0;
    char vidName[256];
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SYSTEM\\CurrentControlSet\\Enum\\USB",
                      0, KEY_READ, &hUsb) == ERROR_SUCCESS) {
      while (count < max_ports) {
        DWORD vidLen = sizeof(vidName);
        if (RegEnumKeyExA(hUsb, idxVid++, vidName, &vidLen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) {
          break;
        }
        if (!contains_vid_303a_ci(vidName)) continue;

        HKEY hVid = NULL;
        if (RegOpenKeyExA(hUsb, vidName, 0, KEY_READ, &hVid) == ERROR_SUCCESS) {
          DWORD idxInst = 0;
          char instName[256];
          while (count < max_ports) {
            DWORD instLen = sizeof(instName);
            if (RegEnumKeyExA(hVid, idxInst++, instName, &instLen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) {
              break;
            }
            char dpSub[320];
            HKEY hDp = NULL;
            snprintf(dpSub, sizeof(dpSub), "%s\\Device Parameters", instName);
            if (RegOpenKeyExA(hVid, dpSub, 0, KEY_READ, &hDp) == ERROR_SUCCESS) {
              char pName[32] = {0};
              DWORD pType = 0, pCb = sizeof(pName) - 1;
              if (RegQueryValueExA(hDp, "PortName", NULL, &pType, (LPBYTE)pName, &pCb) == ERROR_SUCCESS &&
                  pType == REG_SZ && _strnicmp(pName, "COM", 3) == 0 &&
                  is_port_active_in_serialcomm(pName)) {
                add_unique_com_port(ports, &count, max_ports, pName);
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
  return count;
}

static int is_port_in_vid_303a_list(const char *port, char vid_ports[][16], int vid_cnt) {
  int i;
  if (!port || port[0] == '\0') return 0;
  for (i = 0; i < vid_cnt; ++i) {
    if (_stricmp(port, vid_ports[i]) == 0) return 1;
  }
  return 0;
}

static HANDLE try_open_port(const char *com_name) {
  char full_path[32];
  HANDLE h = INVALID_HANDLE_VALUE;
  DCB dcb;
  COMMTIMEOUTS to;
  int retry;

  snprintf(full_path, sizeof(full_path), "\\\\.\\%s", com_name);
  for (retry = 0; retry < 22; ++retry) {
    h = CreateFileA(full_path, GENERIC_READ | GENERIC_WRITE, 0, NULL,
                    OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) break;
    if (GetLastError() != ERROR_ACCESS_DENIED) return INVALID_HANDLE_VALUE;
    /* Cooperative preemption: give GunkDongleStudio.exe up to ~220 ms to yield */
    signal_studio_yield_event();
    Sleep(10);
  }
  if (h == INVALID_HANDLE_VALUE) return INVALID_HANDLE_VALUE;

  SetupComm(h, 16384, 16384);
  memset(&dcb, 0, sizeof(dcb));
  dcb.DCBlength = sizeof(dcb);
  if (GetCommState(h, &dcb)) {
    dcb.BaudRate = 115200;
    dcb.ByteSize = 8;
    dcb.Parity   = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fBinary  = TRUE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE;
    dcb.fRtsControl = RTS_CONTROL_DISABLE;
    SetCommState(h, &dcb);
  }
  EscapeCommFunction(h, CLRRTS);
  EscapeCommFunction(h, SETDTR);

  memset(&to, 0, sizeof(to));
  to.ReadIntervalTimeout         = MAXDWORD;
  to.ReadTotalTimeoutMultiplier  = MAXDWORD;
  to.ReadTotalTimeoutConstant    = 2;
  to.WriteTotalTimeoutMultiplier = 0;
  to.WriteTotalTimeoutConstant   = 250;
  SetCommTimeouts(h, &to);
  PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR);
  return h;
}

static long rpc_exchange(uint8_t op, const void *payload, uint16_t payload_len,
                         RpcRspHdr *out_rh, uint8_t *out_extra, uint16_t *inout_extra_max,
                         DWORD timeout_ms) {
  static uint8_t tx_buf[4352];
  static uint8_t rx_buf[4352];
  RpcHdr hdr;
  uint16_t crc, rx_crc;
  DWORD written = 0, got = 0, t0;
  size_t total_tx, have = 0, need = sizeof(RpcHdr);
  COMMTIMEOUTS to;

  if (g_hSerial == INVALID_HANDLE_VALUE) {
    set_err("Gunk Dongle serial handle closed");
    return ERR_DEVICE_NOT_CONNECTED;
  }

  /* Flush any stale RX bytes before issuing synchronous RPC */
  PurgeComm(g_hSerial, PURGE_RXCLEAR);

  const uint8_t expected_seq = ++g_seq;
  const uint8_t expected_op  = (uint8_t)(op | 0x80U);
  hdr.magic0 = GD_MAGIC0;
  hdr.magic1 = GD_MAGIC1;
  hdr.op = op;
  hdr.seq = expected_seq;
  hdr.payload_len = payload_len;

  memcpy(tx_buf, &hdr, sizeof(hdr));
  if (payload && payload_len > 0) {
    memcpy(&tx_buf[sizeof(hdr)], payload, payload_len);
  }
  crc = crc16_ccitt(tx_buf, sizeof(hdr) + payload_len);
  tx_buf[sizeof(hdr) + payload_len]     = (uint8_t)(crc & 0xFFU);
  tx_buf[sizeof(hdr) + payload_len + 1] = (uint8_t)((crc >> 8) & 0xFFU);
  total_tx = sizeof(hdr) + payload_len + 2U;

  memset(&to, 0, sizeof(to));
  to.ReadIntervalTimeout         = MAXDWORD;
  to.ReadTotalTimeoutMultiplier  = MAXDWORD;
  to.ReadTotalTimeoutConstant    = 2;
  to.WriteTotalTimeoutConstant   = 250;
  SetCommTimeouts(g_hSerial, &to);

  if (!WriteFile(g_hSerial, tx_buf, (DWORD)total_tx, &written, NULL) || written != total_tx) {
    set_err("USB serial write failed");
    return ERR_DEVICE_NOT_CONNECTED;
  }

  t0 = GetTickCount();
  while ((GetTickCount() - t0) <= (timeout_ms + 300UL)) {
    uint8_t b = 0;
    if (!ReadFile(g_hSerial, &b, 1, &got, NULL)) {
      set_err("USB serial read failed");
      return ERR_DEVICE_NOT_CONNECTED;
    }
    if (got == 0) continue;

    if (have == 0 && b != GD_MAGIC0) continue;
    if (have == 1 && b != GD_MAGIC1) {
      have = (b == GD_MAGIC0) ? 1 : 0;
      continue;
    }
    if (have < sizeof(rx_buf)) {
      rx_buf[have++] = b;
    } else {
      have = 0;
      continue;
    }

    if (have == sizeof(RpcHdr)) {
      RpcHdr rhdr;
      memcpy(&rhdr, rx_buf, sizeof(rhdr));
      need = sizeof(RpcHdr) + rhdr.payload_len + 2U;
      if (need > sizeof(rx_buf) || rhdr.payload_len < sizeof(RpcRspHdr)) {
        have = 0;
        need = sizeof(RpcHdr);
      }
    } else if (have >= sizeof(RpcHdr) && have == need) {
      RpcHdr rhdr;
      memcpy(&rhdr, rx_buf, sizeof(rhdr));
      rx_crc = (uint16_t)rx_buf[need - 2U] | ((uint16_t)rx_buf[need - 1U] << 8);
      if (rx_crc != crc16_ccitt(rx_buf, (uint32_t)(need - 2U))) {
        /* Discard corrupt / stale bytes and keep scanning until deadline */
        have = 0;
        need = sizeof(RpcHdr);
        continue;
      }
      /* Strictly verify BOTH reply opcode AND matching sequence number; silently discard late packets */
      if (rhdr.op != expected_op || rhdr.seq != expected_seq) {
        have = 0;
        need = sizeof(RpcHdr);
        continue;
      }
      memcpy(out_rh, &rx_buf[sizeof(RpcHdr)], sizeof(RpcRspHdr));
      if (out_extra && inout_extra_max) {
        uint16_t avail = (uint16_t)(rhdr.payload_len - sizeof(RpcRspHdr));
        uint16_t copy_n = (avail <= *inout_extra_max) ? avail : *inout_extra_max;
        if (copy_n > 0) {
          memcpy(out_extra, &rx_buf[sizeof(RpcHdr) + sizeof(RpcRspHdr)], copy_n);
        }
        *inout_extra_max = copy_n;
      }
      return (long)out_rh->j2534_err;
    }
  }

  set_err("Gunk Dongle J2534 RPC timeout");
  return ERR_TIMEOUT;
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
  (void)hinstDLL; (void)lpvReserved;
  if (fdwReason == DLL_PROCESS_ATTACH) {
    InitializeCriticalSection(&g_lock);
    g_lock_init = TRUE;
  } else if (fdwReason == DLL_PROCESS_DETACH) {
    if (g_hSerial != INVALID_HANDLE_VALUE) {
      CloseHandle(g_hSerial);
      g_hSerial = INVALID_HANDLE_VALUE;
    }
    if (g_lock_init) {
      DeleteCriticalSection(&g_lock);
      g_lock_init = FALSE;
    }
  }
  return TRUE;
}

long __stdcall PassThruOpen(void *pName, unsigned long *pDeviceID) {
  char port[32] = {0};
  char vid_ports[16][16];
  int vid_cnt, i;
  RpcRspHdr rh;

  if (!pDeviceID) {
    set_err("pDeviceID is NULL");
    return ERR_NULL_PARAMETER;
  }

  /* Signal GunkDongleStudio.exe immediately to yield any active COM port handle */
  signal_studio_yield_event();

  EnterCriticalSection(&g_lock);
  if (g_hSerial != INVALID_HANDLE_VALUE) {
    LeaveCriticalSection(&g_lock);
    set_err("Gunk Dongle device already open");
    return ERR_DEVICE_IN_USE;
  }

  /* Strictly enumerate ONLY present VID_303A ESP32-C6 COM ports (NEVER blind-probe COM1..COM64!) */
  vid_cnt = collect_vid_303a_ports(vid_ports, 16);
  if (vid_cnt <= 0) {
    LeaveCriticalSection(&g_lock);
    set_err("No Gunk Dongle (USB VID_303A) connected");
    return ERR_DEVICE_NOT_CONNECTED;
  }

  if (pName && _strnicmp((const char *)pName, "COM", 3) == 0) {
    strncpy(port, (const char *)pName, sizeof(port) - 1);
    if (!is_port_in_vid_303a_list(port, vid_ports, vid_cnt)) {
      LeaveCriticalSection(&g_lock);
      set_err("Requested COM port is not an attached Gunk Dongle (VID_303A)");
      return ERR_DEVICE_NOT_CONNECTED;
    }
  } else {
    read_reg_com_override(port, sizeof(port));
    if (port[0] != '\0' && !is_port_in_vid_303a_list(port, vid_ports, vid_cnt)) {
      port[0] = '\0';
    }
  }

  if (port[0] != '\0') {
    g_hSerial = try_open_port(port);
    if (g_hSerial != INVALID_HANDLE_VALUE) {
      if (rpc_exchange(OP_OPEN, NULL, 0, &rh, NULL, NULL, 350) == STATUS_NOERROR) {
        g_device_id = 1UL;
        *pDeviceID = g_device_id;
        LeaveCriticalSection(&g_lock);
        return STATUS_NOERROR;
      }
      CloseHandle(g_hSerial);
      g_hSerial = INVALID_HANDLE_VALUE;
    }
  }

  for (i = 0; i < vid_cnt; ++i) {
    if (port[0] != '\0' && _stricmp(vid_ports[i], port) == 0) continue;
    g_hSerial = try_open_port(vid_ports[i]);
    if (g_hSerial == INVALID_HANDLE_VALUE) continue;
    if (rpc_exchange(OP_OPEN, NULL, 0, &rh, NULL, NULL, 250) == STATUS_NOERROR) {
      g_device_id = 1UL;
      *pDeviceID = g_device_id;
      LeaveCriticalSection(&g_lock);
      return STATUS_NOERROR;
    }
    CloseHandle(g_hSerial);
    g_hSerial = INVALID_HANDLE_VALUE;
  }

  LeaveCriticalSection(&g_lock);
  set_err("No Gunk Dongle ESP32-C6 responded on attached VID_303A USB COM port");
  return ERR_DEVICE_NOT_CONNECTED;
}

long __stdcall PassThruClose(unsigned long DeviceID) {
  RpcRspHdr rh;
  if (DeviceID != g_device_id || g_hSerial == INVALID_HANDLE_VALUE) {
    return ERR_INVALID_DEVICE_ID;
  }
  EnterCriticalSection(&g_lock);
  rpc_exchange(OP_CLOSE, NULL, 0, &rh, NULL, NULL, 200);
  CloseHandle(g_hSerial);
  g_hSerial = INVALID_HANDLE_VALUE;
  g_device_id = 0;
  LeaveCriticalSection(&g_lock);
  return STATUS_NOERROR;
}

long __stdcall PassThruConnect(unsigned long DeviceID, unsigned long ProtocolID,
                               unsigned long Flags, unsigned long Baudrate,
                               unsigned long *pChannelID) {
  RpcConnectReq req;
  RpcRspHdr rh;
  long rc;
  if (!pChannelID) {
    set_err("pChannelID is NULL");
    return ERR_NULL_PARAMETER;
  }
  if (DeviceID != g_device_id || g_hSerial == INVALID_HANDLE_VALUE) {
    set_err("Invalid DeviceID in PassThruConnect");
    return ERR_INVALID_DEVICE_ID;
  }
  if (ProtocolID == ISO9141 || ProtocolID == ISO14230 ||
      ProtocolID == ISO9141_PS || ProtocolID == ISO14230_PS) {
    set_err("K-Line (ISO9141/ISO14230) is disabled in v2.0.1 firmware");
    return ERR_INVALID_PROTOCOL_ID;
  }
  req.protocol_id = ProtocolID;
  req.flags = Flags;
  req.baudrate = Baudrate;
  EnterCriticalSection(&g_lock);
  rc = rpc_exchange(OP_CONNECT, &req, sizeof(req), &rh, NULL, NULL, 400);
  if (rc == STATUS_NOERROR) {
    *pChannelID = rh.detail;
  } else {
    set_err("PassThruConnect rejected protocol or baudrate");
  }
  LeaveCriticalSection(&g_lock);
  return rc;
}

long __stdcall PassThruDisconnect(unsigned long ChannelID) {
  uint32_t ch = ChannelID;
  RpcRspHdr rh;
  long rc;
  EnterCriticalSection(&g_lock);
  rc = rpc_exchange(OP_DISCONNECT, &ch, sizeof(ch), &rh, NULL, NULL, 300);
  LeaveCriticalSection(&g_lock);
  return rc;
}

long __stdcall PassThruReadMsgs(unsigned long ChannelID, PASSTHRU_MSG *pMsg,
                                unsigned long *pNumMsgs, unsigned long Timeout) {
  static uint8_t extra[4280];
  uint16_t extra_len = sizeof(extra);
  uint32_t req[3];
  RpcRspHdr rh;
  long rc;
  unsigned long i = 0;
  size_t off = 0;

  if (!pMsg || !pNumMsgs) return ERR_NULL_PARAMETER;
  req[0] = ChannelID;
  req[1] = *pNumMsgs;
  req[2] = Timeout;

  EnterCriticalSection(&g_lock);
  rc = rpc_exchange(OP_READ_MSGS, req, sizeof(req), &rh, extra, &extra_len, Timeout + 250UL);
  if (rc == STATUS_NOERROR || rc == ERR_BUFFER_EMPTY) {
    while (i < rh.detail && i < *pNumMsgs && off + sizeof(RpcWireMsg) <= extra_len) {
      RpcWireMsg wm;
      memcpy(&wm, &extra[off], sizeof(wm));
      off += sizeof(wm);
      if (off + wm.data_size > extra_len || wm.data_size > 4128U) break;
      memset(&pMsg[i], 0, sizeof(PASSTHRU_MSG));
      pMsg[i].ProtocolID = wm.protocol_id;
      pMsg[i].RxStatus = wm.rx_status;
      pMsg[i].TxFlags = wm.tx_flags;
      pMsg[i].Timestamp = wm.timestamp_us;
      pMsg[i].DataSize = wm.data_size;
      pMsg[i].ExtraDataIndex = wm.data_size;
      memcpy(pMsg[i].Data, &extra[off], wm.data_size);
      off += wm.data_size;
      i++;
    }
    *pNumMsgs = i;
  }
  LeaveCriticalSection(&g_lock);
  return rc;
}

long __stdcall PassThruWriteMsgs(unsigned long ChannelID, PASSTHRU_MSG *pMsg,
                                 unsigned long *pNumMsgs, unsigned long Timeout) {
  static uint8_t buf[4200];
  RpcRspHdr rh;
  unsigned long req_cnt, sent = 0, idx;
  long rc = STATUS_NOERROR;

  if (!pMsg || !pNumMsgs) {
    set_err("NULL parameter passed to PassThruWriteMsgs");
    return ERR_NULL_PARAMETER;
  }
  req_cnt = *pNumMsgs;
  *pNumMsgs = 0;

  EnterCriticalSection(&g_lock);
  if (g_hSerial == INVALID_HANDLE_VALUE) {
    LeaveCriticalSection(&g_lock);
    set_err("J2534 device not connected");
    return ERR_DEVICE_NOT_CONNECTED;
  }

  for (idx = 0; idx < req_cnt; ++idx) {
    RpcWireMsg wm;
    uint32_t hdr32[2];
    uint16_t plen;
    uint32_t acked_this = 0;
    uint16_t reason = 0;
    DWORD rpc_wait;

    if (pMsg[idx].DataSize < 4UL || pMsg[idx].DataSize > 4128UL) {
      set_err("Invalid PASSTHRU_MSG DataSize");
      rc = ERR_INVALID_MSG;
      break;
    }
    hdr32[0] = ChannelID;
    hdr32[1] = Timeout;
    wm.protocol_id = pMsg[idx].ProtocolID;
    wm.rx_status = 0;
    wm.tx_flags = pMsg[idx].TxFlags;
    wm.timestamp_us = 0;
    wm.extra_data_index = 0;
    wm.data_size = (uint16_t)pMsg[idx].DataSize;
    memcpy(buf, hdr32, 8);
    memcpy(&buf[8], &wm, sizeof(wm));
    memcpy(&buf[8 + sizeof(wm)], pMsg[idx].Data, wm.data_size);
    plen = (uint16_t)(8U + sizeof(wm) + wm.data_size);

    memset(&rh, 0, sizeof(rh));
    rpc_wait = ((Timeout > 1200UL) ? Timeout : 1200UL) + 500UL;
    rc = rpc_exchange(OP_WRITE_MSGS, buf, plen, &rh, NULL, NULL, rpc_wait);
    acked_this = (uint32_t)(rh.detail & 0xFFFFUL);
    reason     = (uint16_t)((rh.detail >> 16) & 0xFFFFUL);

    if (rc != STATUS_NOERROR || acked_this == 0UL) {
      if (rc == STATUS_NOERROR) rc = ERR_FAILED;
      if (reason == 0xAC00U) {
        set_err("CAN TX failed: no ACK from any peer on CAN bus (ERR_TIMEOUT)");
      } else if (reason == 0xFC30U) {
        set_err("ISO15765 TX aborted: timed out waiting for ECU 0x30 Flow Control (N_Bs 1000 ms)");
      } else if (reason == 0xFC31U) {
        set_err("ISO15765 TX aborted: exceeded maximum ECU 0x31 Flow Control WAIT frames");
      } else if (reason == 0xFC32U) {
        set_err("ISO15765 TX aborted: ECU returned 0x32 Flow Control OVERFLOW");
      } else if (reason == 0xCF00U) {
        set_err("ISO15765 Consecutive Frame TX failed: lost CAN bus ACK");
      } else if (reason == 0xB0FFU) {
        set_err("CAN controller in Bus-Off state; TX aborted and controller recovered");
      } else if (rc == ERR_BUFFER_FULL) {
        set_err("CAN/ISO15765 TX buffer full");
      } else if (rc == ERR_TIMEOUT) {
        set_err("PassThruWriteMsgs timed out waiting for CAN ACK or ISO-TP 0x30 Flow Control");
      } else if (rc == ERR_INVALID_CHANNEL_ID) {
        set_err("Invalid ChannelID in PassThruWriteMsgs");
      } else {
        set_err("PassThruWriteMsgs hardware transmission failed");
      }
      break;
    }
    sent += acked_this;
  }
  *pNumMsgs = sent;
  LeaveCriticalSection(&g_lock);
  return rc;
}

long __stdcall PassThruStartPeriodicMsg(unsigned long ChannelID, PASSTHRU_MSG *pMsg,
                                        unsigned long *pMsgID, unsigned long TimeInterval) {
  RpcPeriodicReq req;
  RpcRspHdr rh;
  long rc;
  if (!pMsg || !pMsgID) return ERR_NULL_PARAMETER;
  if (pMsg->DataSize > 16UL) return ERR_INVALID_MSG;
  memset(&req, 0, sizeof(req));
  req.channel_id = ChannelID;
  req.interval_ms = TimeInterval;
  req.tx_flags = pMsg->TxFlags;
  req.data_size = (uint16_t)pMsg->DataSize;
  memcpy(req.data, pMsg->Data, req.data_size);
  EnterCriticalSection(&g_lock);
  rc = rpc_exchange(OP_START_PERIODIC, &req, sizeof(req), &rh, NULL, NULL, 300);
  if (rc == STATUS_NOERROR) *pMsgID = rh.detail;
  LeaveCriticalSection(&g_lock);
  return rc;
}

long __stdcall PassThruStopPeriodicMsg(unsigned long ChannelID, unsigned long MsgID) {
  uint32_t req[2] = {ChannelID, MsgID};
  RpcRspHdr rh;
  long rc;
  EnterCriticalSection(&g_lock);
  rc = rpc_exchange(OP_STOP_PERIODIC, req, sizeof(req), &rh, NULL, NULL, 300);
  LeaveCriticalSection(&g_lock);
  return rc;
}

long __stdcall PassThruStartMsgFilter(unsigned long ChannelID, unsigned long FilterType,
                                      PASSTHRU_MSG *pMaskMsg, PASSTHRU_MSG *pPatternMsg,
                                      PASSTHRU_MSG *pFlowControlMsg, unsigned long *pFilterID) {
  RpcFilterReq req;
  RpcRspHdr rh;
  long rc;
  if (!pMaskMsg || !pPatternMsg || !pFilterID) return ERR_NULL_PARAMETER;
  if (FilterType == FLOW_CONTROL_FILTER && !pFlowControlMsg) return ERR_NULL_PARAMETER;
  memset(&req, 0, sizeof(req));
  req.channel_id = ChannelID;
  req.filter_type = FilterType;
  req.mask_len = (uint16_t)((pMaskMsg->DataSize <= 12UL) ? pMaskMsg->DataSize : 12UL);
  req.pattern_len = (uint16_t)((pPatternMsg->DataSize <= 12UL) ? pPatternMsg->DataSize : 12UL);
  memcpy(req.mask, pMaskMsg->Data, req.mask_len);
  memcpy(req.pattern, pPatternMsg->Data, req.pattern_len);
  if (pFlowControlMsg) {
    req.fc_len = (uint16_t)((pFlowControlMsg->DataSize <= 12UL) ? pFlowControlMsg->DataSize : 12UL);
    memcpy(req.flow_control, pFlowControlMsg->Data, req.fc_len);
  }
  EnterCriticalSection(&g_lock);
  rc = rpc_exchange(OP_START_FILTER, &req, sizeof(req), &rh, NULL, NULL, 300);
  if (rc == STATUS_NOERROR) *pFilterID = rh.detail;
  LeaveCriticalSection(&g_lock);
  return rc;
}

long __stdcall PassThruStopMsgFilter(unsigned long ChannelID, unsigned long FilterID) {
  uint32_t req[2] = {ChannelID, FilterID};
  RpcRspHdr rh;
  long rc;
  EnterCriticalSection(&g_lock);
  rc = rpc_exchange(OP_STOP_FILTER, req, sizeof(req), &rh, NULL, NULL, 300);
  LeaveCriticalSection(&g_lock);
  return rc;
}

long __stdcall PassThruSetProgrammingVoltage(unsigned long DeviceID, unsigned long PinNumber,
                                             unsigned long Voltage) {
  (void)DeviceID; (void)PinNumber; (void)Voltage;
  set_err("Programming voltage not supported on OBD-II interface");
  return ERR_NOT_SUPPORTED;
}

long __stdcall PassThruReadVersion(unsigned long DeviceID, char *pFirmwareVersion,
                                   char *pDllVersion, char *pApiVersion) {
  uint8_t vers[240];
  uint16_t vlen = sizeof(vers);
  RpcRspHdr rh;
  long rc;
  if (!pFirmwareVersion || !pDllVersion || !pApiVersion) return ERR_NULL_PARAMETER;
  if (DeviceID != g_device_id) return ERR_INVALID_DEVICE_ID;
  memset(vers, 0, sizeof(vers));
  EnterCriticalSection(&g_lock);
  rc = rpc_exchange(OP_READ_VERSION, NULL, 0, &rh, vers, &vlen, 300);
  LeaveCriticalSection(&g_lock);
  if (rc == STATUS_NOERROR && vlen >= 240U) {
    strncpy(pFirmwareVersion, (const char *)&vers[0], 79);   pFirmwareVersion[79] = '\0';
    strncpy(pDllVersion,      (const char *)&vers[80], 79);  pDllVersion[79] = '\0';
    strncpy(pApiVersion,      (const char *)&vers[160], 79); pApiVersion[79] = '\0';
  }
  return rc;
}

long __stdcall PassThruGetLastError(char *pErrorDescription) {
  if (!pErrorDescription) return ERR_NULL_PARAMETER;
  strncpy(pErrorDescription, g_last_err, 79);
  pErrorDescription[79] = '\0';
  return STATUS_NOERROR;
}

long __stdcall PassThruIoctl(unsigned long ChannelID, unsigned long IoctlID,
                             void *pInput, void *pOutput) {
  RpcIoctlReq req;
  RpcRspHdr rh;
  uint8_t extra[64];
  uint16_t elen = sizeof(extra);
  long rc = STATUS_NOERROR;

  memset(&req, 0, sizeof(req));
  req.channel_id = ChannelID;
  req.ioctl_id = IoctlID;

  EnterCriticalSection(&g_lock);
  if (IoctlID == READ_VBATT) {
    if (!pOutput) { LeaveCriticalSection(&g_lock); return ERR_NULL_PARAMETER; }
    rc = rpc_exchange(OP_IOCTL, &req, sizeof(req), &rh, NULL, NULL, 300);
    if (rc == STATUS_NOERROR) *(unsigned long *)pOutput = rh.detail;
  } else if (IoctlID == GET_CONFIG || IoctlID == SET_CONFIG) {
    SCONFIG_LIST *list = (SCONFIG_LIST *)pInput;
    unsigned long i;
    if (!list || !list->ConfigPtr) { LeaveCriticalSection(&g_lock); return ERR_NULL_PARAMETER; }
    for (i = 0; i < list->NumOfParams; ++i) {
      req.param_id = list->ConfigPtr[i].Parameter;
      req.param_val = list->ConfigPtr[i].Value;
      rc = rpc_exchange(OP_IOCTL, &req, sizeof(req), &rh, NULL, NULL, 300);
      if (rc != STATUS_NOERROR) break;
      if (IoctlID == GET_CONFIG) list->ConfigPtr[i].Value = rh.detail;
    }
  } else if (IoctlID == FIVE_BAUD_INIT) {
    SBYTE_ARRAY *in_arr = (SBYTE_ARRAY *)pInput;
    SBYTE_ARRAY *out_arr = (SBYTE_ARRAY *)pOutput;
    if (!in_arr || !in_arr->BytePtr || !out_arr || !out_arr->BytePtr) {
      LeaveCriticalSection(&g_lock);
      return ERR_NULL_PARAMETER;
    }
    req.extra_len = 1;
    req.extra[0] = in_arr->BytePtr[0];
    rc = rpc_exchange(OP_IOCTL, &req, sizeof(req), &rh, extra, &elen, 3500);
    if (rc == STATUS_NOERROR && elen >= 2) {
      out_arr->BytePtr[0] = extra[0];
      out_arr->BytePtr[1] = extra[1];
      out_arr->NumOfBytes = 2;
    }
  } else if (IoctlID == FAST_INIT) {
    PASSTHRU_MSG *in_msg = (PASSTHRU_MSG *)pInput;
    PASSTHRU_MSG *out_msg = (PASSTHRU_MSG *)pOutput;
    if (!in_msg || !out_msg) { LeaveCriticalSection(&g_lock); return ERR_NULL_PARAMETER; }
    req.extra_len = (uint16_t)((in_msg->DataSize <= 32UL) ? in_msg->DataSize : 32UL);
    memcpy(req.extra, in_msg->Data, req.extra_len);
    rc = rpc_exchange(OP_IOCTL, &req, sizeof(req), &rh, extra, &elen, 1500);
    if (rc == STATUS_NOERROR) {
      out_msg->DataSize = elen;
      memcpy(out_msg->Data, extra, elen);
    }
  } else {
    rc = rpc_exchange(OP_IOCTL, &req, sizeof(req), &rh, NULL, NULL, 300);
  }
  LeaveCriticalSection(&g_lock);
  return rc;
}
