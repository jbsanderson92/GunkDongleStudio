/*
 * GunkDong(TM) v2.1.0 - Dependency-Free 32-Bit Windows SAE J2534-1/2 PassThru DLL
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Native GM Tech2Win ISO 22900-2 (GunkDongleDPDU.dll) & SAE J2534-1/2 (v2.1.0) Compliance:
 *   - Single thread-safe serial stream reader & async RX demuxer (CRITICAL_SECTION):
 *     NEVER calls PurgeComm(PURGE_RXCLEAR) during RPC commands and NEVER discards
 *     arriving async CAN_RX / KLINE_RX (OP_EVT_RX_MSG = 0xE5) packets while waiting
 *     for synchronous rx_seq == expected_seq replies!
 *   - Per-channel RX ring buffers (256 frames/channel + 4,128 B ISO-TP big slot)
 *     and local 64-slot PASS/BLOCK filter table (<0.05 ms PassThruReadMsgs / filter setup).
 *   - Concurrent HS-CAN (500000) + SW-CAN (33333, 0x8008, DLC=0 12V HVWU 0x100),
 *     clean MS-CAN (0x030B / 95238) ERR_NOT_SUPPORTED rejection, and Dual K-Line
 *     (Pin 7 + Saab Pin 8, TLIN1027 TX->RX echo honesty, Fast Init + KW82 5-Baud Init).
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
#define OP_EVT_RX_MSG       0xE5U

#define DETAIL_KLINE_UNPOPULATED 0x4B30UL
#define DETAIL_MSCAN_UNSUPPORTED 0x030BUL

#define DLL_MAX_CHANNELS    8
#define DLL_MAX_FILTERS     64
#define DLL_RX_RING_DEPTH   256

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

typedef struct {
  BOOL          active;
  unsigned long id;
  unsigned long type;
  BOOL          on_device;
  unsigned long hw_id;
  uint8_t       mask_len;
  uint8_t       mask[12];
  uint8_t       pattern[12];
} DllFilterSlot;

typedef struct {
  unsigned long protocol_id;
  unsigned long rx_status;
  unsigned long timestamp_us;
  uint16_t      data_size;
  uint8_t       data[280];
} DllSmallRxMsg;

typedef struct {
  BOOL          occupied;
  unsigned long protocol_id;
  unsigned long rx_status;
  unsigned long timestamp_us;
  uint16_t      data_size;
  uint8_t       data[4128];
} DllBigRxMsg;

typedef struct {
  BOOL          active;
  unsigned long channel_id;
  unsigned long protocol_id;
  unsigned long flags;
  unsigned long baudrate;
  BOOL          loopback;
  BOOL          is_kline;
  BOOL          is_isotp;
  DllFilterSlot filters[DLL_MAX_FILTERS];
  DllSmallRxMsg rx_ring[DLL_RX_RING_DEPTH];
  uint16_t      rx_head;
  uint16_t      rx_tail;
  DllBigRxMsg   big_rx;
} DllChannel;

static CRITICAL_SECTION g_lock;
static BOOL             g_lock_init = FALSE;
static HANDLE           g_hSerial   = INVALID_HANDLE_VALUE;
static unsigned long    g_device_id = 0;
static uint8_t          g_seq       = 1;
static unsigned long    g_next_fid  = 1000UL;
static char             g_last_err[80] = "No error";

static DllChannel       g_channels[DLL_MAX_CHANNELS];
static uint8_t          g_stream_buf[16384];
static size_t           g_stream_len = 0;
static LARGE_INTEGER    g_qpf = {{0}};

static void set_err(const char *msg) {
  strncpy(g_last_err, msg ? msg : "Unknown error", sizeof(g_last_err) - 1);
  g_last_err[sizeof(g_last_err) - 1] = '\0';
}

static double qpc_ms(void) {
  LARGE_INTEGER now;
  if (g_qpf.QuadPart == 0) {
    QueryPerformanceFrequency(&g_qpf);
  }
  QueryPerformanceCounter(&now);
  return (double)now.QuadPart * 1000.0 / (double)g_qpf.QuadPart;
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

static void reset_dll_channels(void) {
  memset(g_channels, 0, sizeof(g_channels));
  g_stream_len = 0;
}

static DllChannel *find_dll_channel(unsigned long ch_id) {
  int i;
  if (ch_id == 0) return NULL;
  for (i = 0; i < DLL_MAX_CHANNELS; ++i) {
    if (g_channels[i].active && g_channels[i].channel_id == ch_id) {
      return &g_channels[i];
    }
  }
  return NULL;
}

static DllChannel *alloc_dll_channel(unsigned long ch_id, unsigned long proto_id,
                                     unsigned long flags, unsigned long baud) {
  int i;
  DllChannel *existing = find_dll_channel(ch_id);
  if (existing) {
    memset(existing, 0, sizeof(*existing));
    existing->active      = TRUE;
    existing->channel_id  = ch_id;
    existing->protocol_id = proto_id;
    existing->flags       = flags;
    existing->baudrate    = baud;
    existing->loopback    = FALSE;
    existing->is_kline    = (proto_id == ISO9141 || proto_id == ISO14230 ||
                             proto_id == ISO9141_PS || proto_id == ISO14230_PS);
    existing->is_isotp    = (proto_id == ISO15765 || proto_id == ISO15765_PS ||
                             proto_id == SW_ISO15765_PS);
    return existing;
  }
  for (i = 0; i < DLL_MAX_CHANNELS; ++i) {
    if (!g_channels[i].active) {
      memset(&g_channels[i], 0, sizeof(g_channels[i]));
      g_channels[i].active      = TRUE;
      g_channels[i].channel_id  = ch_id;
      g_channels[i].protocol_id = proto_id;
      g_channels[i].flags       = flags;
      g_channels[i].baudrate    = baud;
      g_channels[i].loopback    = FALSE;
      g_channels[i].is_kline    = (proto_id == ISO9141 || proto_id == ISO14230 ||
                                   proto_id == ISO9141_PS || proto_id == ISO14230_PS);
      g_channels[i].is_isotp    = (proto_id == ISO15765 || proto_id == ISO15765_PS ||
                                   proto_id == SW_ISO15765_PS);
      return &g_channels[i];
    }
  }
  return NULL;
}

static BOOL dll_check_filters(const DllChannel *dch, const uint8_t *data, uint16_t len) {
  int i;
  uint8_t b;
  BOOL has_pass = FALSE;
  BOOL passed   = FALSE;

  for (i = 0; i < DLL_MAX_FILTERS; ++i) {
    const DllFilterSlot *f = &dch->filters[i];
    uint8_t cmp_len;
    BOOL match = TRUE;
    if (!f->active) continue;

    cmp_len = (f->mask_len <= len) ? f->mask_len : (uint8_t)len;
    for (b = 0; b < cmp_len; ++b) {
      if ((data[b] & f->mask[b]) != (f->pattern[b] & f->mask[b])) {
        match = FALSE;
        break;
      }
    }
    if (f->type == BLOCK_FILTER && match) {
      return FALSE;
    }
    if (f->type == PASS_FILTER || f->type == FLOW_CONTROL_FILTER) {
      has_pass = TRUE;
      if (match) {
        passed = TRUE;
      }
    }
  }
  return has_pass ? passed : FALSE;
}

static void dll_push_rx_msg(DllChannel *dch, unsigned long proto_id, unsigned long rx_status,
                            unsigned long ts_us, const uint8_t *data, uint16_t len) {
  if (!dch || !dch->active) return;
  /* Strict LOOPBACK == 0 guard: NEVER echo TX_MSG_TYPE frames when loopback is disabled! */
  if ((rx_status & TX_MSG_TYPE) != 0UL && !dch->loopback) {
    return;
  }
  if ((rx_status & TX_MSG_TYPE) == 0UL && !dll_check_filters(dch, data, len)) {
    return;
  }

  if (len > sizeof(dch->rx_ring[0].data)) {
    if (len <= sizeof(dch->big_rx.data)) {
      dch->big_rx.occupied     = TRUE;
      dch->big_rx.protocol_id  = proto_id;
      dch->big_rx.rx_status    = rx_status;
      dch->big_rx.timestamp_us = ts_us;
      dch->big_rx.data_size    = len;
      memcpy(dch->big_rx.data, data, len);
    }
    return;
  }

  {
    uint16_t next = (uint16_t)((dch->rx_head + 1U) % DLL_RX_RING_DEPTH);
    DllSmallRxMsg *slot;
    if (next == dch->rx_tail) {
      dch->rx_tail = (uint16_t)((dch->rx_tail + 1U) % DLL_RX_RING_DEPTH);
    }
    slot = &dch->rx_ring[dch->rx_head];
    slot->protocol_id  = proto_id;
    slot->rx_status    = rx_status;
    slot->timestamp_us = ts_us;
    slot->data_size    = len;
    if (len > 0U && data != NULL) {
      memcpy(slot->data, data, len);
    }
    dch->rx_head = next;
  }
}

