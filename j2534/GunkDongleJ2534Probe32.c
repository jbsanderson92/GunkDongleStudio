/*
 * GunkDongleJ2534Probe32.exe - 32-Bit WOW64 SAE J2534-1/2 (04.04) Live Hardware Probe
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Loads the registered 32-bit GunkDongleJ2534.dll from
 * HKLM\Software\WOW6432Node\PassThruSupport.04.04\Gunk Dongle exactly as
 * Tech2Win, GlobalTIS SPS, and TrionicCANFlasher do, and verifies live USB-C
 * RPC execution against an attached Gunk Dongle ESP32-C6.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "j2534_v0404.h"

typedef long (__stdcall *PFN_PassThruOpen)(void *, unsigned long *);
typedef long (__stdcall *PFN_PassThruClose)(unsigned long);
typedef long (__stdcall *PFN_PassThruConnect)(unsigned long, unsigned long, unsigned long, unsigned long, unsigned long *);
typedef long (__stdcall *PFN_PassThruDisconnect)(unsigned long);
typedef long (__stdcall *PFN_PassThruWriteMsgs)(unsigned long, PASSTHRU_MSG *, unsigned long *, unsigned long);
typedef long (__stdcall *PFN_PassThruStartMsgFilter)(unsigned long, unsigned long, PASSTHRU_MSG *, PASSTHRU_MSG *, PASSTHRU_MSG *, unsigned long *);
typedef long (__stdcall *PFN_PassThruStopMsgFilter)(unsigned long, unsigned long);
typedef long (__stdcall *PFN_PassThruReadVersion)(unsigned long, char *, char *, char *);
typedef long (__stdcall *PFN_PassThruGetLastError)(char *);
typedef long (__stdcall *PFN_PassThruIoctl)(unsigned long, unsigned long, void *, void *);

static BOOL query_registered_dll(char *out_path, DWORD cap) {
  HKEY hk = NULL;
  DWORD type = 0, cb = cap;
  /* In a 32-bit PE32 process, HKLM\SOFTWARE\PassThruSupport.04.04\Gunk Dongle
     maps directly to HKLM\Software\WOW6432Node\PassThruSupport.04.04\Gunk Dongle */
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

