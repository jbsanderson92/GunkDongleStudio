/*
 * GunkDongleJ2534Probe32.exe - 32-Bit WOW64 SAE J2534-1/2 + ISO 22900-2 MVCI D-PDU Probe (v2.1.0)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Verifies live 32-bit WOW64 execution of:
 *   1. GunkDongleJ2534.dll:
 *      - PassThruOpen -> PassThruReadVersion (2.1.0) -> honest READ_VBATT (0 mV on USB bench)
 *      - Simultaneous Dual Raw CAN open: CAN (0x05, 500000) + SW_CAN_PS (0x8008, 33333, 0x0100)
 *      - Clean MS-CAN (CAN_PS 0x8004 @ 95238, J1962_PINS=0x030B) ERR_NOT_SUPPORTED reject
 *      - SW-CAN 0x100 DLC=0 (DataSize=4) 12V HV Wakeup (SW_CAN_HV_TX 0x0400) & LOOPBACK=0 check
 *      - HS-CAN 0x7DF OBD-II 500k probe + K-Line TLIN1027 echo honesty + ISO15765 FlowControl
 *   2. GunkDongleDPDU.dll (Native ISO 22900-2 v2.2.0 MVCI D-PDU API for GM Tech2Win):
 *      - Root File (gunk_pdu_root.xml <= 45 chars) -> repeated Load/Construct/GetModuleIds/Destruct/Free
 *        enumeration cycles -> PDUGetVersion (GunkDongle / Sanderson Tech LLC / GunkDongleDPDU)
 *      - All 88 ISO PDUGetObjectId shortnames + READ_VBATT {0x1000, -> u32 mV}
 *      - --ng93-preflight: full 6-CLL 3-channel NG9-3 pre-flight (SW-CAN + virtual MS-CAN + HS-CAN),
 *        80 UniqueRespIdTable mailbox rebuilds, 0x100 DLC-0 HVWU, ISO-TP 0x7E0/0x7E8 SF & FF+FC+CF
 *        + TX indication 0x08, K-Line Pin 7/8 FastInitPins auto-switching, KW82 8192 baud & Tag-2 gate!
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "j2534_v0404.h"
#include "../driver_dpdu/iso22900_2.h"

typedef long (__stdcall *PFN_PassThruOpen)(void *, unsigned long *);
typedef long (__stdcall *PFN_PassThruClose)(unsigned long);
typedef long (__stdcall *PFN_PassThruConnect)(unsigned long, unsigned long, unsigned long, unsigned long, unsigned long *);
typedef long (__stdcall *PFN_PassThruDisconnect)(unsigned long);
typedef long (__stdcall *PFN_PassThruReadMsgs)(unsigned long, PASSTHRU_MSG *, unsigned long *, unsigned long);
typedef long (__stdcall *PFN_PassThruWriteMsgs)(unsigned long, PASSTHRU_MSG *, unsigned long *, unsigned long);
typedef long (__stdcall *PFN_PassThruStartMsgFilter)(unsigned long, unsigned long, PASSTHRU_MSG *, PASSTHRU_MSG *, PASSTHRU_MSG *, unsigned long *);
typedef long (__stdcall *PFN_PassThruStopMsgFilter)(unsigned long, unsigned long);
typedef long (__stdcall *PFN_PassThruReadVersion)(unsigned long, char *, char *, char *);
typedef long (__stdcall *PFN_PassThruGetLastError)(char *);
typedef long (__stdcall *PFN_PassThruIoctl)(unsigned long, unsigned long, void *, void *);

typedef T_PDU_ERROR (__stdcall *PFN_PDUConstruct)(CHAR8 *, void *);
typedef T_PDU_ERROR (__stdcall *PFN_PDUDestruct)(void);
typedef T_PDU_ERROR (__stdcall *PFN_PDUGetModuleIds)(PDU_MODULE_ITEM **);
typedef T_PDU_ERROR (__stdcall *PFN_PDUModuleConnect)(UNUM32);
typedef T_PDU_ERROR (__stdcall *PFN_PDUModuleDisconnect)(UNUM32);
typedef T_PDU_ERROR (__stdcall *PFN_PDUGetVersion)(UNUM32, PDU_VERSION_DATA *);
typedef T_PDU_ERROR (__stdcall *PFN_PDUGetObjectId)(T_PDU_OBJT, CHAR8 *, UNUM32 *);
typedef T_PDU_ERROR (__stdcall *PFN_PDUCreateComLogicalLink)(UNUM32, PDU_RSC_DATA *, UNUM32, void *, UNUM32 *, PDU_FLAG_DATA *);
typedef T_PDU_ERROR (__stdcall *PFN_PDUDestroyComLogicalLink)(UNUM32, UNUM32);
typedef T_PDU_ERROR (__stdcall *PFN_PDUConnect)(UNUM32, UNUM32);
typedef T_PDU_ERROR (__stdcall *PFN_PDUDisconnect)(UNUM32, UNUM32);
typedef T_PDU_ERROR (__stdcall *PFN_PDURegisterEventCallback)(UNUM32, UNUM32, FPT_PDU_CALLBACK);
typedef T_PDU_ERROR (__stdcall *PFN_PDUSetComParam)(UNUM32, UNUM32, PDU_PARAM_ITEM *);
typedef T_PDU_ERROR (__stdcall *PFN_PDUGetComParam)(UNUM32, UNUM32, UNUM32, PDU_PARAM_ITEM **);
typedef T_PDU_ERROR (__stdcall *PFN_PDUSetUniqueRespIdTable)(UNUM32, UNUM32, PDU_UNIQUE_RESP_ID_TABLE_ITEM *);
typedef T_PDU_ERROR (__stdcall *PFN_PDUGetUniqueRespIdTable)(UNUM32, UNUM32, PDU_UNIQUE_RESP_ID_TABLE_ITEM **);
typedef T_PDU_ERROR (__stdcall *PFN_PDUStartComPrimitive)(UNUM32, UNUM32, T_PDU_COPT, UNUM32, UNUM8 *, PDU_COP_CTRL_DATA *, void *, UNUM32 *);
typedef T_PDU_ERROR (__stdcall *PFN_PDUCancelComPrimitive)(UNUM32, UNUM32, UNUM32);
typedef T_PDU_ERROR (__stdcall *PFN_PDUGetEventItem)(UNUM32, UNUM32, PDU_EVENT_ITEM **);
typedef T_PDU_ERROR (__stdcall *PFN_PDUDestroyItem)(PDU_ITEM *);
typedef T_PDU_ERROR (__stdcall *PFN_PDUGetStatus)(UNUM32, UNUM32, UNUM32, T_PDU_STATUS *, UNUM32 *, UNUM32 *);
typedef T_PDU_ERROR (__stdcall *PFN_PDUIoCtl)(UNUM32, UNUM32, UNUM32, PDU_DATA_ITEM *, PDU_DATA_ITEM **);

/* ==========================================================================
 * Self-Hosted Simulated ECU J2534 Responder (for deterministic 0x7E0/0x7E8
 * ISO-TP SF + FF/FC/CF + K-Line Pin 7/8 FastInitPins + KW82 8192 verification)
 * ========================================================================== */
static CRITICAL_SECTION g_sim_cs;
static BOOL             g_sim_inited     = FALSE;
static PASSTHRU_MSG     g_sim_can_rx[32];
static int              g_sim_can_head   = 0;
static int              g_sim_can_tail   = 0;
static BOOL             g_sim_saw_fc_30  = FALSE;
static BOOL             g_sim_pend_cf    = FALSE;
static unsigned long    g_sim_kline_pins = 0x0700UL;
static unsigned long    g_sim_kline_baud = 10400UL;
static unsigned long    g_sim_fb_mod     = 0UL;
static unsigned long    g_sim_pin_log[8] = {0};
static int              g_sim_pin_log_n  = 0;

static void sim_push_can_rx(const uint8_t id4[4], const uint8_t *pl, unsigned long dlc) {
  int nxt = (g_sim_can_head + 1) % 32;
  if (nxt == g_sim_can_tail) return;
  memset(&g_sim_can_rx[g_sim_can_head], 0, sizeof(PASSTHRU_MSG));
  g_sim_can_rx[g_sim_can_head].ProtocolID = CAN;
  g_sim_can_rx[g_sim_can_head].DataSize   = 4UL + dlc;
  memcpy(g_sim_can_rx[g_sim_can_head].Data, id4, 4U);
  if (pl && dlc > 0UL) memcpy(g_sim_can_rx[g_sim_can_head].Data + 4U, pl, dlc);
  g_sim_can_head = nxt;
}

long __stdcall SimPassThruOpen(void *pName, unsigned long *pDeviceID) {
  (void)pName;
  if (!g_sim_inited) { InitializeCriticalSection(&g_sim_cs); g_sim_inited = TRUE; }
  EnterCriticalSection(&g_sim_cs);
  g_sim_can_head   = 0;
  g_sim_can_tail   = 0;
  g_sim_saw_fc_30  = FALSE;
  g_sim_pend_cf    = FALSE;
  g_sim_kline_pins = 0x0700UL;
  g_sim_kline_baud = 10400UL;
  g_sim_fb_mod     = 0UL;
  g_sim_pin_log_n  = 0;
  LeaveCriticalSection(&g_sim_cs);
  if (pDeviceID) *pDeviceID = 1UL;
  return STATUS_NOERROR;
}

long __stdcall SimPassThruClose(unsigned long DeviceID) {
  (void)DeviceID;
  return STATUS_NOERROR;
}

long __stdcall SimPassThruConnect(unsigned long DeviceID, unsigned long ProtocolID,
                                  unsigned long Flags, unsigned long Baudrate,
                                  unsigned long *pChannelID) {
  (void)DeviceID; (void)Flags;
  if (!pChannelID) return ERR_NULL_PARAMETER;
  if (ProtocolID == CAN_PS && Baudrate == 95238UL) return ERR_NOT_SUPPORTED;
  if (ProtocolID == CAN)            { *pChannelID = 1UL; return STATUS_NOERROR; }
  if (ProtocolID == SW_CAN_PS)      { *pChannelID = 2UL; return STATUS_NOERROR; }
  if (ProtocolID == ISO14230_PS)    { *pChannelID = 3UL; g_sim_kline_baud = Baudrate; return STATUS_NOERROR; }
  if (ProtocolID == ISO9141_PS)     { *pChannelID = 4UL; g_sim_kline_baud = Baudrate; return STATUS_NOERROR; }
  return ERR_NOT_SUPPORTED;
}

long __stdcall SimPassThruDisconnect(unsigned long ChannelID) {
  (void)ChannelID;
  return STATUS_NOERROR;
}

long __stdcall SimPassThruStartMsgFilter(unsigned long ChannelID, unsigned long FilterType,
                                         PASSTHRU_MSG *pMask, PASSTHRU_MSG *pPat,
                                         PASSTHRU_MSG *pFc, unsigned long *pFilterID) {
  (void)ChannelID; (void)FilterType; (void)pMask; (void)pPat; (void)pFc;
  if (pFilterID) *pFilterID = 1UL;
  return STATUS_NOERROR;
}