static void dll_clear_channel_rx(DllChannel *dch) {
  if (!dch) return;
  dch->rx_head = 0;
  dch->rx_tail = 0;
  dch->big_rx.occupied = FALSE;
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
    signal_studio_yield_event();
    Sleep(10);
  }
  if (h == INVALID_HANDLE_VALUE) return INVALID_HANDLE_VALUE;

  SetupComm(h, 32768, 32768);
  memset(&dcb, 0, sizeof(dcb));
  dcb.DCBlength = sizeof(dcb);
  if (GetCommState(h, &dcb)) {
    dcb.BaudRate    = 115200;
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

  /* Non-blocking chunked reads so PassThruReadMsgs(Timeout=0) takes <50 us! */
  memset(&to, 0, sizeof(to));
  to.ReadIntervalTimeout         = MAXDWORD;
  to.ReadTotalTimeoutMultiplier  = 0;
  to.ReadTotalTimeoutConstant    = 0;
  to.WriteTotalTimeoutMultiplier = 0;
  to.WriteTotalTimeoutConstant   = 250;
  SetCommTimeouts(h, &to);

  /* Purge ONLY once at initial port open — NEVER during active J2534 traffic! */
  PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR);
  g_stream_len = 0;
  return h;
}

/*
 * Single thread-safe stream reader & async RX demuxer (caller MUST hold g_lock):
 *   - Reads available bytes from g_hSerial into g_stream_buf in large chunks.
 *   - Pushes every OP_EVT_RX_MSG (0xE5) packet into its per-channel RX ring buffer.
 *   - If want_sync == TRUE, returns 1 when (expected_op, expected_seq) arrives;
 *     returns -1 on fatal serial error; returns 0 if still waiting.
 */