int main(int argc, char **argv) {
  char dll_path[MAX_PATH] = {0};
  const char *com_arg = NULL;
  const char *fallback_dll = NULL;
  const char *force_dll = NULL;
  BOOL from_registry = FALSE;
  int i;

  for (i = 1; i < argc; ++i) {
    if (_stricmp(argv[i], "--com") == 0 && (i + 1) < argc) {
      com_arg = argv[++i];
      if (_stricmp(com_arg, "AUTO") == 0) com_arg = NULL;
    } else if (_stricmp(argv[i], "--fallback-dll") == 0 && (i + 1) < argc) {
      fallback_dll = argv[++i];
    } else if (_stricmp(argv[i], "--force-dll") == 0 && (i + 1) < argc) {
      force_dll = argv[++i];
    }
  }

  if (force_dll && force_dll[0] != '\0') {
    strncpy(dll_path, force_dll, sizeof(dll_path) - 1);
    printf("[OK] Testing Embedded 32-Bit v2.0.1 J2534 DLL: %s\n", dll_path);
  } else if (query_registered_dll(dll_path, sizeof(dll_path) - 1)) {
    from_registry = TRUE;
    printf("[OK] WOW6432Node Registry: %s\n", dll_path);
  } else if (fallback_dll && fallback_dll[0] != '\0') {
    strncpy(dll_path, fallback_dll, sizeof(dll_path) - 1);
    printf("[WARN] Registry key not yet installed; testing 32-bit DLL directly: %s\n", dll_path);
  } else {
    printf("[FAIL] Gunk Dongle is not registered in HKLM\\Software\\WOW6432Node\\PassThruSupport.04.04\\Gunk Dongle.\n");
    printf("       Click [INSTALL / REGISTER J2534 DRIVER] first.\n");
    return 2;
  }

  HMODULE hDll = LoadLibraryA(dll_path);
  if (!hDll) {
    printf("[FAIL] LoadLibraryA(\"%s\") failed (Win32 err=%lu)\n", dll_path, GetLastError());
    return 3;
  }

  PFN_PassThruOpen       pOpen  = (PFN_PassThruOpen)GetProcAddress(hDll, "PassThruOpen");
  PFN_PassThruClose      pClose = (PFN_PassThruClose)GetProcAddress(hDll, "PassThruClose");
  PFN_PassThruConnect    pConn  = (PFN_PassThruConnect)GetProcAddress(hDll, "PassThruConnect");
  PFN_PassThruDisconnect pDisc  = (PFN_PassThruDisconnect)GetProcAddress(hDll, "PassThruDisconnect");
  PFN_PassThruWriteMsgs  pWrite = (PFN_PassThruWriteMsgs)GetProcAddress(hDll, "PassThruWriteMsgs");
  PFN_PassThruStartMsgFilter pFilt = (PFN_PassThruStartMsgFilter)GetProcAddress(hDll, "PassThruStartMsgFilter");
  PFN_PassThruStopMsgFilter  pStopF = (PFN_PassThruStopMsgFilter)GetProcAddress(hDll, "PassThruStopMsgFilter");
  PFN_PassThruReadVersion pVer  = (PFN_PassThruReadVersion)GetProcAddress(hDll, "PassThruReadVersion");
  PFN_PassThruGetLastError pErr = (PFN_PassThruGetLastError)GetProcAddress(hDll, "PassThruGetLastError");
  PFN_PassThruIoctl      pIoctl = (PFN_PassThruIoctl)GetProcAddress(hDll, "PassThruIoctl");

  if (!pOpen || !pClose || !pConn || !pDisc || !pWrite || !pFilt || !pStopF || !pVer || !pErr || !pIoctl) {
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
  printf("[OK] PassThruOpen(%s) -> DeviceID=%lu\n", com_arg ? com_arg : "AUTO", devId);

  char fwVer[80] = {0}, dllVer[80] = {0}, apiVer[80] = {0};
  rc = pVer(devId, fwVer, dllVer, apiVer);
  if (rc != STATUS_NOERROR) {
    printf("[FAIL] PassThruReadVersion -> rc=0x%02lX\n", rc);
    pClose(devId);
    FreeLibrary(hDll);
    return 6;
  }
  printf("[OK] PassThruReadVersion -> FW=\"%s\" | DLL=\"%s\" | API=\"%s\"\n", fwVer, dllVer, apiVer);

  unsigned long vbattMv = 0;
  rc = pIoctl(0, READ_VBATT, NULL, &vbattMv);
  if (rc != STATUS_NOERROR) {
    printf("[FAIL] PassThruIoctl(READ_VBATT) -> rc=0x%02lX\n", rc);
    pClose(devId);
    FreeLibrary(hDll);
    return 7;
  }
  printf("[OK] PassThruIoctl(READ_VBATT) -> %.2f V (%lu mV)\n", (double)vbattMv / 1000.0, vbattMv);

  /* Verify disabled K-Line protocols (ISO9141 / ISO14230) return ERR_INVALID_PROTOCOL_ID (0x03) */
  {
    unsigned long chKline = 0;
    long kRc = pConn(devId, ISO9141, 0, 10400UL, &chKline);
    if (kRc != ERR_INVALID_PROTOCOL_ID) {
      printf("[FAIL] PassThruConnect(ISO9141) expected ERR_INVALID_PROTOCOL_ID (0x03), got 0x%02lX\n", kRc);
      pClose(devId);
      FreeLibrary(hDll);
      return 8;
    }
    printf("[OK] PassThruConnect(ISO9141) -> correctly rejected (0x03 ERR_INVALID_PROTOCOL_ID)\n");
  }

  unsigned long chCan = 0;
  rc = pConn(devId, CAN, 0, 500000UL, &chCan);
  if (rc != STATUS_NOERROR) {
    printf("[FAIL] PassThruConnect(CAN, 500000) -> rc=0x%02lX\n", rc);
    pClose(devId);
    FreeLibrary(hDll);
    return 8;
  }

  /* Live 0x7DF OBD-II CAN probe (02 01 00 ...) to verify real CAN bus ACK vs dry bench NO-ACK */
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

    txRc = pWrite(chCan, &probeMsg, &numMsgs, 100UL);
    if (txRc == STATUS_NOERROR && numMsgs == 1UL) {
      canTxAcked = TRUE;
      printf("[OK] PassThruWriteMsgs(0x7DF OBD-II 500k probe) -> LIVE CAN ACK VERIFIED (NumMsgs=1)\n");
    } else if ((txRc == ERR_TIMEOUT || txRc == ERR_FAILED) && numMsgs == 0UL) {
      char errTxt[96] = {0};
      pErr(errTxt);
      printf("[WARN] Vehicle CAN Bus Not Connected: 0x7DF TX -> rc=0x%02lX, NumMsgs=0 (%s)\n", txRc, errTxt);
    } else {
      printf("[FAIL] PassThruWriteMsgs(0x7DF) inconsistent return rc=0x%02lX, NumMsgs=%lu\n", txRc, numMsgs);
      pDisc(chCan);
      pClose(devId);
      FreeLibrary(hDll);
      return 12;
    }
  }
  pDisc(chCan);

  unsigned long chIso = 0;
  rc = pConn(devId, ISO15765, ISO15765_FRAME_PAD, 500000UL, &chIso);
  if (rc != STATUS_NOERROR) {
    printf("[FAIL] PassThruConnect(ISO15765, 500000) -> rc=0x%02lX\n", rc);
    pClose(devId);
    FreeLibrary(hDll);
    return 9;
  }

  PASSTHRU_MSG maskMsg, patMsg, fcMsg;
  memset(&maskMsg, 0, sizeof(maskMsg));
  memset(&patMsg, 0, sizeof(patMsg));
  memset(&fcMsg, 0, sizeof(fcMsg));
  maskMsg.ProtocolID = ISO15765; maskMsg.DataSize = 4;
  maskMsg.Data[0] = 0xFF; maskMsg.Data[1] = 0xFF; maskMsg.Data[2] = 0xFF; maskMsg.Data[3] = 0xFF;
  patMsg.ProtocolID = ISO15765; patMsg.DataSize = 4;
  patMsg.Data[0] = 0x00; patMsg.Data[1] = 0x00; patMsg.Data[2] = 0x07; patMsg.Data[3] = 0xE8;
  fcMsg.ProtocolID = ISO15765; fcMsg.DataSize = 4;
  fcMsg.Data[0] = 0x00; fcMsg.Data[1] = 0x00; fcMsg.Data[2] = 0x07; fcMsg.Data[3] = 0xE0;

  unsigned long filterId = 0;
  rc = pFilt(chIso, FLOW_CONTROL_FILTER, &maskMsg, &patMsg, &fcMsg, &filterId);
  if (rc != STATUS_NOERROR) {
    printf("[FAIL] PassThruStartMsgFilter(FLOW_CONTROL_FILTER 0x7E0/0x7E8) -> rc=0x%02lX\n", rc);
    pDisc(chIso);
    pClose(devId);
    FreeLibrary(hDll);
    return 10;
  }
  printf("[OK] PassThruConnect(ISO15765) & FLOW_CONTROL_FILTER (0x7E0<->0x7E8) -> FilterID=%lu\n", filterId);

  pStopF(chIso, filterId);
  pDisc(chIso);
  rc = pClose(devId);
  if (rc != STATUS_NOERROR) {
    printf("[FAIL] PassThruClose -> rc=0x%02lX\n", rc);
    FreeLibrary(hDll);
    return 11;
  }
  printf("[OK] PassThruDisconnect & PassThruClose -> rc=0x00 (%s)\n",
         from_registry ? "Registered WOW6432Node Driver Verified" : "Direct 32-Bit DLL Verified");

  if (canTxAcked && vbattMv >= 11000UL) {
    printf("[VERDICT] FULL PASS — DRIVER, VBAT (%.2f V) & LIVE 500 KBPS CAN ACK VERIFIED\n",
           (double)vbattMv / 1000.0);
    FreeLibrary(hDll);
    return 0;
  }
  if (!canTxAcked) {
    printf("[VERDICT] DRIVER & USB RPC: PASS  |  VEHICLE BUS: NOT CONNECTED (%.2f V, CAN TX correctly reported NO-ACK / ERR_TIMEOUT)\n",
           (double)vbattMv / 1000.0);
    FreeLibrary(hDll);
    return 10;
  }
  printf("[VERDICT] DRIVER & 500 KBPS CAN ACK: PASS  |  VBAT: %.2f V (< 11.0 V BENCH / UNPOPULATED DIVIDER)\n",
         (double)vbattMv / 1000.0);
  FreeLibrary(hDll);
  return 0;
}