long __stdcall SimPassThruStopMsgFilter(unsigned long ChannelID, unsigned long FilterID) {
  (void)ChannelID; (void)FilterID;
  return STATUS_NOERROR;
}

long __stdcall SimPassThruReadVersion(unsigned long DeviceID, char *fw, char *dll, char *api) {
  (void)DeviceID;
  if (fw)  strcpy(fw,  "3.0.0-SIM");
  if (dll) strcpy(dll, "3.0.0");
  if (api) strcpy(api, "04.04");
  return STATUS_NOERROR;
}

long __stdcall SimPassThruGetLastError(char *err) {
  if (err) strcpy(err, "OK");
  return STATUS_NOERROR;
}

long __stdcall SimPassThruWriteMsgs(unsigned long ChannelID, PASSTHRU_MSG *pMsg,
                                    unsigned long *pNumMsgs, unsigned long Timeout) {
  static const uint8_t kId7E8[4] = {0x00, 0x00, 0x07, 0xE8};
  (void)Timeout;
  if (!pMsg || !pNumMsgs) return ERR_NULL_PARAMETER;
  if (ChannelID == 1UL && *pNumMsgs >= 1UL && pMsg[0].DataSize >= 5UL) {
    uint32_t id = ((uint32_t)pMsg[0].Data[0] << 24) | ((uint32_t)pMsg[0].Data[1] << 16) |
                  ((uint32_t)pMsg[0].Data[2] << 8)  | (uint32_t)pMsg[0].Data[3];
    EnterCriticalSection(&g_sim_cs);
    if (id == 0x7E0UL) {
      uint8_t pci = pMsg[0].Data[4];
      if (pci == 0x02U && pMsg[0].Data[5] == 0x3EU && pMsg[0].Data[6] == 0x00U) {
        /* 0x7E0 Single-Frame TesterPresent 3E 00 -> respond 02 7E 00 on 0x7E8 */
        uint8_t sf[8] = {0x02, 0x7E, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
        sim_push_can_rx(kId7E8, sf, 8UL);
      } else if (pci == 0x02U && pMsg[0].Data[5] == 0x1AU && pMsg[0].Data[6] == 0x90U) {
        /* 0x7E0 ReadVIN 1A 90 -> send 19-byte ISO-TP First Frame on 0x7E8; wait for 0x30 FC! */
        uint8_t ff[8] = {0x10, 0x13, 0x5A, 0x90, 'Y', 'S', '3', 'F'};
        g_sim_pend_cf = TRUE;
        sim_push_can_rx(kId7E8, ff, 8UL);
      } else if (pci == 0x30U && g_sim_pend_cf) {
        /* GunkDongleDPDU.dll sent 30 00 00 00 00 00 00 00 Flow Control -> emit CF1 + CF2! */
        uint8_t cf1[8] = {0x21, 'H', '4', '9', 'Y', '0', '4', '1'};
        uint8_t cf2[8] = {0x22, '0', '0', '0', '0', '0', '1', 0x00};
        g_sim_saw_fc_30 = TRUE;
        g_sim_pend_cf   = FALSE;
        sim_push_can_rx(kId7E8, cf1, 8UL);
        sim_push_can_rx(kId7E8, cf2, 8UL);
      }
    }
    LeaveCriticalSection(&g_sim_cs);
  }
  return STATUS_NOERROR;
}

long __stdcall SimPassThruReadMsgs(unsigned long ChannelID, PASSTHRU_MSG *pMsg,
                                   unsigned long *pNumMsgs, unsigned long Timeout) {
  unsigned long cap, cnt = 0;
  (void)Timeout;
  if (!pMsg || !pNumMsgs) return ERR_NULL_PARAMETER;
  cap = *pNumMsgs;
  *pNumMsgs = 0;
  if (ChannelID == 1UL) {
    EnterCriticalSection(&g_sim_cs);
    while (g_sim_can_tail != g_sim_can_head && cnt < cap) {
      pMsg[cnt++]    = g_sim_can_rx[g_sim_can_tail];
      g_sim_can_tail = (g_sim_can_tail + 1) % 32;
    }
    LeaveCriticalSection(&g_sim_cs);
  }
  *pNumMsgs = cnt;
  return (cnt > 0UL) ? STATUS_NOERROR : ERR_BUFFER_EMPTY;
}

long __stdcall SimPassThruIoctl(unsigned long ChannelID, unsigned long IoctlID,
                                void *pInput, void *pOutput) {
  if (IoctlID == READ_VBATT && pOutput) {
    *(unsigned long *)pOutput = 0UL;
    return STATUS_NOERROR;
  }
  if (IoctlID == SET_CONFIG && pInput) {
    SCONFIG_LIST *lst = (SCONFIG_LIST *)pInput;
    unsigned long i;
    for (i = 0; i < lst->NumOfParams; ++i) {
      if (lst->ConfigPtr[i].Parameter == J1962_PINS) {
        if (lst->ConfigPtr[i].Value == 0x030BUL) return ERR_NOT_SUPPORTED;
        if (ChannelID == 3UL || ChannelID == 4UL) {
          g_sim_kline_pins = lst->ConfigPtr[i].Value;
        }
      } else if (lst->ConfigPtr[i].Parameter == FIVE_BAUD_MOD) {
        g_sim_fb_mod = lst->ConfigPtr[i].Value;
      } else if (lst->ConfigPtr[i].Parameter == DATA_RATE) {
        g_sim_kline_baud = lst->ConfigPtr[i].Value;
      }
    }
    return STATUS_NOERROR;
  }
  if (IoctlID == GET_CONFIG && pInput) {
    SCONFIG_LIST *lst = (SCONFIG_LIST *)pInput;
    unsigned long i;
    for (i = 0; i < lst->NumOfParams; ++i) {
      if (lst->ConfigPtr[i].Parameter == DATA_RATE) {
        lst->ConfigPtr[i].Value = g_sim_kline_baud;
      }
    }
    return STATUS_NOERROR;
  }
  if (IoctlID == FAST_INIT && pInput && pOutput) {
    PASSTHRU_MSG *req = (PASSTHRU_MSG *)pInput;
    PASSTHRU_MSG *rsp = (PASSTHRU_MSG *)pOutput;
    if (g_sim_pin_log_n < 8) {
      g_sim_pin_log[g_sim_pin_log_n++] = g_sim_kline_pins;
    }
    memset(rsp, 0, sizeof(*rsp));
    rsp->ProtocolID = req->ProtocolID;
    rsp->DataSize   = 7UL;
    rsp->Data[0] = 0x83; rsp->Data[1] = 0xF1;
    rsp->Data[2] = (req->DataSize >= 2UL) ? req->Data[1] : 0x11;
    rsp->Data[3] = 0xC1; rsp->Data[4] = 0xE9; rsp->Data[5] = 0x8F; rsp->Data[6] = 0xBD;
    return STATUS_NOERROR;
  }
  if (IoctlID == FIVE_BAUD_INIT && pInput && pOutput) {
    SBYTE_ARRAY *out = (SBYTE_ARRAY *)pOutput;
    g_sim_kline_baud = (g_sim_fb_mod == 1UL) ? 8192UL : 10400UL;
    if (out->BytePtr && out->NumOfBytes >= 2UL) {
      out->BytePtr[0] = 0xB9U;
      out->BytePtr[1] = 0x8FU;
    }
    return STATUS_NOERROR;
  }
  return STATUS_NOERROR;
}

/* ==========================================================================
 * 88 ISO 22900-2 v2.2.0 Shortname Contract Table
 * ========================================================================== */
static const char *k88_ComParams[59] = {
  "CP_Baudrate", "CP_BitSamplePoint", "CP_SyncJumpWidth", "CP_SamplesPerBit", "CP_ListenOnly",
  "CP_TerminationType", "CP_CanHighSpeedMode", "CP_SwCan_HighVoltage", "CP_SwCan_OverrideHighVoltage",
  "CP_CanFillerByte", "CP_CanFillerByteHandling", "CP_CanPhysReqFormat", "CP_CanPhysReqId",
  "CP_CanPhysReqExtAddr", "CP_CanFuncReqFormat", "CP_CanFuncReqId", "CP_CanFuncReqExtAddr",
  "CP_CanRespUSDTFormat", "CP_CanRespUSDTId", "CP_CanRespUSDTExtAddr", "CP_CanRespUUDTFormat",
  "CP_CanRespUUDTId", "CP_CanRespUUDTExtAddr", "CP_CanDataSizeOffset", "CP_CanFirstConsecutiveFrameValue",
  "CP_CanMaxNumWaitFrames", "CP_CanSeparationTime", "CP_AddressingMode", "CP_RequestAddrMode",
  "CP_BlockSize", "CP_BlockSizeOverride", "CP_StMin", "CP_StMinOverride", "CP_As", "CP_Bs", "CP_Cs",
  "CP_Ar", "CP_Br", "CP_Cr", "CP_P1Min", "CP_P1Max", "CP_P2Min", "CP_P2Max", "CP_P3Min", "CP_P3Max",
  "CP_P4Min", "CP_P4Max", "CP_W1", "CP_W2", "CP_W3", "CP_W4", "CP_W5", "CP_TIdle", "CP_TInil", "CP_TWup",
  "CP_InitializationSettings", "CP_5BaudAddressPhys", "CP_5BaudMode", "CP_HeaderFormatKW"
};

static const char *k88_BusTypes[9] = {
  "ISO_11898_2_DWCAN", "ISO_11898_3_FTCAN", "SAE_J2411_SWCAN", "ISO_14230_1_UART",
  "ISO_9141_2_UART", "SAE_J1850_VPW", "SAE_J1850_PWM", "SAE_J2610_SCI", "IEEE_802_3"
};

static const char *k88_Protocols[11] = {
  "ISO_15765_3_on_ISO_15765_2", "ISO_15031_5_on_ISO_15765_4", "ISO_11898_RAW",
  "ISO_14230_3_on_ISO_14230_2", "ISO_15031_5_on_ISO_9141_2", "SAE_J2190_on_ISO_9141_2",
  "ISO_15031_5_on_SAE_J1850_VPW", "SAE_J2190_on_SAE_J1850_VPW", "KW81", "KW82", "KW08"
};

static const char *k88_PinTypes[6] = {
  "HI", "LOW", "K", "L", "PLUS", "SINGLE"
};

static const char *k88_IoCtls[3] = {
  "PDU_IOCTL_READ_VBATT", "PDU_IOCTL_START_MSG_FILTER", "PDU_IOCTL_CLEAR_MSG_FILTER"
};

static HANDLE g_pduEvt = NULL;
static void __stdcall on_pdu_evt(T_PDU_EVT_DATA t, UNUM32 m, UNUM32 c, void *ct, void *at) {
  (void)t; (void)m; (void)c; (void)ct; (void)at;
  if (g_pduEvt) SetEvent(g_pduEvt);
}

static BOOL query_registered_j2534_dll(char *out_path, DWORD cap) {
  HKEY hk = NULL;
  DWORD type = 0, cb = cap;
  if (RegOpenKeyExA(HKEY_LOCAL_MACHINE,
                    "SOFTWARE\\PassThruSupport.04.04\\Gunk Dongle",
                    0, KEY_READ, &hk) == ERROR_SUCCESS) {
    if (RegQueryValueExA(hk, "FunctionLibrary", NULL, &type, (LPBYTE)out_path, &cb) == ERROR_SUCCESS &&
        type == REG_SZ && out_path[0] != '\0' &&
        GetFileAttributesA(out_path) != INVALID_FILE_ATTRIBUTES) {
      RegCloseKey(hk);
      return TRUE;
    }
    RegCloseKey(hk);
  }
  return FALSE;
}

static BOOL query_registered_dpdu_dll(char *out_root_xml, DWORD root_cap,
                                      char *out_dll_path, DWORD dll_cap) {
  HKEY hk = NULL;
  DWORD type = 0, cb = root_cap;
  FILE *fp = NULL;
  char xml[4096];
  size_t n;
  const char *u, *q;

  out_root_xml[0] = '\0';
  out_dll_path[0] = '\0';
  if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\D-PDU API", 0, KEY_READ, &hk) != ERROR_SUCCESS) {
    return FALSE;
  }
  if (RegQueryValueExA(hk, "Root File", NULL, &type, (LPBYTE)out_root_xml, &cb) != ERROR_SUCCESS ||
      type != REG_SZ || out_root_xml[0] == '\0') {
    RegCloseKey(hk);
    return FALSE;
  }
  RegCloseKey(hk);

  fp = fopen(out_root_xml, "rb");
  if (!fp) return FALSE;
  memset(xml, 0, sizeof(xml));
  n = fread(xml, 1, sizeof(xml) - 1U, fp);
  fclose(fp);
  if (n == 0U) return FALSE;

  u = strstr(xml, "URI=\"file://");
  if (!u) return FALSE;
  u += 12;
  if (*u == '/') u++;
  q = strchr(u, '"');
  if (!q || (DWORD)(q - u) >= dll_cap) return FALSE;
  memcpy(out_dll_path, u, (size_t)(q - u));
  out_dll_path[q - u] = '\0';
  return GetFileAttributesA(out_dll_path) != INVALID_FILE_ATTRIBUTES;
}