static int pump_serial_demux(BOOL want_sync, uint8_t expected_op, uint8_t expected_seq,
                             RpcRspHdr *out_rh, uint8_t *out_extra, uint16_t *inout_extra_max,
                             BOOL *out_read_any) {
  DWORD got = 0;
  size_t pos = 0;

  if (out_read_any) *out_read_any = FALSE;
  if (g_hSerial == INVALID_HANDLE_VALUE) return -1;

  if (g_stream_len < sizeof(g_stream_buf)) {
    DWORD room = (DWORD)(sizeof(g_stream_buf) - g_stream_len);
    if (room > 4096UL) room = 4096UL;
    if (!ReadFile(g_hSerial, &g_stream_buf[g_stream_len], room, &got, NULL)) {
      return -1;
    }
    if (got > 0UL) {
      g_stream_len += (size_t)got;
      if (out_read_any) *out_read_any = TRUE;
    }
  }

  while (pos < g_stream_len) {
    RpcHdr rhdr;
    size_t need;
    uint16_t rx_crc, calc_crc;

    if (g_stream_buf[pos] != GD_MAGIC0) {
      pos++;
      continue;
    }
    if ((pos + 1U) >= g_stream_len) {
      break;
    }
    if (g_stream_buf[pos + 1U] != GD_MAGIC1) {
      pos++;
      continue;
    }
    if ((pos + sizeof(RpcHdr)) > g_stream_len) {
      break;
    }

    memcpy(&rhdr, &g_stream_buf[pos], sizeof(rhdr));
    if (rhdr.payload_len > 4200U) {
      pos += 2U;
      continue;
    }
    need = sizeof(RpcHdr) + (size_t)rhdr.payload_len + 2U;
    if ((pos + need) > g_stream_len) {
      break;
    }

    rx_crc   = (uint16_t)g_stream_buf[pos + need - 2U] |
               ((uint16_t)g_stream_buf[pos + need - 1U] << 8);
    calc_crc = crc16_ccitt(&g_stream_buf[pos], (uint32_t)(need - 2U));
    if (rx_crc != calc_crc) {
      pos += 2U;
      continue;
    }

    if (rhdr.op == OP_EVT_RX_MSG) {
      /* Async CAN_RX / ISO-TP / KLINE_RX stream packet -> demux into per-channel RX ring! */
      if (rhdr.payload_len >= (sizeof(uint32_t) + sizeof(RpcWireMsg))) {
        uint32_t ch_id = 0;
        RpcWireMsg wm;
        const uint8_t *pl = &g_stream_buf[pos + sizeof(RpcHdr)];
        memcpy(&ch_id, pl, sizeof(uint32_t));
        memcpy(&wm, pl + sizeof(uint32_t), sizeof(wm));
        if ((sizeof(uint32_t) + sizeof(RpcWireMsg) + wm.data_size) <= rhdr.payload_len &&
            wm.data_size <= 4128U) {
          DllChannel *dch = find_dll_channel(ch_id);
          if (dch) {
            dll_push_rx_msg(dch, wm.protocol_id, wm.rx_status, wm.timestamp_us,
                            pl + sizeof(uint32_t) + sizeof(RpcWireMsg), wm.data_size);
          }
        }
      }
      pos += need;
      continue;
    }

    if (want_sync && rhdr.op == expected_op && rhdr.seq == expected_seq &&
        rhdr.payload_len >= sizeof(RpcRspHdr)) {
      const uint8_t *pl = &g_stream_buf[pos + sizeof(RpcHdr)];
      if (out_rh) {
        memcpy(out_rh, pl, sizeof(RpcRspHdr));
      }
      if (out_extra && inout_extra_max) {
        uint16_t avail  = (uint16_t)(rhdr.payload_len - sizeof(RpcRspHdr));
        uint16_t copy_n = (avail <= *inout_extra_max) ? avail : *inout_extra_max;
        if (copy_n > 0U) {
          memcpy(out_extra, pl + sizeof(RpcRspHdr), copy_n);
        }
        *inout_extra_max = copy_n;
      }
      pos += need;
      if (pos < g_stream_len) {
        memmove(g_stream_buf, &g_stream_buf[pos], g_stream_len - pos);
        g_stream_len -= pos;
      } else {
        g_stream_len = 0;
      }
      return 1;
    }

    /* Stale synchronous reply from an older seq -> consume without touching async RX */
    pos += need;
  }

  if (pos > 0U) {
    if (pos < g_stream_len) {
      memmove(g_stream_buf, &g_stream_buf[pos], g_stream_len - pos);
      g_stream_len -= pos;
    } else {
      g_stream_len = 0;
    }
  }
  return 0;
}

static long rpc_exchange(uint8_t op, const void *payload, uint16_t payload_len,
                         RpcRspHdr *out_rh, uint8_t *out_extra, uint16_t *inout_extra_max,
                         DWORD timeout_ms) {
  static uint8_t tx_buf[4352];
  RpcHdr hdr;
  uint16_t crc;
  DWORD written = 0;
  size_t total_tx;
  double t0, deadline, spin_until;

  if (g_hSerial == INVALID_HANDLE_VALUE) {
    set_err("Gunk Dongle serial handle closed");
    return ERR_DEVICE_NOT_CONNECTED;
  }

  /* Drain & preserve any pending async CAN/K-Line RX frames before sending command! */
  if (pump_serial_demux(FALSE, 0, 0, NULL, NULL, NULL, NULL) < 0) {
    set_err("USB serial read failed");
    return ERR_DEVICE_NOT_CONNECTED;
  }

  const uint8_t expected_seq = ++g_seq;
  const uint8_t expected_op  = (uint8_t)(op | 0x80U);
  hdr.magic0      = GD_MAGIC0;
  hdr.magic1      = GD_MAGIC1;
  hdr.op          = op;
  hdr.seq         = expected_seq;
  hdr.payload_len = payload_len;

  memcpy(tx_buf, &hdr, sizeof(hdr));
  if (payload && payload_len > 0U) {
    memcpy(&tx_buf[sizeof(hdr)], payload, payload_len);
  }
  crc = crc16_ccitt(tx_buf, sizeof(hdr) + payload_len);
  tx_buf[sizeof(hdr) + payload_len]      = (uint8_t)(crc & 0xFFU);
  tx_buf[sizeof(hdr) + payload_len + 1U] = (uint8_t)((crc >> 8) & 0xFFU);
  total_tx = sizeof(hdr) + payload_len + 2U;

  if (!WriteFile(g_hSerial, tx_buf, (DWORD)total_tx, &written, NULL) || written != total_tx) {
    set_err("USB serial write failed");
    return ERR_DEVICE_NOT_CONNECTED;
  }

  t0         = qpc_ms();
  spin_until = t0 + 2.5; /* Sub-ms QPC yield for fast <1 ms USB replies without 15.6 ms Sleep(1) stall */
  deadline   = t0 + (double)timeout_ms + 300.0;

  while (qpc_ms() <= deadline) {
    BOOL read_any = FALSE;
    int st = pump_serial_demux(TRUE, expected_op, expected_seq,
                               out_rh, out_extra, inout_extra_max, &read_any);
    if (st > 0) {
      return (long)out_rh->j2534_err;
    }
    if (st < 0) {
      set_err("USB serial read failed");
      return ERR_DEVICE_NOT_CONNECTED;
    }
    if (!read_any) {
      if (qpc_ms() < spin_until) {
        SwitchToThread();
      } else {
        Sleep(1);
      }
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
    reset_dll_channels();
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

  signal_studio_yield_event();

  EnterCriticalSection(&g_lock);
  if (g_hSerial != INVALID_HANDLE_VALUE) {
    LeaveCriticalSection(&g_lock);
    set_err("Gunk Dongle device already open");
    return ERR_DEVICE_IN_USE;
  }

  reset_dll_channels();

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
        *pDeviceID  = g_device_id;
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
      *pDeviceID  = g_device_id;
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
  g_hSerial   = INVALID_HANDLE_VALUE;
  g_device_id = 0;
  reset_dll_channels();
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

  req.protocol_id = ProtocolID;
  req.flags       = Flags;
  req.baudrate    = Baudrate;

  EnterCriticalSection(&g_lock);
  memset(&rh, 0, sizeof(rh));
  rc = rpc_exchange(OP_CONNECT, &req, sizeof(req), &rh, NULL, NULL, 400);
  if (rc == STATUS_NOERROR) {
    *pChannelID = rh.detail;
    (void)alloc_dll_channel(rh.detail, ProtocolID, Flags, Baudrate);
  } else if (rh.detail == DETAIL_MSCAN_UNSUPPORTED) {
    set_err("MS-CAN (95238 bps / pins 3/11) not supported on Gunk Dongle hardware");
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
  DllChannel *dch;

  EnterCriticalSection(&g_lock);
  dch = find_dll_channel(ChannelID);
  if (dch) {
    dch->active = FALSE;
    dll_clear_channel_rx(dch);
  }
  rc = rpc_exchange(OP_DISCONNECT, &ch, sizeof(ch), &rh, NULL, NULL, 300);
  LeaveCriticalSection(&g_lock);
  return rc;
}

long __stdcall PassThruReadMsgs(unsigned long ChannelID, PASSTHRU_MSG *pMsg,
                                unsigned long *pNumMsgs, unsigned long Timeout) {
  DllChannel *dch;
  unsigned long max_msgs, count = 0;
  double deadline;

  if (!pMsg || !pNumMsgs) {
    set_err("NULL parameter passed to PassThruReadMsgs");
    return ERR_NULL_PARAMETER;
  }
  max_msgs  = *pNumMsgs;
  *pNumMsgs = 0;

  EnterCriticalSection(&g_lock);
  if (g_hSerial == INVALID_HANDLE_VALUE) {
    LeaveCriticalSection(&g_lock);
    set_err("Gunk Dongle device not connected");
    return ERR_DEVICE_NOT_CONNECTED;
  }
  dch = find_dll_channel(ChannelID);
  if (!dch) {
    LeaveCriticalSection(&g_lock);
    set_err("Invalid ChannelID in PassThruReadMsgs");
    return ERR_INVALID_CHANNEL_ID;
  }
  if (max_msgs == 0UL) {
    LeaveCriticalSection(&g_lock);
    return STATUS_NOERROR;
  }

  deadline = qpc_ms() + (double)Timeout;
  for (;;) {
    BOOL read_any = FALSE;
    if (pump_serial_demux(FALSE, 0, 0, NULL, NULL, NULL, &read_any) < 0) {
      LeaveCriticalSection(&g_lock);
      set_err("USB serial read failed");
      return ERR_DEVICE_NOT_CONNECTED;
    }

    if (dch->big_rx.occupied && count < max_msgs) {
      memset(&pMsg[count], 0, sizeof(PASSTHRU_MSG));
      pMsg[count].ProtocolID     = dch->big_rx.protocol_id;
      pMsg[count].RxStatus       = dch->big_rx.rx_status;
      pMsg[count].TxFlags        = 0UL;
      pMsg[count].Timestamp      = dch->big_rx.timestamp_us;
      pMsg[count].DataSize       = dch->big_rx.data_size;
      pMsg[count].ExtraDataIndex = dch->big_rx.data_size;
      memcpy(pMsg[count].Data, dch->big_rx.data, dch->big_rx.data_size);
      dch->big_rx.occupied = FALSE;
      count++;
    }

    while (dch->rx_tail != dch->rx_head && count < max_msgs) {
      DllSmallRxMsg *qm = &dch->rx_ring[dch->rx_tail];
      memset(&pMsg[count], 0, sizeof(PASSTHRU_MSG));
      pMsg[count].ProtocolID     = qm->protocol_id;
      pMsg[count].RxStatus       = qm->rx_status;
      pMsg[count].TxFlags        = 0UL;
      pMsg[count].Timestamp      = qm->timestamp_us;
      pMsg[count].DataSize       = qm->data_size;
      pMsg[count].ExtraDataIndex = qm->data_size;
      if (qm->data_size > 0U) {
        memcpy(pMsg[count].Data, qm->data, qm->data_size);
      }
      dch->rx_tail = (uint16_t)((dch->rx_tail + 1U) % DLL_RX_RING_DEPTH);
      count++;
    }

    if (count > 0UL || Timeout == 0UL || qpc_ms() >= deadline) {
      break;
    }
    if (!read_any) {
      Sleep(1);
    }
  }

  *pNumMsgs = count;
  LeaveCriticalSection(&g_lock);
  return (count > 0UL) ? STATUS_NOERROR : ERR_BUFFER_EMPTY;
}

long __stdcall PassThruWriteMsgs(unsigned long ChannelID, PASSTHRU_MSG *pMsg,
                                 unsigned long *pNumMsgs, unsigned long Timeout) {
  static uint8_t buf[4200];
  RpcRspHdr rh;
  DllChannel *dch;
  unsigned long req_cnt, sent = 0, idx;
  long rc = STATUS_NOERROR;

  if (!pMsg || !pNumMsgs) {
    set_err("NULL parameter passed to PassThruWriteMsgs");
    return ERR_NULL_PARAMETER;
  }
  req_cnt   = *pNumMsgs;
  *pNumMsgs = 0;

  EnterCriticalSection(&g_lock);
  if (g_hSerial == INVALID_HANDLE_VALUE) {
    LeaveCriticalSection(&g_lock);
    set_err("J2534 device not connected");
    return ERR_DEVICE_NOT_CONNECTED;
  }
  dch = find_dll_channel(ChannelID);
  if (!dch) {
    LeaveCriticalSection(&g_lock);
    set_err("Invalid ChannelID in PassThruWriteMsgs");
    return ERR_INVALID_CHANNEL_ID;
  }

  for (idx = 0; idx < req_cnt; ++idx) {
    RpcWireMsg wm;
    uint32_t hdr32[2];
    uint16_t plen;
    uint32_t acked_this = 0;
    uint16_t reason = 0;
    DWORD rpc_wait;
    unsigned long min_sz = dch->is_kline ? 1UL : (dch->is_isotp ? 5UL : 4UL);
    /* Classic ISO 15765-2 12-bit FF_DL supports at most 4095 PDU bytes (+ 4-byte CAN ID = 4099) */
    unsigned long max_sz = dch->is_kline ? 298UL : (dch->is_isotp ? 4099UL : 12UL);

    if (pMsg[idx].DataSize < min_sz || pMsg[idx].DataSize > max_sz) {
      set_err("Invalid PASSTHRU_MSG DataSize for channel protocol");
      rc = ERR_INVALID_MSG;
      break;
    }

    hdr32[0]            = ChannelID;
    hdr32[1]            = Timeout;
    wm.protocol_id      = pMsg[idx].ProtocolID;
    wm.rx_status        = 0;
    wm.tx_flags         = pMsg[idx].TxFlags;
    wm.timestamp_us     = 0;
    wm.extra_data_index = 0;
    wm.data_size        = (uint16_t)pMsg[idx].DataSize;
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
      if (reason == DETAIL_KLINE_UNPOPULATED) {
        set_err("K-Line transceiver not populated");
      } else if (reason == DETAIL_MSCAN_UNSUPPORTED) {
        set_err("MS-CAN (J1962 pins 3/11, 0x030B) not supported on Gunk Dongle hardware");
      } else if (reason == 0xAC00U) {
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
        set_err("PassThruWriteMsgs timed out waiting for bus ACK or Flow Control");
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
  req.channel_id  = ChannelID;
  req.interval_ms = TimeInterval;
  req.tx_flags    = pMsg->TxFlags;
  req.data_size   = (uint16_t)pMsg->DataSize;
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
  DllChannel *dch;
  DllFilterSlot *slot = NULL;
  int i;

  if (!pMaskMsg || !pPatternMsg || !pFilterID) {
    set_err("NULL parameter passed to PassThruStartMsgFilter");
    return ERR_NULL_PARAMETER;
  }
  if (FilterType == FLOW_CONTROL_FILTER && !pFlowControlMsg) {
    set_err("pFlowControlMsg is NULL for FLOW_CONTROL_FILTER");
    return ERR_NULL_PARAMETER;
  }

  EnterCriticalSection(&g_lock);
  dch = find_dll_channel(ChannelID);
  if (!dch) {
    LeaveCriticalSection(&g_lock);
    set_err("Invalid ChannelID in PassThruStartMsgFilter");
    return ERR_INVALID_CHANNEL_ID;
  }

  for (i = 0; i < DLL_MAX_FILTERS; ++i) {
    if (!dch->filters[i].active) {
      slot = &dch->filters[i];
      break;
    }
  }
  if (!slot) {
    LeaveCriticalSection(&g_lock);
    set_err("Exceeded maximum message filters on channel");
    return ERR_EXCEEDED_LIMIT;
  }

  memset(slot, 0, sizeof(*slot));
  slot->type     = FilterType;
  slot->mask_len = (uint8_t)((pMaskMsg->DataSize <= 12UL) ? pMaskMsg->DataSize : 12UL);
  memcpy(slot->mask, pMaskMsg->Data, slot->mask_len);
  memcpy(slot->pattern, pPatternMsg->Data,
         (pPatternMsg->DataSize <= 12UL) ? pPatternMsg->DataSize : 12UL);

  /* Only hardware ISO-TP FLOW_CONTROL_FILTER requires an on-chip C6 filter sync;
     raw CAN / SW-CAN / K-Line PASS_FILTER & BLOCK_FILTER execute locally in <0.02 ms! */
  if (FilterType == FLOW_CONTROL_FILTER || dch->is_isotp) {
    RpcFilterReq req;
    RpcRspHdr rh;
    long rc;
    memset(&req, 0, sizeof(req));
    req.channel_id  = ChannelID;
    req.filter_type = FilterType;
    req.mask_len    = slot->mask_len;
    req.pattern_len = (uint16_t)((pPatternMsg->DataSize <= 12UL) ? pPatternMsg->DataSize : 12UL);
    memcpy(req.mask, slot->mask, req.mask_len);
    memcpy(req.pattern, slot->pattern, req.pattern_len);
    if (pFlowControlMsg) {
      req.fc_len = (uint16_t)((pFlowControlMsg->DataSize <= 12UL) ? pFlowControlMsg->DataSize : 12UL);
      memcpy(req.flow_control, pFlowControlMsg->Data, req.fc_len);
    }
    rc = rpc_exchange(OP_START_FILTER, &req, sizeof(req), &rh, NULL, NULL, 300);
    if (rc != STATUS_NOERROR) {
      LeaveCriticalSection(&g_lock);
      set_err("Failed starting hardware ISO15765 message filter");
      return rc;
    }
    slot->on_device = TRUE;
    slot->hw_id     = rh.detail;
  }

  slot->active = TRUE;
  slot->id     = g_next_fid++;
  *pFilterID   = slot->id;
  LeaveCriticalSection(&g_lock);
  return STATUS_NOERROR;
}

long __stdcall PassThruStopMsgFilter(unsigned long ChannelID, unsigned long FilterID) {
  DllChannel *dch;
  int i;

  EnterCriticalSection(&g_lock);
  dch = find_dll_channel(ChannelID);
  if (!dch) {
    LeaveCriticalSection(&g_lock);
    return ERR_INVALID_CHANNEL_ID;
  }
  for (i = 0; i < DLL_MAX_FILTERS; ++i) {
    if (dch->filters[i].active && dch->filters[i].id == FilterID) {
      BOOL was_on_dev = dch->filters[i].on_device;
      unsigned long hw_id = dch->filters[i].hw_id;
      dch->filters[i].active = FALSE;
      if (was_on_dev) {
        uint32_t req[2] = {ChannelID, hw_id};
        RpcRspHdr rh;
        (void)rpc_exchange(OP_STOP_FILTER, req, sizeof(req), &rh, NULL, NULL, 250);
      }
      LeaveCriticalSection(&g_lock);
      return STATUS_NOERROR;
    }
  }
  LeaveCriticalSection(&g_lock);
  return ERR_INVALID_FILTER_ID;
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
    strncpy(pDllVersion,      J2534_DLL_VERSION, 79);        pDllVersion[79] = '\0';
    strncpy(pApiVersion,      J2534_API_VERSION, 79);        pApiVersion[79] = '\0';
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
  uint8_t extra[96];
  uint16_t elen = sizeof(extra);
  long rc = STATUS_NOERROR;
  DllChannel *dch;

  memset(&req, 0, sizeof(req));
  memset(&rh, 0, sizeof(rh));
  req.channel_id = ChannelID;
  req.ioctl_id   = IoctlID;

  EnterCriticalSection(&g_lock);
  dch = find_dll_channel(ChannelID);

  if (IoctlID == READ_VBATT) {
    if (!pOutput) { LeaveCriticalSection(&g_lock); return ERR_NULL_PARAMETER; }
    rc = rpc_exchange(OP_IOCTL, &req, sizeof(req), &rh, NULL, NULL, 300);
    if (rc == STATUS_NOERROR) *(unsigned long *)pOutput = rh.detail;
  } else if (IoctlID == CLEAR_RX_BUFFER) {
    if (!dch) { LeaveCriticalSection(&g_lock); return ERR_INVALID_CHANNEL_ID; }
    (void)pump_serial_demux(FALSE, 0, 0, NULL, NULL, NULL, NULL);
    dll_clear_channel_rx(dch);
    if (dch->is_kline || dch->is_isotp) {
      rc = rpc_exchange(OP_IOCTL, &req, sizeof(req), &rh, NULL, NULL, 250);
    }
  } else if (IoctlID == CLEAR_MSG_FILTERS) {
    if (!dch) { LeaveCriticalSection(&g_lock); return ERR_INVALID_CHANNEL_ID; }
    memset(dch->filters, 0, sizeof(dch->filters));
    if (dch->is_isotp) {
      rc = rpc_exchange(OP_IOCTL, &req, sizeof(req), &rh, NULL, NULL, 250);
    }
  } else if (IoctlID == GET_CONFIG || IoctlID == SET_CONFIG) {
    SCONFIG_LIST *list = (SCONFIG_LIST *)pInput;
    unsigned long i;
    if (!dch) { LeaveCriticalSection(&g_lock); return ERR_INVALID_CHANNEL_ID; }
    if (!list || (list->NumOfParams > 0UL && !list->ConfigPtr)) {
      LeaveCriticalSection(&g_lock);
      return ERR_NULL_PARAMETER;
    }
    for (i = 0; i < list->NumOfParams; ++i) {
      req.param_id  = list->ConfigPtr[i].Parameter;
      req.param_val = list->ConfigPtr[i].Value;
      memset(&rh, 0, sizeof(rh));
      rc = rpc_exchange(OP_IOCTL, &req, sizeof(req), &rh, NULL, NULL, 300);
      if (rc != STATUS_NOERROR) {
        if (rh.detail == DETAIL_MSCAN_UNSUPPORTED) {
          set_err("MS-CAN (J1962 pins 3/11, 0x030B) not supported on Gunk Dongle hardware");
        } else {
          set_err("SET_CONFIG / GET_CONFIG rejected unsupported parameter or pin mapping");
        }
        break;
      }
      if (IoctlID == SET_CONFIG) {
        if (req.param_id == LOOPBACK)  dch->loopback = (req.param_val != 0UL);
        if (req.param_id == DATA_RATE) dch->baudrate = req.param_val;
      } else {
        list->ConfigPtr[i].Value = rh.detail;
      }
    }
  } else if (IoctlID == FIVE_BAUD_INIT) {
    SBYTE_ARRAY *in_arr  = (SBYTE_ARRAY *)pInput;
    SBYTE_ARRAY *out_arr = (SBYTE_ARRAY *)pOutput;
    if (!dch) { LeaveCriticalSection(&g_lock); return ERR_INVALID_CHANNEL_ID; }
    if (!in_arr || !in_arr->BytePtr || !out_arr || !out_arr->BytePtr) {
      LeaveCriticalSection(&g_lock);
      return ERR_NULL_PARAMETER;
    }
    req.extra_len = 1;
    req.extra[0]  = in_arr->BytePtr[0];
    rc = rpc_exchange(OP_IOCTL, &req, sizeof(req), &rh, extra, &elen, 4000);
    if (rc == STATUS_NOERROR && elen >= 2U) {
      if (rh.detail != 0UL) dch->baudrate = rh.detail;
      out_arr->BytePtr[0] = extra[0];
      out_arr->BytePtr[1] = extra[1];
      out_arr->NumOfBytes = 2;
      (void)pump_serial_demux(FALSE, 0, 0, NULL, NULL, NULL, NULL);
    } else if (rh.detail == DETAIL_KLINE_UNPOPULATED) {
      set_err("K-Line transceiver not populated");
    } else if (rc != STATUS_NOERROR) {
      set_err("5-baud K-Line initialization timed out (no 0x55/KB1/KB2 response from ECU)");
    }
  } else if (IoctlID == FAST_INIT) {
    PASSTHRU_MSG *in_msg  = (PASSTHRU_MSG *)pInput;
    PASSTHRU_MSG *out_msg = (PASSTHRU_MSG *)pOutput;
    if (!dch) { LeaveCriticalSection(&g_lock); return ERR_INVALID_CHANNEL_ID; }
    if (!in_msg || !out_msg) { LeaveCriticalSection(&g_lock); return ERR_NULL_PARAMETER; }
    req.extra_len = (uint16_t)((in_msg->DataSize <= 32UL) ? in_msg->DataSize : 32UL);
    memcpy(req.extra, in_msg->Data, req.extra_len);
    rc = rpc_exchange(OP_IOCTL, &req, sizeof(req), &rh, extra, &elen, 1500);
    if (rc == STATUS_NOERROR) {
      memset(out_msg, 0, sizeof(*out_msg));
      out_msg->ProtocolID     = dch->protocol_id;
      out_msg->DataSize       = elen;
      out_msg->ExtraDataIndex = elen;
      memcpy(out_msg->Data, extra, elen);
    } else if (rh.detail == DETAIL_KLINE_UNPOPULATED) {
      set_err("K-Line transceiver not populated");
    } else {
      set_err("KWP2000 Fast Init timed out (no StartCommunication reply from ECU)");
    }
  } else {
    if ((IoctlID == SW_CAN_HS || IoctlID == SW_CAN_NS) && dch) {
      rc = rpc_exchange(OP_IOCTL, &req, sizeof(req), &rh, NULL, NULL, 300);
      if (rc == STATUS_NOERROR && rh.detail != 0UL) {
        dch->baudrate = rh.detail;
      }
    } else {
      rc = rpc_exchange(OP_IOCTL, &req, sizeof(req), &rh, NULL, NULL, 300);
    }
  }

  LeaveCriticalSection(&g_lock);
  return rc;
}