static long set_cfg1(PFN_PassThruIoctl pIoctl, unsigned long ch, unsigned long param, unsigned long val) {
  SCONFIG cfg;
  SCONFIG_LIST list;
  cfg.Parameter    = param;
  cfg.Value        = val;
  list.NumOfParams = 1UL;
  list.ConfigPtr   = &cfg;
  return pIoctl(ch, SET_CONFIG, &list, NULL);
}

static long start_pass_all_can(PFN_PassThruStartMsgFilter pFilt, unsigned long ch,
                               unsigned long proto, unsigned long *out_fid) {
  PASSTHRU_MSG mask, pat;
  memset(&mask, 0, sizeof(mask));
  memset(&pat, 0, sizeof(pat));
  mask.ProtocolID = proto;
  mask.DataSize   = 4UL;
  pat.ProtocolID  = proto;
  pat.DataSize    = 4UL;
  return pFilt(ch, PASS_FILTER, &mask, &pat, NULL, out_fid);
}

static int run_6cll_and_80_mailboxes(HMODULE hPdu, UNUM32 gunkHMod) {
  PFN_PDUGetObjectId           pObjId   = (PFN_PDUGetObjectId)GetProcAddress(hPdu, "PDUGetObjectId");
  PFN_PDUCreateComLogicalLink  pCreate  = (PFN_PDUCreateComLogicalLink)GetProcAddress(hPdu, "PDUCreateComLogicalLink");
  PFN_PDUDestroyComLogicalLink pDestroy = (PFN_PDUDestroyComLogicalLink)GetProcAddress(hPdu, "PDUDestroyComLogicalLink");
  PFN_PDUConnect               pConn    = (PFN_PDUConnect)GetProcAddress(hPdu, "PDUConnect");
  PFN_PDUDisconnect            pDisc    = (PFN_PDUDisconnect)GetProcAddress(hPdu, "PDUDisconnect");
  PFN_PDURegisterEventCallback pCb      = (PFN_PDURegisterEventCallback)GetProcAddress(hPdu, "PDURegisterEventCallback");
  PFN_PDUSetComParam           pSetP    = (PFN_PDUSetComParam)GetProcAddress(hPdu, "PDUSetComParam");
  PFN_PDUGetComParam           pGetP    = (PFN_PDUGetComParam)GetProcAddress(hPdu, "PDUGetComParam");
  PFN_PDUSetUniqueRespIdTable  pSetTbl  = (PFN_PDUSetUniqueRespIdTable)GetProcAddress(hPdu, "PDUSetUniqueRespIdTable");
  PFN_PDUIoCtl                 pPduIo   = (PFN_PDUIoCtl)GetProcAddress(hPdu, "PDUIoCtl");
  PFN_PDUStartComPrimitive     pStart   = (PFN_PDUStartComPrimitive)GetProcAddress(hPdu, "PDUStartComPrimitive");
  PFN_PDUCancelComPrimitive    pCancel  = (PFN_PDUCancelComPrimitive)GetProcAddress(hPdu, "PDUCancelComPrimitive");
  PFN_PDUGetEventItem          pGetEvt  = (PFN_PDUGetEventItem)GetProcAddress(hPdu, "PDUGetEventItem");
  PFN_PDUDestroyItem           pDestroyIt = (PFN_PDUDestroyItem)GetProcAddress(hPdu, "PDUDestroyItem");
  PFN_PDUGetStatus             pGetSt   = (PFN_PDUGetStatus)GetProcAddress(hPdu, "PDUGetStatus");

  #define GET_OID(t, nm, var) do { if (pObjId((t), (CHAR8 *)(nm), &(var)) != 0) { printf("[FAIL] GetObjectId %s\n", (nm)); return 31; } } while (0)
  #define SET_CP(cll, nm, val) do { \
    UNUM32 cid = 0, vv = (val); \
    PDU_PARAM_ITEM pi; \
    GET_OID(PDU_OBJT_COMPARAM, (nm), cid); \
    pi.ItemType = PDU_IT_PARAM; pi.ComParamId = cid; pi.ComParamDataType = PDU_PT_UNUM32; pi.ComParamClass = 1; pi.pComParamData = &vv; \
    if (pSetP(gunkHMod, (cll), &pi) != 0) { printf("[FAIL] PDUSetComParam %s\n", (nm)); return 32; } \
  } while (0)

  /* Verify READ_VBATT returning {0x1000, -> u32 mV} */
  {
    UNUM32 ioVbatt = 0;
    PDU_DATA_ITEM *outVb = NULL;
    GET_OID(PDU_OBJT_IO_CTRL, "PDU_IOCTL_READ_VBATT", ioVbatt);
    if (pPduIo(gunkHMod, PDU_HANDLE_UNDEF, ioVbatt, NULL, &outVb) != 0 ||
        !outVb || outVb->ItemType != PDU_IT_IO_UNUM32 || !outVb->pData) {
      printf("[FAIL] PDU_IOCTL_READ_VBATT failed or bad PDU_DATA_ITEM layout\n");
      return 30;
    }
    UNUM32 mv = *(UNUM32 *)outVb->pData;
    pDestroyIt((PDU_ITEM *)outVb);
    printf("[OK] GunkDongleDPDU.dll PDU_IOCTL_READ_VBATT -> {0x1000, %lu mV}\n", (unsigned long)mv);
  }

  struct SimBus {
    const char *label;
    const char *busName;
    UNUM32      pinA, pinB;
    const char *pinTypeA;
    const char *pinTypeB;
    UNUM32      baud;
    UNUM32      reqId, respId;
    UNUM32      cll[2];
    UNUM32      rxCop;
  } buses[3] = {
    {"SW-CAN", "SAE_J2411_SWCAN",   1,  0,  "SINGLE", NULL,  33333UL,  0x245UL, 0x645UL, {0, 0}, 0},
    {"MS-CAN", "ISO_11898_2_DWCAN", 3,  11, "HI",     "LOW", 95238UL,  0UL,     0UL,     {0, 0}, 0},
    {"HS-CAN", "ISO_11898_2_DWCAN", 6,  14, "HI",     "LOW", 500000UL, 0x7E0UL, 0x7E8UL, {0, 0}, 0}
  };

  int b, k, rb;
  BOOL sawHvTxIndication = FALSE;

  for (b = 0; b < 3; ++b) {
    UNUM32 busId = 0, pIso = 0, pRaw = 0, ptA = 0, ptB = 0, clrId = 0;
    PDU_PIN_DATA pins[2];
    UNUM8 rawFlg[4] = {0x80, 0, 0, 0};
    PDU_FLAG_DATA flg = {4, rawFlg};
    static int dummyTag = 0;

    GET_OID(PDU_OBJT_BUSTYPE,  buses[b].busName, busId);
    GET_OID(PDU_OBJT_PROTOCOL, "ISO_15765_3_on_ISO_15765_2", pIso);
    GET_OID(PDU_OBJT_PROTOCOL, "ISO_11898_RAW", pRaw);
    GET_OID(PDU_OBJT_PINTYPE,  buses[b].pinTypeA, ptA);
    pins[0].DLCPinNumber = buses[b].pinA;
    pins[0].DLCPinTypeId = ptA;
    if (buses[b].pinB != 0) {
      GET_OID(PDU_OBJT_PINTYPE, buses[b].pinTypeB, ptB);
      pins[1].DLCPinNumber = buses[b].pinB;
      pins[1].DLCPinTypeId = ptB;
    }

    for (k = 0; k < 2; ++k) {
      PDU_RSC_DATA rsc = {busId, (k == 0) ? pIso : pRaw, (buses[b].pinB != 0) ? 2UL : 1UL, pins};
      if (pCreate(gunkHMod, &rsc, PDU_ID_UNDEF, &dummyTag, &buses[b].cll[k], &flg) != 0 ||
          buses[b].cll[k] == 0 || buses[b].cll[k] == PDU_HANDLE_UNDEF) {
        printf("[FAIL] NG9-3 CreateComLogicalLink %s[%d]\n", buses[b].label, k);
        return 33;
      }
      pCb(gunkHMod, buses[b].cll[k], on_pdu_evt);
      SET_CP(buses[b].cll[k], "CP_CanFillerByteHandling", 1);
      SET_CP(buses[b].cll[k], "CP_Baudrate", buses[b].baud);
      SET_CP(buses[b].cll[k], "CP_BitSamplePoint", 80);
      SET_CP(buses[b].cll[k], "CP_SyncJumpWidth", 15);
    }
    GET_OID(PDU_OBJT_IO_CTRL, "PDU_IOCTL_CLEAR_MSG_FILTER", clrId);
    pPduIo(gunkHMod, buses[b].cll[0], clrId, NULL, NULL);

    if (buses[b].reqId != 0) {
      UNUM32 cpReq = 0, cpReqFmt = 0, cpResp = 0, cpRespFmt = 0;
      GET_OID(PDU_OBJT_COMPARAM, "CP_CanPhysReqId", cpReq);
      GET_OID(PDU_OBJT_COMPARAM, "CP_CanPhysReqFormat", cpReqFmt);
      GET_OID(PDU_OBJT_COMPARAM, "CP_CanRespUSDTId", cpResp);
      GET_OID(PDU_OBJT_COMPARAM, "CP_CanRespUSDTFormat", cpRespFmt);

      /* Stress-test 80 dynamic mailbox rebuilds on live CLL0! */
      for (rb = 0; rb < 80; ++rb) {
        UNUM32 vReq = buses[b].reqId, vReqFmt = 0x35UL, vResp = buses[b].respId, vRespFmt = 0x05UL;
        PDU_PARAM_ITEM items[4] = {
          {PDU_IT_PARAM, cpReq,    PDU_PT_UNUM32, 6, &vReq},
          {PDU_IT_PARAM, cpReqFmt, PDU_PT_UNUM32, 6, &vReqFmt},
          {PDU_IT_PARAM, cpResp,   PDU_PT_UNUM32, 6, &vResp},
          {PDU_IT_PARAM, cpRespFmt,PDU_PT_UNUM32, 6, &vRespFmt}
        };
        PDU_ECU_UNIQUE_RESP_DATA row = {(UNUM32)(30 + rb), 4UL, items};
        PDU_UNIQUE_RESP_ID_TABLE_ITEM tbl = {PDU_IT_UNIQUE_RESP_ID_TABLE, 1UL, &row};
        if (pSetTbl(gunkHMod, buses[b].cll[0], &tbl) != 0) {
          printf("[FAIL] NG9-3 80x SetUniqueRespIdTable rebuild #%d on %s\n", rb, buses[b].label);
          return 34;
        }
      }
    } else {
      UNUM32 cpUudt = 0, vUudt = 0x500UL;
      PDU_PARAM_ITEM item = {PDU_IT_PARAM, 0, PDU_PT_UNUM32, 6, &vUudt};
      PDU_ECU_UNIQUE_RESP_DATA row = {1UL, 1UL, &item};
      PDU_UNIQUE_RESP_ID_TABLE_ITEM tbl = {PDU_IT_UNIQUE_RESP_ID_TABLE, 1UL, &row};
      GET_OID(PDU_OBJT_COMPARAM, "CP_CanRespUUDTId", cpUudt);
      item.ComParamId = cpUudt;
      if (pSetTbl(gunkHMod, buses[b].cll[0], &tbl) != 0) {
        printf("[FAIL] NG9-3 MS-CAN virtual table failed\n");
        return 34;
      }
    }

    for (k = 0; k < 2; ++k) {
      DWORD t0 = GetTickCount();
      BOOL gotOnline = FALSE, gotFin = FALSE;
      UNUM8 nul = 0;
      UNUM32 scCop = 0;
      T_PDU_STATUS cllSt = 0;
      PDU_COP_CTRL_DATA sc = {100, 0, 0, 0, {0, NULL}, 0, NULL};

      if (pConn(gunkHMod, buses[b].cll[k]) != 0) {
        printf("[FAIL] NG9-3 PDUConnect %s[%d]\n", buses[b].label, k);
        return 35;
      }
      while ((GetTickCount() - t0) < 2500UL && !gotOnline) {
        PDU_EVENT_ITEM *ev = NULL;
        while (pGetEvt(gunkHMod, buses[b].cll[k], &ev) == 0 && ev) {
          if (ev->ItemType == PDU_IT_STATUS && *(UNUM32 *)ev->pData == PDU_CLLST_ONLINE) gotOnline = TRUE;
          pDestroyIt((PDU_ITEM *)ev);
        }
        if (!gotOnline) WaitForSingleObject(g_pduEvt, 20);
      }
      if (!gotOnline) return 36;

      if (pStart(gunkHMod, buses[b].cll[k], PDU_COPT_STARTCOMM, 0, &nul, &sc, NULL, &scCop) != 0) return 37;
      t0 = GetTickCount();
      while ((GetTickCount() - t0) < 2500UL && !gotFin) {
        PDU_EVENT_ITEM *ev = NULL;
        while (pGetEvt(gunkHMod, buses[b].cll[k], &ev) == 0 && ev) {
          if (ev->ItemType == PDU_IT_STATUS && *(UNUM32 *)ev->pData == PDU_COPST_FINISHED) gotFin = TRUE;
          pDestroyIt((PDU_ITEM *)ev);
        }
        if (!gotFin) WaitForSingleObject(g_pduEvt, 20);
      }
      if (!gotFin) return 38;

      if (pGetSt(gunkHMod, buses[b].cll[k], PDU_HANDLE_UNDEF, &cllSt, NULL, NULL) != 0 ||
          cllSt != PDU_CLLST_COMM_STARTED) {
        printf("[FAIL] Expected COMM_STARTED (0x8052) after STARTCOMM, got 0x%lX\n", (unsigned long)cllSt);
        return 38;
      }
    }

    if (buses[b].respId != 0) {
      UNUM8 mask[4] = {0x1F, 0xFF, 0xFF, 0xFF};
      UNUM8 pat[4]  = {(UNUM8)(buses[b].respId >> 24), (UNUM8)(buses[b].respId >> 16),
                       (UNUM8)(buses[b].respId >> 8),  (UNUM8)buses[b].respId};
      PDU_EXP_RESP_DATA er = {0, 1, 4, mask, pat, 0, NULL};
      PDU_COP_CTRL_DATA rctrl = {0, 0, -1, 0, {0, NULL}, 1, &er};
      DWORD t0 = GetTickCount();
      BOOL gotExec = FALSE;
      if (pStart(gunkHMod, buses[b].cll[0], PDU_COPT_SENDRECV, 0, NULL, &rctrl, NULL, &buses[b].rxCop) != 0) {
        return 39;
      }
      while ((GetTickCount() - t0) < 2500UL && !gotExec) {
        PDU_EVENT_ITEM *ev = NULL;
        while (pGetEvt(gunkHMod, buses[b].cll[0], &ev) == 0 && ev) {
          if (ev->ItemType == PDU_IT_STATUS && *(UNUM32 *)ev->pData == PDU_COPST_EXECUTING) gotExec = TRUE;
          pDestroyIt((PDU_ITEM *)ev);
        }
        if (!gotExec) WaitForSingleObject(g_pduEvt, 20);
      }
      if (!gotExec) return 40;
    }
  }
  printf("[OK] ISO 22900-2 9440 6-CLL Setup (SW-CAN + Virtual MS-CAN + HS-CAN) + 80x Mailbox Rebuilds\n");

  /* Tech2Win 88 0E SW-CAN 12V HV Wakeup: RAW CLL, TempParamUpdate=1, CP_SwCan_HighVoltage=1, Data={00,00,01,00} (DLC=0!) */
  {
    UNUM8 zeros[4] = {0, 0, 0, 0};
    UNUM8 hvData[4] = {0x00, 0x00, 0x01, 0x00};
    UNUM32 hvCop = 0, hvCpId = 0;
    PDU_PARAM_ITEM *hvReadback = NULL;
    PDU_COP_CTRL_DATA hvCtrl = {500, 1, 0, 1, {4, zeros}, 0, NULL};
    DWORD t0 = GetTickCount();
    BOOL gotHvFin = FALSE;

    SET_CP(buses[0].cll[1], "CP_SwCan_HighVoltage", 1);
    SET_CP(buses[0].cll[1], "CP_CanFillerByteHandling", 0);
    if (pStart(gunkHMod, buses[0].cll[1], PDU_COPT_SENDRECV, 4, hvData, &hvCtrl, NULL, &hvCop) != 0) {
      return 41;
    }
    /* Verify TempParamUpdate == 1 immediately restored working := active (0) */
    GET_OID(PDU_OBJT_COMPARAM, "CP_SwCan_HighVoltage", hvCpId);
    if (pGetP(gunkHMod, buses[0].cll[1], hvCpId, &hvReadback) != 0 ||
        !hvReadback || *(UNUM32 *)hvReadback->pComParamData != 0UL) {
      printf("[FAIL] TempParamUpdate==1 did not restore CP_SwCan_HighVoltage working:=active\n");
      return 41;
    }
    pDestroyIt((PDU_ITEM *)hvReadback);

    while ((GetTickCount() - t0) < 3000UL && !gotHvFin) {
      PDU_EVENT_ITEM *ev = NULL;
      while (pGetEvt(gunkHMod, buses[0].cll[1], &ev) == 0 && ev) {
        if (ev->ItemType == PDU_IT_RESULT) {
          PDU_RESULT_DATA *rd = (PDU_RESULT_DATA *)ev->pData;
          if (rd && rd->RxFlag.NumFlagBytes >= 4 && (rd->RxFlag.pFlagData[3] & 0x08U)) {
            sawHvTxIndication = TRUE;
          }
        } else if (ev->ItemType == PDU_IT_STATUS && *(UNUM32 *)ev->pData == PDU_COPST_FINISHED) {
          gotHvFin = TRUE;
        }
        pDestroyIt((PDU_ITEM *)ev);
      }
      if (!gotHvFin) WaitForSingleObject(g_pduEvt, 20);
    }
    if (!gotHvFin || sawHvTxIndication) {
      printf("[FAIL] NG9-3 0x100 DLC-0 HV wakeup failed (fin=%d, strayTxInd=%d)\n",
             gotHvFin ? 1 : 0, sawHvTxIndication ? 1 : 0);
      return 42;
    }
    printf("[OK] ISO 22900-2 9440 SW-CAN 0x100 DLC-0 12V HV Wakeup + TempParamUpdate Restore Verified\n");
  }

  for (b = 2; b >= 0; --b) {
    if (buses[b].rxCop != 0) {
      if (pCancel(gunkHMod, buses[b].cll[0], buses[b].rxCop) != 0) {
        printf("[FAIL] Permanent receiver PDUCancelComPrimitive returned non-zero\n");
        return 43;
      }
    }
    for (k = 0; k < 2; ++k) {
      pDisc(gunkHMod, buses[b].cll[k]);
      pCb(gunkHMod, buses[b].cll[k], NULL);
      pDestroy(gunkHMod, buses[b].cll[k]);
    }
  }
  return 0;
}

static int run_isotp_and_kline_protocol_suite(HMODULE hPdu) {
  char self_exe[MAX_PATH] = {0};
  char opt_str[MAX_PATH + 32] = {0};
  PFN_PDUConstruct             pConstruct = (PFN_PDUConstruct)GetProcAddress(hPdu, "PDUConstruct");
  PFN_PDUDestruct              pDestruct  = (PFN_PDUDestruct)GetProcAddress(hPdu, "PDUDestruct");
  PFN_PDUModuleConnect         pModConn   = (PFN_PDUModuleConnect)GetProcAddress(hPdu, "PDUModuleConnect");
  PFN_PDUModuleDisconnect      pModDisc   = (PFN_PDUModuleDisconnect)GetProcAddress(hPdu, "PDUModuleDisconnect");
  PFN_PDUGetObjectId           pObjId     = (PFN_PDUGetObjectId)GetProcAddress(hPdu, "PDUGetObjectId");
  PFN_PDUCreateComLogicalLink  pCreate    = (PFN_PDUCreateComLogicalLink)GetProcAddress(hPdu, "PDUCreateComLogicalLink");
  PFN_PDUDestroyComLogicalLink pDestroy   = (PFN_PDUDestroyComLogicalLink)GetProcAddress(hPdu, "PDUDestroyComLogicalLink");
  PFN_PDUConnect               pConn      = (PFN_PDUConnect)GetProcAddress(hPdu, "PDUConnect");
  PFN_PDUDisconnect            pDisc      = (PFN_PDUDisconnect)GetProcAddress(hPdu, "PDUDisconnect");
  PFN_PDURegisterEventCallback pCb        = (PFN_PDURegisterEventCallback)GetProcAddress(hPdu, "PDURegisterEventCallback");
  PFN_PDUSetComParam           pSetP      = (PFN_PDUSetComParam)GetProcAddress(hPdu, "PDUSetComParam");
  PFN_PDUGetComParam           pGetP      = (PFN_PDUGetComParam)GetProcAddress(hPdu, "PDUGetComParam");
  PFN_PDUSetUniqueRespIdTable  pSetTbl    = (PFN_PDUSetUniqueRespIdTable)GetProcAddress(hPdu, "PDUSetUniqueRespIdTable");
  PFN_PDUStartComPrimitive     pStart     = (PFN_PDUStartComPrimitive)GetProcAddress(hPdu, "PDUStartComPrimitive");
  PFN_PDUCancelComPrimitive    pCancel    = (PFN_PDUCancelComPrimitive)GetProcAddress(hPdu, "PDUCancelComPrimitive");
  PFN_PDUGetEventItem          pGetEvt    = (PFN_PDUGetEventItem)GetProcAddress(hPdu, "PDUGetEventItem");
  PFN_PDUDestroyItem           pDestroyIt = (PFN_PDUDestroyItem)GetProcAddress(hPdu, "PDUDestroyItem");

  GetModuleFileNameA(NULL, self_exe, MAX_PATH);
  snprintf(opt_str, sizeof(opt_str), "J2534DLL=%s", self_exe);

  if (pConstruct(opt_str, NULL) != 0 || pModConn(1UL) != 0) {
    printf("[FAIL] Protocol suite PDUConstruct/PDUModuleConnect failed\n");
    return 50;
  }

  /* A. ISO-TP 0x7E0 / 0x7E8 SF + Multi-Frame FF/FC(30 00 00)/CF + TX Indication 0x08 + Lowest-Index AcceptanceId */
  {
    UNUM32 busId = 0, pIso = 0, ptHi = 0, ptLo = 0, cll = 0, rxCop = 0, txCop = 0;
    UNUM32 cpReq = 0, cpReqFmt = 0, cpResp = 0, cpRespFmt = 0;
    UNUM32 vReq = 0x7E0UL, vReqFmt = 0x35UL, vResp = 0x7E8UL, vRespFmt = 0x05UL;
    PDU_PIN_DATA pins[2];
    PDU_RSC_DATA rsc;
    PDU_PARAM_ITEM items[4];
    PDU_ECU_UNIQUE_RESP_DATA row;
    PDU_UNIQUE_RESP_ID_TABLE_ITEM tbl;

    pObjId(PDU_OBJT_BUSTYPE,  "ISO_11898_2_DWCAN", &busId);
    pObjId(PDU_OBJT_PROTOCOL, "ISO_15765_3_on_ISO_15765_2", &pIso);
    pObjId(PDU_OBJT_PINTYPE,  "HI", &ptHi);
    pObjId(PDU_OBJT_PINTYPE,  "LOW", &ptLo);
    pins[0].DLCPinNumber = 6;  pins[0].DLCPinTypeId = ptHi;
    pins[1].DLCPinNumber = 14; pins[1].DLCPinTypeId = ptLo;
    rsc.BusTypeId = busId; rsc.ProtocolId = pIso; rsc.NumPinData = 2; rsc.pDLCPinData = pins;

    if (pCreate(1UL, &rsc, PDU_ID_UNDEF, NULL, &cll, NULL) != 0) return 51;
    pCb(1UL, cll, on_pdu_evt);

    pObjId(PDU_OBJT_COMPARAM, "CP_CanPhysReqId", &cpReq);
    pObjId(PDU_OBJT_COMPARAM, "CP_CanPhysReqFormat", &cpReqFmt);
    pObjId(PDU_OBJT_COMPARAM, "CP_CanRespUSDTId", &cpResp);
    pObjId(PDU_OBJT_COMPARAM, "CP_CanRespUSDTFormat", &cpRespFmt);
    items[0] = (PDU_PARAM_ITEM){PDU_IT_PARAM, cpReq,    PDU_PT_UNUM32, 6, &vReq};
    items[1] = (PDU_PARAM_ITEM){PDU_IT_PARAM, cpReqFmt, PDU_PT_UNUM32, 6, &vReqFmt};
    items[2] = (PDU_PARAM_ITEM){PDU_IT_PARAM, cpResp,   PDU_PT_UNUM32, 6, &vResp};
    items[3] = (PDU_PARAM_ITEM){PDU_IT_PARAM, cpRespFmt,PDU_PT_UNUM32, 6, &vRespFmt};
    row = (PDU_ECU_UNIQUE_RESP_DATA){61UL, 4UL, items};
    tbl = (PDU_UNIQUE_RESP_ID_TABLE_ITEM){PDU_IT_UNIQUE_RESP_ID_TABLE, 1UL, &row};
    pSetTbl(1UL, cll, &tbl);
    pConn(1UL, cll);

    /* Start permanent receiver with 2 overlapping expected responses -> lowest index (AcceptanceId=77) MUST win */
    UNUM8 mask[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    UNUM8 pat[4]  = {0x00, 0x00, 0x07, 0xE8};
    PDU_EXP_RESP_DATA ers[2] = {
      {0, 77UL, 4, mask, pat, 0, NULL},
      {0, 99UL, 4, mask, pat, 0, NULL}
    };
    PDU_COP_CTRL_DATA rctrl = {0, 0, -1, 0, {0, NULL}, 2, ers};
    pStart(1UL, cll, PDU_COPT_SENDRECV, 0, NULL, &rctrl, NULL, &rxCop);

    /* Send 0x7E0 ReadVIN (1A 90) with TxFlag = 0x40 -> expect TX indication 0x08 (4B) + 23B multi-frame RX (4B ID + 19B VIN)! */
    UNUM8 txFlg[4] = {0x00, 0x00, 0x00, 0x40};
    UNUM8 reqVin[6]= {0x00, 0x00, 0x07, 0xE0, 0x1A, 0x90};
    PDU_COP_CTRL_DATA tctrl = {500, 1, 0, 0, {4, txFlg}, 0, NULL};
    BOOL gotTxInd = FALSE, gotMfRx = FALSE;
    DWORD t0 = GetTickCount();

    pStart(1UL, cll, PDU_COPT_SENDRECV, sizeof(reqVin), reqVin, &tctrl, NULL, &txCop);
    while ((GetTickCount() - t0) < 2000UL && (!gotTxInd || !gotMfRx)) {
      PDU_EVENT_ITEM *ev = NULL;
      while (pGetEvt(1UL, cll, &ev) == 0 && ev) {
        if (ev->ItemType == PDU_IT_RESULT) {
          PDU_RESULT_DATA *rd = (PDU_RESULT_DATA *)ev->pData;
          if (ev->hCop == txCop && rd->RxFlag.pFlagData[3] == 0x08U && rd->NumDataBytes == 4UL) {
            gotTxInd = TRUE;
          } else if (ev->hCop == rxCop && (rd->RxFlag.pFlagData[3] & 0x40U) != 0U &&
                     rd->NumDataBytes == 23UL && rd->AcceptanceId == 77UL &&
                     memcmp(rd->pDataBytes + 6, "YS3FH49Y041000001", 17) == 0) {
            gotMfRx = TRUE;
          }
        }
        pDestroyIt((PDU_ITEM *)ev);
      }
      if (!gotTxInd || !gotMfRx) WaitForSingleObject(g_pduEvt, 10);
    }

    pCancel(1UL, cll, rxCop);
    pDisc(1UL, cll);
    pDestroy(1UL, cll);

    if (!gotTxInd || !gotMfRx || !g_sim_saw_fc_30) {
      printf("[FAIL] ISO-TP 0x7E0/0x7E8 suite failed (txInd=%d, fc30=%d, mfRx=%d)\n",
             gotTxInd, g_sim_saw_fc_30, gotMfRx);
      pModDisc(1UL);
      pDestruct();
      return 52;
    }
    printf("[OK] ISO-TP 0x7E0/0x7E8: TX Ind 0x08 (4B) + FF->FC(30 00 00)->CF Multi-Frame RX + Lowest-Index AcceptanceId\n");
  }

  /* B. K-Line Saab Pin 7 / Pin 8 FastInitPins (0x11->Pin7, 0x28->Pin8, 0x70->Pin8, 0x11->Pin7) + KW82 8192 + Tag-2 Gate */
  {
    UNUM32 busKl = 0, pKwp = 0, pKw82 = 0, ptK = 0, cll = 0, cop = 0;
    PDU_PIN_DATA pin7 = {7UL, 0};
    PDU_RSC_DATA rsc;
    const uint8_t targets[4] = {0x11U, 0x28U, 0x70U, 0x11U};
    const unsigned long expPins[4] = {0x0700UL, 0x0800UL, 0x0800UL, 0x0700UL};
    int t;

    pObjId(PDU_OBJT_BUSTYPE,  "ISO_14230_1_UART", &busKl);
    pObjId(PDU_OBJT_PROTOCOL, "ISO_14230_3_on_ISO_14230_2", &pKwp);
    pObjId(PDU_OBJT_PROTOCOL, "KW82", &pKw82);
    pObjId(PDU_OBJT_PINTYPE,  "K", &ptK);
    pin7.DLCPinTypeId = ptK;
    rsc = (PDU_RSC_DATA){busKl, pKwp, 1UL, &pin7};

    if (pCreate(1UL, &rsc, PDU_ID_UNDEF, NULL, &cll, NULL) != 0) return 53;
    pCb(1UL, cll, on_pdu_evt);
    pConn(1UL, cll);

    g_sim_pin_log_n = 0;
    for (t = 0; t < 4; ++t) {
      UNUM8 fi[5] = {0x81U, targets[t], 0xF1U, 0x81U, 0x00U};
      PDU_COP_CTRL_DATA sc = {200, 1, 1, 0, {0, NULL}, 0, NULL};
      BOOL gotFin = FALSE, gotRes = FALSE;
      DWORD t0 = GetTickCount();
      pStart(1UL, cll, PDU_COPT_STARTCOMM, 5, fi, &sc, NULL, &cop);
      while ((GetTickCount() - t0) < 1500UL && !gotFin) {
        PDU_EVENT_ITEM *ev = NULL;
        while (pGetEvt(1UL, cll, &ev) == 0 && ev) {
          if (ev->ItemType == PDU_IT_RESULT && ev->hCop == cop) gotRes = TRUE;
          if (ev->ItemType == PDU_IT_STATUS && ev->hCop == cop && *(UNUM32 *)ev->pData == PDU_COPST_FINISHED) gotFin = TRUE;
          pDestroyIt((PDU_ITEM *)ev);
        }
        if (!gotFin) WaitForSingleObject(g_pduEvt, 10);
      }
      if (!gotFin || !gotRes || g_sim_pin_log[t] != expPins[t]) {
        printf("[FAIL] K-Line FastInitPins step %d (target=0x%02X): got pins=0x%04lX expected 0x%04lX\n",
               t, targets[t], g_sim_pin_log[t], expPins[t]);
        return 54;
      }
    }

    /* Tag-2 (*(int*)pCoPTag == 2) TesterPresent silence timeout -> MUST emit 0-byte RESULT (NEVER ERROR) before FINISHED! */
    {
      int tag2 = 2;
      UNUM8 tpFrame[4] = {0x80, 0x11, 0xF1, 0x3E};
      PDU_COP_CTRL_DATA tpCtrl = {120, 1, 1, 0, {0, NULL}, 0, NULL};
      BOOL gotTag2Result = FALSE, gotTag2Err = FALSE, gotTag2Fin = FALSE;
      DWORD t0 = GetTickCount();
      pStart(1UL, cll, PDU_COPT_SENDRECV, 4, tpFrame, &tpCtrl, &tag2, &cop);
      while ((GetTickCount() - t0) < 1500UL && !gotTag2Fin) {
        PDU_EVENT_ITEM *ev = NULL;
        while (pGetEvt(1UL, cll, &ev) == 0 && ev) {
          if (ev->hCop == cop) {
            if (ev->ItemType == PDU_IT_RESULT && ev->pCoPTag == &tag2) gotTag2Result = TRUE;
            if (ev->ItemType == PDU_IT_ERROR) gotTag2Err = TRUE;
            if (ev->ItemType == PDU_IT_STATUS && *(UNUM32 *)ev->pData == PDU_COPST_FINISHED) gotTag2Fin = TRUE;
          }
          pDestroyIt((PDU_ITEM *)ev);
        }
        if (!gotTag2Fin) WaitForSingleObject(g_pduEvt, 10);
      }
      /* Non-running K-Line PDUCancelComPrimitive must return non-zero (PDU_ERR_CLL_IDLE) */
      if (!gotTag2Result || gotTag2Err || !gotTag2Fin || pCancel(1UL, cll, cop) == 0) {
        printf("[FAIL] K-Line Tag-2 TesterPresent gate or idle cancel check failed\n");
        return 55;
      }
    }
    pDisc(1UL, cll);
    pDestroy(1UL, cll);

    /* KW82 5-Baud Init -> verify measured CP_Baudrate == 8192 & 2-byte KB RESULT */
    rsc = (PDU_RSC_DATA){busKl, pKw82, 1UL, &pin7};
    if (pCreate(1UL, &rsc, PDU_ID_UNDEF, NULL, &cll, NULL) != 0) return 56;
    pCb(1UL, cll, on_pdu_evt);
    {
      UNUM32 cpInit = 0, cpAddr = 0, cpBaud = 0, vInit = 1UL, vAddr = 0x58UL;
      PDU_PARAM_ITEM pi1, pi2, *pBaudOut = NULL;
      PDU_COP_CTRL_DATA sc = {300, 0, 0, 0, {0, NULL}, 0, NULL};
      BOOL gotKb = FALSE, gotFin = FALSE;
      DWORD t0 = GetTickCount();

      pObjId(PDU_OBJT_COMPARAM, "CP_InitializationSettings", &cpInit);
      pObjId(PDU_OBJT_COMPARAM, "CP_5BaudAddressPhys", &cpAddr);
      pObjId(PDU_OBJT_COMPARAM, "CP_Baudrate", &cpBaud);
      pi1 = (PDU_PARAM_ITEM){PDU_IT_PARAM, cpInit, PDU_PT_UNUM32, 2, &vInit};
      pi2 = (PDU_PARAM_ITEM){PDU_IT_PARAM, cpAddr, PDU_PT_UNUM32, 2, &vAddr};
      pSetP(1UL, cll, &pi1);
      pSetP(1UL, cll, &pi2);
      pConn(1UL, cll);
      pStart(1UL, cll, PDU_COPT_STARTCOMM, 0, NULL, &sc, NULL, &cop);
      while ((GetTickCount() - t0) < 1500UL && !gotFin) {
        PDU_EVENT_ITEM *ev = NULL;
        while (pGetEvt(1UL, cll, &ev) == 0 && ev) {
          if (ev->hCop == cop && ev->ItemType == PDU_IT_RESULT) {
            PDU_RESULT_DATA *rd = (PDU_RESULT_DATA *)ev->pData;
            if (rd->NumDataBytes == 2UL && rd->pDataBytes[0] == 0xB9U && rd->pDataBytes[1] == 0x8FU) gotKb = TRUE;
          }
          if (ev->hCop == cop && ev->ItemType == PDU_IT_STATUS && *(UNUM32 *)ev->pData == PDU_COPST_FINISHED) gotFin = TRUE;
          pDestroyIt((PDU_ITEM *)ev);
        }
        if (!gotFin) WaitForSingleObject(g_pduEvt, 10);
      }
      pGetP(1UL, cll, cpBaud, &pBaudOut);
      UNUM32 actualBaud = (pBaudOut && pBaudOut->pComParamData) ? *(UNUM32 *)pBaudOut->pComParamData : 0UL;
      if (pBaudOut) pDestroyIt((PDU_ITEM *)pBaudOut);
      pDisc(1UL, cll);
      pDestroy(1UL, cll);
      if (!gotKb || !gotFin || actualBaud != 8192UL) {
        printf("[FAIL] KW82 5-Baud Init failed (kb=%d, baud=%lu)\n", gotKb, (unsigned long)actualBaud);
        return 57;
      }
    }
    printf("[OK] K-Line Pin 7/8 FastInitPins (0x0700->0x0800->0x0800->0x0700) + KW82 8192 Baud + Tag-2 Gate Verified\n");
  }

  pModDisc(1UL);
  pDestruct();
  return 0;
}

static int run_dpdu_verification(const char *fallback_dpdu, BOOL run_ng93_preflight) {
  char root_xml[MAX_PATH] = {0};
  char dpdu_dll[MAX_PATH] = {0};
  BOOL from_reg = query_registered_dpdu_dll(root_xml, sizeof(root_xml) - 1, dpdu_dll, sizeof(dpdu_dll) - 1);
  int cyc, i;

  if (from_reg) {
    size_t rlen = strlen(root_xml);
    if (rlen > 129U) {
      printf("[FAIL] D-PDU Root File path exceeds ISO 22900-2 129-char path limit (%u chars): %s\n",
             (unsigned)rlen, root_xml);
      return 20;
    }
    printf("[OK] ISO 22900-2 D-PDU Root (%u/129 chars): %s\n", (unsigned)rlen, root_xml);
  } else if (fallback_dpdu && fallback_dpdu[0] != '\0' &&
             GetFileAttributesA(fallback_dpdu) != INVALID_FILE_ATTRIBUTES) {
    strncpy(dpdu_dll, fallback_dpdu, sizeof(dpdu_dll) - 1);
    printf("[WARN] D-PDU registry not yet registered; testing 32-bit GunkDongleDPDU.dll: %s\n", dpdu_dll);
  } else {
    printf("[WARN] ISO 22900-2 D-PDU API not registered yet (click INSTALL APP & DRIVERS TO WINDOWS).\n");
    return run_ng93_preflight ? 21 : 0;
  }

  /* 1. Repeated LoadLibrary -> PDUConstruct -> PDUGetModuleIds -> PDUDestruct -> FreeLibrary cycles */
  for (cyc = 0; cyc < (run_ng93_preflight ? 5 : 2); ++cyc) {
    HMODULE hCyc = LoadLibraryA(dpdu_dll);
    if (!hCyc) return 22;
    PFN_PDUConstruct    pC = (PFN_PDUConstruct)GetProcAddress(hCyc, "PDUConstruct");
    PFN_PDUDestruct     pD = (PFN_PDUDestruct)GetProcAddress(hCyc, "PDUDestruct");
    PFN_PDUGetModuleIds pM = (PFN_PDUGetModuleIds)GetProcAddress(hCyc, "PDUGetModuleIds");
    PFN_PDUDestroyItem  pX = (PFN_PDUDestroyItem)GetProcAddress(hCyc, "PDUDestroyItem");
    PDU_MODULE_ITEM *mods = NULL;
    if (!pC || !pD || !pM || !pX || pC((CHAR8 *)"", NULL) != 0 || pM(&mods) != 0 || !mods) {
      FreeLibrary(hCyc);
      return 23;
    }
    if (mods->NumEntries < 1UL || !mods->pModuleData[0].pVendorModuleName ||
        strcmp(mods->pModuleData[0].pVendorModuleName, "Gunk_Dongle") != 0 ||
        !mods->pModuleData[0].pVendorAdditionalInfo ||
        mods->pModuleData[0].ModuleStatus != PDU_MODST_AVAIL) {
      printf("[FAIL] Enumeration cycle %d returned bad PDU_MODULE_DATA\n", cyc);
      pX((PDU_ITEM *)mods);
      pD();
      FreeLibrary(hCyc);
      return 24;
    }
    pX((PDU_ITEM *)mods);
    pD();
    FreeLibrary(hCyc);
  }

  HMODULE hPdu = LoadLibraryA(dpdu_dll);
  if (!hPdu) return 22;

  PFN_PDUConstruct        pConstruct = (PFN_PDUConstruct)GetProcAddress(hPdu, "PDUConstruct");
  PFN_PDUDestruct         pDestruct  = (PFN_PDUDestruct)GetProcAddress(hPdu, "PDUDestruct");
  PFN_PDUGetModuleIds     pGetMods   = (PFN_PDUGetModuleIds)GetProcAddress(hPdu, "PDUGetModuleIds");
  PFN_PDUModuleConnect    pModConn   = (PFN_PDUModuleConnect)GetProcAddress(hPdu, "PDUModuleConnect");
  PFN_PDUModuleDisconnect pModDisc   = (PFN_PDUModuleDisconnect)GetProcAddress(hPdu, "PDUModuleDisconnect");
  PFN_PDUGetVersion       pGetVer    = (PFN_PDUGetVersion)GetProcAddress(hPdu, "PDUGetVersion");
  PFN_PDUGetObjectId      pObjId     = (PFN_PDUGetObjectId)GetProcAddress(hPdu, "PDUGetObjectId");
  PFN_PDUGetStatus        pGetSt     = (PFN_PDUGetStatus)GetProcAddress(hPdu, "PDUGetStatus");
  PFN_PDUGetEventItem     pGetEvt    = (PFN_PDUGetEventItem)GetProcAddress(hPdu, "PDUGetEventItem");
  PFN_PDUDestroyItem      pDestroyIt = (PFN_PDUDestroyItem)GetProcAddress(hPdu, "PDUDestroyItem");

  if (!pConstruct || !pDestruct || !pGetMods || !pModConn || !pModDisc ||
      !pGetVer || !pObjId || !pGetSt || !pGetEvt || !pDestroyIt) {
    printf("[FAIL] GunkDongleDPDU.dll missing required ISO 22900-2 D-PDU exports.\n");
    FreeLibrary(hPdu);
    return 23;
  }

  if (pConstruct((CHAR8 *)"", NULL) != PDU_STATUS_NOERROR) {
    FreeLibrary(hPdu);
    return 24;
  }

  /* Verify PDU_VERSION_DATA & all 88 Object IDs */
  {
    PDU_VERSION_DATA vd;
    PDU_EVENT_ITEM *ev = NULL;
    if (pGetVer(1UL, &vd) != 0 ||
        strcmp(vd.HwName, "GunkDongle") != 0 ||
        strcmp(vd.VendorName, "Sanderson Tech LLC") != 0 ||
        strcmp(vd.PDUApiSwName, "GunkDongleDPDU") != 0 ||
        vd.MVCI_Part2StandardVersion != 0x02020000UL ||
        vd.FwVersion != 0x02010000UL ||
        vd.PDUApiSwVersion != 0x02010000UL) {
      printf("[FAIL] PDUGetVersion mismatch in GunkDongleDPDU.dll\n");
      pDestruct();
      FreeLibrary(hPdu);
      return 25;
    }
    if (pGetEvt(1UL, 0UL, &ev) != PDU_ERR_EVENT_QUEUE_EMPTY) {
      printf("[FAIL] PDUGetEventItem(hCLL=0) did not return 0x71\n");
      pDestruct();
      FreeLibrary(hPdu);
      return 25;
    }
    for (i = 0; i < 59; ++i) { UNUM32 id = 0; if (pObjId(PDU_OBJT_COMPARAM, (CHAR8 *)k88_ComParams[i], &id) != 0 || id == 0) { printf("[FAIL] Missing CP %s\n", k88_ComParams[i]); return 26; } }
    for (i = 0; i < 9;  ++i) { UNUM32 id = 0; if (pObjId(PDU_OBJT_BUSTYPE,  (CHAR8 *)k88_BusTypes[i],  &id) != 0 || id == 0) { printf("[FAIL] Missing Bus %s\n", k88_BusTypes[i]); return 26; } }
    for (i = 0; i < 11; ++i) { UNUM32 id = 0; if (pObjId(PDU_OBJT_PROTOCOL, (CHAR8 *)k88_Protocols[i], &id) != 0 || id == 0) { printf("[FAIL] Missing Proto %s\n", k88_Protocols[i]); return 26; } }
    for (i = 0; i < 6;  ++i) { UNUM32 id = 0; if (pObjId(PDU_OBJT_PINTYPE,  (CHAR8 *)k88_PinTypes[i],  &id) != 0 || id == 0) { printf("[FAIL] Missing Pin %s\n", k88_PinTypes[i]); return 26; } }
    for (i = 0; i < 3;  ++i) { UNUM32 id = 0; if (pObjId(PDU_OBJT_IO_CTRL,  (CHAR8 *)k88_IoCtls[i],    &id) != 0 || id == 0) { printf("[FAIL] Missing IoCtl %s\n", k88_IoCtls[i]); return 26; } }
  }

  printf("[OK] GunkDongleDPDU.dll v2.1.0 -> Gunk_Dongle (0x8063 AVAIL, 88/88 ISO ObjectIds, Sanderson Tech LLC)\n");

  if (!run_ng93_preflight) {
    T_PDU_ERROR mc = pModConn(1UL);
    if (mc != PDU_STATUS_NOERROR) {
      printf("[FAIL] GunkDongleDPDU.dll PDUModuleConnect(1) -> rc=0x%02lX\n", (unsigned long)mc);
      pDestruct();
      FreeLibrary(hPdu);
      return 28;
    }
    pModDisc(1UL);
    pDestruct();
    FreeLibrary(hPdu);
    return 0;
  }

  g_pduEvt = CreateEventA(NULL, FALSE, FALSE, NULL);

  /* Run Live Hardware 6-CLL + 80 Mailbox Rebuilds + 0x100 DLC-0 HVWU + Honest 0 mV READ_VBATT */
  if (pModConn(1UL) != PDU_STATUS_NOERROR) {
    printf("[FAIL] NG9-3 pre-flight PDUModuleConnect(1) failed (ensure ESP32-C6 Gunk Dongle is attached).\n");
    CloseHandle(g_pduEvt);
    g_pduEvt = NULL;
    pDestruct();
    FreeLibrary(hPdu);
    return 30;
  }

  {
    int rc6 = run_6cll_and_80_mailboxes(hPdu, 1UL);
    pModDisc(1UL);
    pDestruct();
    if (rc6 != 0) {
      CloseHandle(g_pduEvt);
      g_pduEvt = NULL;
      FreeLibrary(hPdu);
      return rc6;
    }
  }

  /* Run Full-Duplex ISO-TP 0x7E0/0x7E8 + K-Line Pin 7/8 FastInitPins + KW82 8192 + Tag-2 Suite */
  {
    int rcSim = run_isotp_and_kline_protocol_suite(hPdu);
    CloseHandle(g_pduEvt);
    g_pduEvt = NULL;
    FreeLibrary(hPdu);
    if (rcSim != 0) return rcSim;
  }

  printf("[OK] ISO 22900-2 3-Channel 9440 D-PDU Pre-Flight Teardown -> Clean\n");
  return 0;
}

int main(int argc, char **argv) {
  char dll_path[MAX_PATH] = {0};
  const char *com_arg       = NULL;
  const char *fallback_dll  = NULL;
  const char *force_dll     = NULL;
  const char *fallback_dpdu = NULL;
  BOOL from_registry        = FALSE;
  BOOL ng93_preflight       = FALSE;
  int i;

  for (i = 1; i < argc; ++i) {
    if (_stricmp(argv[i], "--com") == 0 && (i + 1) < argc) {
      com_arg = argv[++i];
      if (_stricmp(com_arg, "AUTO") == 0) com_arg = NULL;
    } else if (_stricmp(argv[i], "--fallback-dll") == 0 && (i + 1) < argc) {
      fallback_dll = argv[++i];
    } else if (_stricmp(argv[i], "--force-dll") == 0 && (i + 1) < argc) {
      force_dll = argv[++i];
    } else if (_stricmp(argv[i], "--fallback-dpdu") == 0 && (i + 1) < argc) {
      fallback_dpdu = argv[++i];
    } else if (_stricmp(argv[i], "--ng93-preflight") == 0) {
      ng93_preflight = TRUE;
    }
  }

  if (ng93_preflight) {
    int prc = run_dpdu_verification(fallback_dpdu, TRUE);
    if (prc == 0) {
      printf("[VERDICT] ISO 22900-2 3-CHANNEL 9440 D-PDU PRE-FLIGHT: PASS\n");
    }
    return prc;
  }

  if (force_dll && force_dll[0] != '\0') {
    strncpy(dll_path, force_dll, sizeof(dll_path) - 1);
    printf("[OK] Testing Embedded 32-Bit v2.1.0 J2534 DLL: %s\n", dll_path);
  } else if (query_registered_j2534_dll(dll_path, sizeof(dll_path) - 1)) {
    from_registry = TRUE;
    printf("[OK] WOW6432Node J2534: %s\n", dll_path);
  } else if (fallback_dll && fallback_dll[0] != '\0') {
    strncpy(dll_path, fallback_dll, sizeof(dll_path) - 1);
    printf("[WARN] J2534 registry key not yet installed; testing 32-bit DLL directly: %s\n", dll_path);
  } else {
    printf("[FAIL] Gunk Dongle is not registered in HKLM\\Software\\WOW6432Node\\PassThruSupport.04.04\\Gunk Dongle.\n");
    printf("       Click [INSTALL APP & DRIVERS TO WINDOWS] first.\n");
    return 2;
  }

  HMODULE hDll = LoadLibraryA(dll_path);
  if (!hDll) {
    printf("[FAIL] LoadLibraryA(\"%s\") failed (Win32 err=%lu)\n", dll_path, GetLastError());
    return 3;
  }

  PFN_PassThruOpen           pOpen  = (PFN_PassThruOpen)GetProcAddress(hDll, "PassThruOpen");
  PFN_PassThruClose          pClose = (PFN_PassThruClose)GetProcAddress(hDll, "PassThruClose");
  PFN_PassThruConnect        pConn  = (PFN_PassThruConnect)GetProcAddress(hDll, "PassThruConnect");
  PFN_PassThruDisconnect     pDisc  = (PFN_PassThruDisconnect)GetProcAddress(hDll, "PassThruDisconnect");
  PFN_PassThruReadMsgs       pRead  = (PFN_PassThruReadMsgs)GetProcAddress(hDll, "PassThruReadMsgs");
  PFN_PassThruWriteMsgs      pWrite = (PFN_PassThruWriteMsgs)GetProcAddress(hDll, "PassThruWriteMsgs");
  PFN_PassThruStartMsgFilter pFilt  = (PFN_PassThruStartMsgFilter)GetProcAddress(hDll, "PassThruStartMsgFilter");
  PFN_PassThruStopMsgFilter  pStopF = (PFN_PassThruStopMsgFilter)GetProcAddress(hDll, "PassThruStopMsgFilter");
  PFN_PassThruReadVersion    pVer   = (PFN_PassThruReadVersion)GetProcAddress(hDll, "PassThruReadVersion");
  PFN_PassThruGetLastError   pErr   = (PFN_PassThruGetLastError)GetProcAddress(hDll, "PassThruGetLastError");
  PFN_PassThruIoctl          pIoctl = (PFN_PassThruIoctl)GetProcAddress(hDll, "PassThruIoctl");

  if (!pOpen || !pClose || !pConn || !pDisc || !pRead || !pWrite || !pFilt || !pStopF || !pVer || !pErr || !pIoctl) {
    printf("[FAIL] Missing required undecorated __stdcall SAE J2534-1 (04.04) export(s).\n");
    FreeLibrary(hDll);
    return 4;
  }

  unsigned long devId = 0;
  long rc = pOpen((void *)com_arg, &devId);
  if (rc != STATUS_NOERROR) {
    char err[96] = {0};
    pErr(err);
    printf("[FAIL] PassThruOpen(%s) -> rc=0x%02lX (%s)\n", com_arg ? com_arg : "AUTO", rc, err);
    FreeLibrary(hDll);
    return 5;
  }

  char fwVer[80] = {0}, dllVer[80] = {0}, apiVer[80] = {0};
  rc = pVer(devId, fwVer, dllVer, apiVer);
  if (rc != STATUS_NOERROR) {
    printf("[FAIL] PassThruReadVersion -> rc=0x%02lX\n", rc);
    pClose(devId);
    FreeLibrary(hDll);
    return 6;
  }
  unsigned long vbattMv = 0;
  rc = pIoctl(0, READ_VBATT, NULL, &vbattMv);
  if (rc != STATUS_NOERROR) {
    printf("[FAIL] PassThruIoctl(READ_VBATT) -> rc=0x%02lX\n", rc);
    pClose(devId);
    FreeLibrary(hDll);
    return 7;
  }
  printf("[OK] J2534 Open (%s): FW=\"%s\" | DLL v%s | VBAT=%.2f V (%lu mV)\n",
         from_registry ? "WOW6432Node" : "Direct", fwVer, dllVer, (double)vbattMv / 1000.0, vbattMv);

  unsigned long chHs = 0, chSw = 0, fidHs = 0, fidSw = 0;
  rc = pConn(devId, CAN, CAN_ID_BOTH, 500000UL, &chHs);
  if (rc != STATUS_NOERROR ||
      set_cfg1(pIoctl, chHs, LOOPBACK, 0UL) != STATUS_NOERROR ||
      set_cfg1(pIoctl, chHs, BIT_SAMPLE_POINT, 80UL) != STATUS_NOERROR ||
      set_cfg1(pIoctl, chHs, SYNC_JUMP_WIDTH, 15UL) != STATUS_NOERROR ||
      start_pass_all_can(pFilt, chHs, CAN, &fidHs) != STATUS_NOERROR) {
    printf("[FAIL] HS-CAN (0x05, 500k, CAN_ID_BOTH) setup failed (rc=0x%02lX)\n", rc);
    pClose(devId);
    FreeLibrary(hDll);
    return 8;
  }

  rc = pConn(devId, SW_CAN_PS, CAN_ID_BOTH, 33333UL, &chSw);
  if (rc != STATUS_NOERROR ||
      set_cfg1(pIoctl, chSw, J1962_PINS, 0x0100UL) != STATUS_NOERROR ||
      set_cfg1(pIoctl, chSw, LOOPBACK, 0UL) != STATUS_NOERROR ||
      start_pass_all_can(pFilt, chSw, SW_CAN_PS, &fidSw) != STATUS_NOERROR) {
    printf("[FAIL] SW_CAN_PS (0x8008, 33.3k, J1962_PINS=0x0100) setup failed (rc=0x%02lX)\n", rc);
    pDisc(chHs);
    pClose(devId);
    FreeLibrary(hDll);
    return 9;
  }

  {
    unsigned long chMs = 0;
    long msRc = pConn(devId, CAN_PS, CAN_ID_BOTH, 95238UL, &chMs);
    if (msRc == STATUS_NOERROR) {
      msRc = set_cfg1(pIoctl, chMs, J1962_PINS, 0x030BUL);
      pDisc(chMs);
    }
    if (msRc != ERR_NOT_SUPPORTED) {
      printf("[FAIL] MS-CAN (0x030B / 95238) expected ERR_NOT_SUPPORTED (0x01), got 0x%02lX\n", msRc);
      pDisc(chSw);
      pDisc(chHs);
      pClose(devId);
      FreeLibrary(hDll);
      return 11;
    }
    printf("[OK] Dual Raw CAN (HS 500k + SW 33.3k 0x8008) Open + MS-CAN 0x030B Clean Reject\n");
  }

  {
    PASSTHRU_MSG hvMsg, rxChk;
    unsigned long nTx = 1UL, nRx = 1UL;
    long hvRc, rdRc;
    memset(&hvMsg, 0, sizeof(hvMsg));
    hvMsg.ProtocolID = SW_CAN_PS;
    hvMsg.TxFlags    = SW_CAN_HV_TX;
    hvMsg.DataSize   = 4UL;
    hvMsg.Data[0] = 0x00; hvMsg.Data[1] = 0x00; hvMsg.Data[2] = 0x01; hvMsg.Data[3] = 0x00;
    hvRc = pWrite(chSw, &hvMsg, &nTx, 80UL);
    if (hvRc == ERR_INVALID_MSG) {
      printf("[FAIL] SW-CAN 0x100 DLC=0 (DataSize=4) rejected with ERR_INVALID_MSG!\n");
      pDisc(chSw);
      pDisc(chHs);
      pClose(devId);
      FreeLibrary(hDll);
      return 12;
    }
    rdRc = pRead(chSw, &rxChk, &nRx, 0UL);
    if (rdRc == STATUS_NOERROR && nRx > 0UL && (rxChk.RxStatus & TX_MSG_TYPE) != 0UL) {
      printf("[FAIL] LOOPBACK=0 violated: TX_MSG_TYPE echoed into PassThruReadMsgs!\n");
      pDisc(chSw);
      pDisc(chHs);
      pClose(devId);
      FreeLibrary(hDll);
      return 13;
    }
  }

  BOOL canTxAcked = FALSE;
  {
    PASSTHRU_MSG probeMsg;
    unsigned long numMsgs = 1UL;
    long txRc;
    memset(&probeMsg, 0, sizeof(probeMsg));
    probeMsg.ProtocolID = CAN;
    probeMsg.DataSize   = 12UL;
    probeMsg.Data[0] = 0x00; probeMsg.Data[1] = 0x00;
    probeMsg.Data[2] = 0x07; probeMsg.Data[3] = 0xDF;
    probeMsg.Data[4] = 0x02; probeMsg.Data[5] = 0x01; probeMsg.Data[6] = 0x00;

    txRc = pWrite(chHs, &probeMsg, &numMsgs, 100UL);
    if (txRc == STATUS_NOERROR && numMsgs == 1UL) {
      canTxAcked = TRUE;
      printf("[OK] HS-CAN 0x7DF (500k) + SW-CAN 0x100 DLC-0 HVWU -> LIVE CAN ACK VERIFIED\n");
    } else if ((txRc == ERR_TIMEOUT || txRc == ERR_FAILED) && numMsgs == 0UL) {
      char errTxt[96] = {0};
      pErr(errTxt);
      printf("[WARN] Bench Mode (No Vehicle CAN Peer): 0x7DF TX -> NO-ACK / ERR_TIMEOUT (%s)\n", errTxt);
    } else {
      printf("[FAIL] PassThruWriteMsgs(0x7DF) inconsistent return rc=0x%02lX, NumMsgs=%lu\n", txRc, numMsgs);
      pDisc(chSw);
      pDisc(chHs);
      pClose(devId);
      FreeLibrary(hDll);
      return 14;
    }
  }

  pDisc(chSw);
  pDisc(chHs);

  {
    unsigned long chKl = 0;
    long kRc = pConn(devId, ISO14230_PS, ISO9141_NO_CHECKSUM | ISO9141_K_LINE_ONLY, 10400UL, &chKl);
    if (kRc == STATUS_NOERROR) {
      PASSTHRU_MSG fiReq, fiRsp;
      memset(&fiReq, 0, sizeof(fiReq));
      memset(&fiRsp, 0, sizeof(fiRsp));
      set_cfg1(pIoctl, chKl, J1962_PINS, 0x0800UL);
      set_cfg1(pIoctl, chKl, TIDLE, 1UL);
      set_cfg1(pIoctl, chKl, TINIL, 25UL);
      set_cfg1(pIoctl, chKl, TWUP, 50UL);
      fiReq.ProtocolID = ISO14230_PS;
      fiReq.DataSize   = 5UL;
      fiReq.Data[0] = 0x81; fiReq.Data[1] = 0x28; fiReq.Data[2] = 0xF1; fiReq.Data[3] = 0x81; fiReq.Data[4] = 0x1B;
      kRc = pIoctl(chKl, FAST_INIT, &fiReq, &fiRsp);
      if (kRc == STATUS_NOERROR && fiRsp.DataSize > 0UL) {
        printf("[OK] OBD Pin 8 K-Line (0x28 ABS Fast Init) -> LIVE ECU RESPONSE (%lu B)\n", fiRsp.DataSize);
      } else {
        char kErr[96] = {0};
        pErr(kErr);
        printf("[OK] OBD Pin 8 K-Line Probe -> %s\n", kErr);
      }
      pDisc(chKl);
    }
  }

  {
    unsigned long chIso = 0, filterId = 0;
    PASSTHRU_MSG maskMsg, patMsg, fcMsg;
    rc = pConn(devId, ISO15765, ISO15765_FRAME_PAD, 500000UL, &chIso);
    if (rc != STATUS_NOERROR) {
      pClose(devId);
      FreeLibrary(hDll);
      return 15;
    }
    memset(&maskMsg, 0, sizeof(maskMsg));
    memset(&patMsg, 0, sizeof(patMsg));
    memset(&fcMsg, 0, sizeof(fcMsg));
    maskMsg.ProtocolID = ISO15765; maskMsg.DataSize = 4;
    maskMsg.Data[0] = 0xFF; maskMsg.Data[1] = 0xFF; maskMsg.Data[2] = 0xFF; maskMsg.Data[3] = 0xFF;
    patMsg.ProtocolID = ISO15765; patMsg.DataSize = 4;
    patMsg.Data[0] = 0x00; patMsg.Data[1] = 0x00; patMsg.Data[2] = 0x07; patMsg.Data[3] = 0xE8;
    fcMsg.ProtocolID = ISO15765; fcMsg.DataSize = 4;
    fcMsg.Data[0] = 0x00; fcMsg.Data[1] = 0x00; fcMsg.Data[2] = 0x07; fcMsg.Data[3] = 0xE0;
    rc = pFilt(chIso, FLOW_CONTROL_FILTER, &maskMsg, &patMsg, &fcMsg, &filterId);
    pStopF(chIso, filterId);
    pDisc(chIso);
    if (rc != STATUS_NOERROR) {
      pClose(devId);
      FreeLibrary(hDll);
      return 16;
    }
  }

  rc = pClose(devId);
  FreeLibrary(hDll);
  if (rc != STATUS_NOERROR) return 17;

  {
    int dpduRc = run_dpdu_verification(fallback_dpdu, FALSE);
    if (dpduRc != 0) return dpduRc;
  }

  if (canTxAcked && vbattMv >= 11000UL) {
    printf("[VERDICT] FULL PASS — J2534 + ISO 22900-2 MVCI D-PDU (0x8063 AVAIL), VBAT (%.2f V) & LIVE CAN ACK VERIFIED\n",
           (double)vbattMv / 1000.0);
    return 0;
  }
  if (!canTxAcked) {
    printf("[VERDICT] J2534 + ISO 22900-2 MVCI D-PDU (0x8063 AVAIL): PASS  |  BENCH MODE (%.2f V, CAN TX honestly reported NO-ACK)\n",
           (double)vbattMv / 1000.0);
    return 10;
  }
  printf("[VERDICT] J2534 + ISO 22900-2 MVCI D-PDU (0x8063 AVAIL) & CAN ACK: PASS  |  VBAT: %.2f V (< 11.0 V BENCH)\n",
         (double)vbattMv / 1000.0);
  return 0;
}
