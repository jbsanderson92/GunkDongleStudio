/*
 * GunkDongleDPDU.c - Clean-Room 32-Bit ISO 22900-2 (v2.2.0) MVCI D-PDU API Driver
 * Copyright (c) 2026 Sanderson Tech LLC. All Commercial Rights Reserved.
 * Author: John Benjamin Sanderson / Sanderson Tech LLC
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Clean-room C11 ISO 22900-2 v2.2.0 implementation bridging GM Tech2Win directly
 * to 32-bit GunkDongleJ2534.dll (SAE J2534-1 / GM J2534-2 04.04):
 *   - Zero non-OS runtime DLL dependencies (-static i686 Win32 DLL, 29 __stdcall exports)
 *   - Concurrent 6-CLL GMLAN engine: HS-CAN (500k Pins 6/14), SW-CAN (33.3k/83.3k Pin 1
 *     + 12V DLC-0 HV Wakeup), and automatic Virtual MS-CAN fallback (Pins 3/11 0x030B)
 *   - Full software ISO 15765-2 (ISO-TP) SF/FF/FC/CF segmentation & reassembly,
 *     software PASS/BLOCK filters, and UniqueRespIdTable + ExpectedResponse matching
 *   - Dual K-Line (ISO 14230-3 KWP2000, KW82, KW81, KW08, SAE J2190 / ISO 9141-2) with
 *     Saab Pin 7 / Pin 8 routing & FastInitPins auto-switching via gunkdongle.ini,
 *     5-baud measured DATA_RATE readback (e.g. 8192 baud SRS KW82), and Tag-2 gate safety
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "iso22900_2.h"
#include "../j2534/j2534_v0404.h"

/* ==========================================================================
 * Configuration Paths & Limits
 * ========================================================================== */
#define DPDU_DEFAULT_DIR          "C:\\ProgramData\\GunkDongle"
#define DPDU_DEFAULT_J2534_DLL    "C:\\ProgramData\\GunkDongle\\GunkDongleJ2534.dll"
#define DPDU_DEFAULT_INI_PATH     "C:\\ProgramData\\GunkDongle\\gunkdongle.ini"
#define DPDU_DEFAULT_LOG_PATH     "C:\\ProgramData\\GunkDongle\\dpdu_debug.log"

#define DPDU_MOD_HANDLE           1UL
#define DPDU_ITEM_MAGIC           0x44504455UL /* 'DPDU' */

#define DPDU_MAX_CLLS             16
#define DPDU_MAX_FILTERS          64
#define DPDU_MAX_UNIQUE_ENTRIES   128
#define DPDU_MAX_COPS_PER_CLL     32
#define DPDU_COP_HISTORY_LEN      64
#define DPDU_MAX_EARLY_KLINE_RX   16
#define DPDU_ISOTP_SLOTS          16
#define DPDU_ISOTP_MAX_PAYLOAD    4095
#define DPDU_BYTEFIELD_CAP        32
#define DPDU_DYNAMIC_CP_MAX       32

/* ==========================================================================
 * Dynamic J2534 Function Pointer Table
 * ========================================================================== */
typedef long (__stdcall *PFN_PT_Open)(void *, unsigned long *);
typedef long (__stdcall *PFN_PT_Close)(unsigned long);
typedef long (__stdcall *PFN_PT_Connect)(unsigned long, unsigned long, unsigned long, unsigned long, unsigned long *);
typedef long (__stdcall *PFN_PT_Disconnect)(unsigned long);
typedef long (__stdcall *PFN_PT_ReadMsgs)(unsigned long, PASSTHRU_MSG *, unsigned long *, unsigned long);
typedef long (__stdcall *PFN_PT_WriteMsgs)(unsigned long, PASSTHRU_MSG *, unsigned long *, unsigned long);
typedef long (__stdcall *PFN_PT_StartMsgFilter)(unsigned long, unsigned long, PASSTHRU_MSG *, PASSTHRU_MSG *, PASSTHRU_MSG *, unsigned long *);
typedef long (__stdcall *PFN_PT_StopMsgFilter)(unsigned long, unsigned long);
typedef long (__stdcall *PFN_PT_ReadVersion)(unsigned long, char *, char *, char *);
typedef long (__stdcall *PFN_PT_GetLastError)(char *);
typedef long (__stdcall *PFN_PT_Ioctl)(unsigned long, unsigned long, void *, void *);

typedef struct {
  HMODULE               hDll;
  unsigned long         devId;
  BOOL                  devOpen;
  PFN_PT_Open           Open;
  PFN_PT_Close          Close;
  PFN_PT_Connect        Connect;
  PFN_PT_Disconnect     Disconnect;
  PFN_PT_ReadMsgs       ReadMsgs;
  PFN_PT_WriteMsgs      WriteMsgs;
  PFN_PT_StartMsgFilter StartMsgFilter;
  PFN_PT_StopMsgFilter  StopMsgFilter;
  PFN_PT_ReadVersion    ReadVersion;
  PFN_PT_GetLastError   GetLastError;
  PFN_PT_Ioctl          Ioctl;
} J2534Api;

/* ==========================================================================
 * Object ID Tables (BusTypes, Protocols, PinTypes, IoCtls, ComParams)
 * ========================================================================== */
enum DpduBusObjId {
  OBJ_BUS_ISO_11898_2_DWCAN = 0x0201,
  OBJ_BUS_ISO_11898_3_FTCAN = 0x0202,
  OBJ_BUS_SAE_J2411_SWCAN   = 0x0203,
  OBJ_BUS_ISO_14230_1_UART  = 0x0204,
  OBJ_BUS_ISO_9141_2_UART   = 0x0205,
  OBJ_BUS_SAE_J1850_VPW     = 0x0206,
  OBJ_BUS_SAE_J1850_PWM     = 0x0207,
  OBJ_BUS_SAE_J2610_SCI     = 0x0208,
  OBJ_BUS_IEEE_802_3        = 0x0209,
  OBJ_BUS_GM_UART           = 0x020A,
  OBJ_BUS_ISO_11992_1_CAN   = 0x020B,
  OBJ_BUS_SAE_J1708         = 0x020C
};

enum DpduProtoObjId {
  OBJ_PROTO_ISO_15765_3_ON_15765_2 = 0x0301,
  OBJ_PROTO_ISO_15031_5_ON_15765_4 = 0x0302,
  OBJ_PROTO_ISO_11898_RAW          = 0x0303,
  OBJ_PROTO_ISO_14230_3_ON_14230_2 = 0x0304,
  OBJ_PROTO_ISO_15031_5_ON_9141_2  = 0x0305,
  OBJ_PROTO_SAE_J2190_ON_9141_2    = 0x0306,
  OBJ_PROTO_ISO_15031_5_ON_VPW     = 0x0307,
  OBJ_PROTO_SAE_J2190_ON_VPW       = 0x0308,
  OBJ_PROTO_KW81                   = 0x0309,
  OBJ_PROTO_KW82                   = 0x030A,
  OBJ_PROTO_KW08                   = 0x030B,
  OBJ_PROTO_ISO_15031_5_ON_PWM     = 0x030C,
  OBJ_PROTO_SAE_J2190_ON_PWM       = 0x030D,
  OBJ_PROTO_ISO_9141_2_RAW         = 0x030E,
  OBJ_PROTO_ISO_14230_2_RAW        = 0x030F,
  OBJ_PROTO_ISO_14229_5_DOIP       = 0x0310,
  OBJ_PROTO_SAE_J1939_73           = 0x0311,
  OBJ_PROTO_ALDL                   = 0x0312
};

enum DpduPinTypeObjId {
  OBJ_PIN_HI     = 0x0401,
  OBJ_PIN_LOW    = 0x0402,
  OBJ_PIN_K      = 0x0403,
  OBJ_PIN_L      = 0x0404,
  OBJ_PIN_PLUS   = 0x0405,
  OBJ_PIN_SINGLE = 0x0406,
  OBJ_PIN_MINUS  = 0x0407,
  OBJ_PIN_RX     = 0x0408,
  OBJ_PIN_TX     = 0x0409
};

enum DpduIoctlObjId {
  OBJ_IOCTL_READ_VBATT                 = 0x0501,
  OBJ_IOCTL_START_MSG_FILTER           = 0x0502,
  OBJ_IOCTL_CLEAR_MSG_FILTER           = 0x0503,
  OBJ_IOCTL_STOP_MSG_FILTER            = 0x0504,
  OBJ_IOCTL_RESET                      = 0x0505,
  OBJ_IOCTL_CLEAR_TX_QUEUE             = 0x0506,
  OBJ_IOCTL_SUSPEND_TX_QUEUE           = 0x0507,
  OBJ_IOCTL_RESUME_TX_QUEUE            = 0x0508,
  OBJ_IOCTL_CLEAR_RX_QUEUE             = 0x0509,
  OBJ_IOCTL_READ_PROG_VOLTAGE          = 0x050A,
  OBJ_IOCTL_SET_PROG_VOLTAGE           = 0x050B,
  OBJ_IOCTL_GENERIC                    = 0x050C,
  OBJ_IOCTL_SEND_BREAK                 = 0x050D,
  OBJ_IOCTL_SET_EVENT_QUEUE_PROPERTIES = 0x050E
};

typedef struct {
  const char *name;
  UNUM32      id;
} NamedIdEntry;

static const NamedIdEntry kBusTypes[] = {
  /* 9 Core ISO 22900-2 v2.2.0 / Tech2Win BusTypes */
  {"ISO_11898_2_DWCAN", OBJ_BUS_ISO_11898_2_DWCAN},
  {"ISO_11898_3_FTCAN", OBJ_BUS_ISO_11898_3_FTCAN},
  {"SAE_J2411_SWCAN",   OBJ_BUS_SAE_J2411_SWCAN},
  {"ISO_14230_1_UART",  OBJ_BUS_ISO_14230_1_UART},
  {"ISO_9141_2_UART",   OBJ_BUS_ISO_9141_2_UART},
  {"SAE_J1850_VPW",     OBJ_BUS_SAE_J1850_VPW},
  {"SAE_J1850_PWM",     OBJ_BUS_SAE_J1850_PWM},
  {"SAE_J2610_SCI",     OBJ_BUS_SAE_J2610_SCI},
  {"IEEE_802_3",        OBJ_BUS_IEEE_802_3},
  /* Additional aliases */
  {"GM_UART",           OBJ_BUS_GM_UART},
  {"ISO_11992_1_CAN",   OBJ_BUS_ISO_11992_1_CAN},
  {"SAE_J1708_RS485",   OBJ_BUS_SAE_J1708},
  {"SAE_J1708",         OBJ_BUS_SAE_J1708}
};

static const NamedIdEntry kProtocols[] = {
  /* 11 Core GM Tech2Win / ISO 22900-2 Protocols */
  {"ISO_15765_3_on_ISO_15765_2",  OBJ_PROTO_ISO_15765_3_ON_15765_2},
  {"ISO_15031_5_on_ISO_15765_4",  OBJ_PROTO_ISO_15031_5_ON_15765_4},
  {"ISO_11898_RAW",               OBJ_PROTO_ISO_11898_RAW},
  {"ISO_14230_3_on_ISO_14230_2",  OBJ_PROTO_ISO_14230_3_ON_14230_2},
  {"ISO_15031_5_on_ISO_9141_2",   OBJ_PROTO_ISO_15031_5_ON_9141_2},
  {"SAE_J2190_on_ISO_9141_2",     OBJ_PROTO_SAE_J2190_ON_9141_2},
  {"ISO_15031_5_on_SAE_J1850_VPW",OBJ_PROTO_ISO_15031_5_ON_VPW},
  {"SAE_J2190_on_SAE_J1850_VPW",  OBJ_PROTO_SAE_J2190_ON_VPW},
  {"KW81",                        OBJ_PROTO_KW81},
  {"KW82",                        OBJ_PROTO_KW82},
  {"KW08",                        OBJ_PROTO_KW08},
  /* Additional standard & short-form aliases */
  {"ISO_14230_3",                 OBJ_PROTO_ISO_14230_3_ON_14230_2},
  {"ISO_9141_2",                  OBJ_PROTO_ISO_15031_5_ON_9141_2},
  {"KW81_on_ISO_9141_2",          OBJ_PROTO_KW81},
  {"KW82_on_ISO_9141_2",          OBJ_PROTO_KW82},
  {"KW08_on_ISO_9141_2",          OBJ_PROTO_KW08},
  {"GM_KW81",                     OBJ_PROTO_KW81},
  {"GM_KW82",                     OBJ_PROTO_KW82},
  {"GM_KW08",                     OBJ_PROTO_KW08},
  {"ISO_15031_5_on_SAE_J1850_PWM",OBJ_PROTO_ISO_15031_5_ON_PWM},
  {"SAE_J2190_on_SAE_J1850_PWM",  OBJ_PROTO_SAE_J2190_ON_PWM},
  {"ISO_9141_2_RAW",              OBJ_PROTO_ISO_9141_2_RAW},
  {"ISO_14230_2_RAW",             OBJ_PROTO_ISO_14230_2_RAW},
  {"ISO_14229_5_on_ISO_13400_2",  OBJ_PROTO_ISO_14229_5_DOIP},
  {"SAE_J1939_73_on_SAE_J1939_21",OBJ_PROTO_SAE_J1939_73},
  {"ALDL",                        OBJ_PROTO_ALDL},
  {"GM_UART_8192",                OBJ_PROTO_ALDL}
};

static const NamedIdEntry kPinTypes[] = {
  {"HI",     OBJ_PIN_HI},
  {"LOW",    OBJ_PIN_LOW},
  {"K",      OBJ_PIN_K},
  {"L",      OBJ_PIN_L},
  {"PLUS",   OBJ_PIN_PLUS},
  {"SINGLE", OBJ_PIN_SINGLE},
  {"MINUS",  OBJ_PIN_MINUS},
  {"RX",     OBJ_PIN_RX},
  {"TX",     OBJ_PIN_TX}
};

static const NamedIdEntry kIoCtls[] = {
  {"PDU_IOCTL_READ_VBATT",                 OBJ_IOCTL_READ_VBATT},
  {"PDU_IOCTL_START_MSG_FILTER",           OBJ_IOCTL_START_MSG_FILTER},
  {"PDU_IOCTL_CLEAR_MSG_FILTER",           OBJ_IOCTL_CLEAR_MSG_FILTER},
  {"PDU_IOCTL_STOP_MSG_FILTER",            OBJ_IOCTL_STOP_MSG_FILTER},
  {"PDU_IOCTL_RESET",                      OBJ_IOCTL_RESET},
  {"PDU_IOCTL_CLEAR_TX_QUEUE",             OBJ_IOCTL_CLEAR_TX_QUEUE},
  {"PDU_IOCTL_SUSPEND_TX_QUEUE",           OBJ_IOCTL_SUSPEND_TX_QUEUE},
  {"PDU_IOCTL_RESUME_TX_QUEUE",            OBJ_IOCTL_RESUME_TX_QUEUE},
  {"PDU_IOCTL_CLEAR_RX_QUEUE",             OBJ_IOCTL_CLEAR_RX_QUEUE},
  {"PDU_IOCTL_READ_PROG_VOLTAGE",          OBJ_IOCTL_READ_PROG_VOLTAGE},
  {"PDU_IOCTL_SET_PROG_VOLTAGE",           OBJ_IOCTL_SET_PROG_VOLTAGE},
  {"PDU_IOCTL_GENERIC",                    OBJ_IOCTL_GENERIC},
  {"PDU_IOCTL_SEND_BREAK",                 OBJ_IOCTL_SEND_BREAK},
  {"PDU_IOCTL_SET_EVENT_QUEUE_PROPERTIES", OBJ_IOCTL_SET_EVENT_QUEUE_PROPERTIES}
};

/* ComParam Enumeration Indices (1-based IDs: CP_ID = idx + 1) */
enum DpduCpIndex {
  CP_IDX_Baudrate = 0,
  CP_IDX_BitSamplePoint,
  CP_IDX_SyncJumpWidth,
  CP_IDX_SamplesPerBit,
  CP_IDX_ListenOnly,
  CP_IDX_TerminationType,
  CP_IDX_CanHighSpeedMode,
  CP_IDX_SwCan_HighVoltage,
  CP_IDX_SwCan_OverrideHighVoltage,
  CP_IDX_CanFillerByte,
  CP_IDX_CanFillerByteHandling,
  CP_IDX_CanPhysReqFormat,
  CP_IDX_CanPhysReqId,
  CP_IDX_CanPhysReqExtAddr,
  CP_IDX_CanFuncReqFormat,
  CP_IDX_CanFuncReqId,
  CP_IDX_CanFuncReqExtAddr,
  CP_IDX_CanRespUSDTFormat,
  CP_IDX_CanRespUSDTId,
  CP_IDX_CanRespUSDTExtAddr,
  CP_IDX_CanRespUUDTFormat,
  CP_IDX_CanRespUUDTId,
  CP_IDX_CanRespUUDTExtAddr,
  CP_IDX_CanDataSizeOffset,
  CP_IDX_CanFirstConsecutiveFrameValue,
  CP_IDX_CanMaxNumWaitFrames,
  CP_IDX_CanSeparationTime,
  CP_IDX_CanTransmissionTime,
  CP_IDX_AddressingMode,
  CP_IDX_RequestAddrMode,
  CP_IDX_BlockSize,
  CP_IDX_BlockSizeOverride,
  CP_IDX_StMin,
  CP_IDX_StMinOverride,
  CP_IDX_SendRemoteFrame,
  CP_IDX_As,
  CP_IDX_Bs,
  CP_IDX_Cs,
  CP_IDX_Ar,
  CP_IDX_Br,
  CP_IDX_Cr,
  CP_IDX_P1Min,
  CP_IDX_P1Max,
  CP_IDX_P2Min,
  CP_IDX_P2Max,
  CP_IDX_P2Max_Ecu,
  CP_IDX_P2Star,
  CP_IDX_P2Star_Ecu,
  CP_IDX_P3Min,
  CP_IDX_P3Max,
  CP_IDX_P3Func,
  CP_IDX_P3Phys,
  CP_IDX_P4Min,
  CP_IDX_P4Max,
  CP_IDX_W0,
  CP_IDX_W1,
  CP_IDX_W2,
  CP_IDX_W3,
  CP_IDX_W4,
  CP_IDX_W4Min,
  CP_IDX_W4Max,
  CP_IDX_W5,
  CP_IDX_TIdle,
  CP_IDX_TInil,
  CP_IDX_TWup,
  CP_IDX_T1Max,
  CP_IDX_T2Max,
  CP_IDX_T3Max,
  CP_IDX_T4Max,
  CP_IDX_T5Max,
  CP_IDX_InitializationSettings,
  CP_IDX_5BaudAddressPhys,
  CP_IDX_5BaudAddressFunc,
  CP_IDX_5BaudMode,
  CP_IDX_K_L_LineInit,
  CP_IDX_UARTConfig,
  CP_IDX_HeaderFormat,
  CP_IDX_HeaderFormatKW,
  CP_IDX_HeaderFormatJ1850,
  CP_IDX_ChecksumByte,
  CP_IDX_KeyByteHandling,
  CP_IDX_SourceAddress,
  CP_IDX_TargetAddress,
  CP_IDX_TargetAddressPhys,
  CP_IDX_TargetAddressFunc,
  CP_IDX_EcuRespSourceAddress,
  CP_IDX_Loopback,
  CP_IDX_TransmitIndEnable,
  CP_IDX_StartMsgIndEnable,
  CP_IDX_ReceiveIndEnable,
  CP_IDX_RepeatReqCountApp,
  CP_IDX_RepeatReqCountTrans,
  CP_IDX_SuspendQueueOnError,
  CP_IDX_RC21Handling,
  CP_IDX_RC21CompletionTimeout,
  CP_IDX_RC21RequestTime,
  CP_IDX_RC23Handling,
  CP_IDX_RC23CompletionTimeout,
  CP_IDX_RC23RequestTime,
  CP_IDX_RC78Handling,
  CP_IDX_RC78CompletionTimeout,
  CP_IDX_TesterPresentHandling,
  CP_IDX_TesterPresentAddrMode,
  CP_IDX_TesterPresentReqRsp,
  CP_IDX_TesterPresentSendType,
  CP_IDX_TesterPresentTime,
  CP_IDX_TesterPresentMessage,
  CP_IDX_TesterPresentExpPosResp,
  CP_IDX_TesterPresentExpNegResp,
  CP_IDX_ModifyTiming,
  CP_IDX_SessionTimingOverride,
  CP_IDX_EnablePerformanceTest,
  CP_IDX_MaximumNumberOfMessages,
  CP_IDX_FuncRespFormatPriorityTable,
  CP_IDX_DataTransferSingleByte,
  CP_IDX_ChangeSpeedCtrl,
  CP_IDX_ChangeSpeedMessage,
  CP_IDX_ChangeSpeedRate,
  CP_IDX_ChangeSpeedResCtrl,
  CP_IDX_ChangeSpeedTxDelay,
  CP_IDX_Wakeupbauds,
  CP_IDX_BreakLength,
  CP_IDX_BaudrateEffective,
  CP_IDX_CyclicRespTimeout,
  CP_IDX_IFRHandling,
  CP_IDX_InFrameResponse,
  CP_IDX_J1850SubAddr,
  CP_IDX_NetworkNodeAddress,
  CP_IDX_PreferredDLCPin,
  CP_IDX_RecoveryTime,
  CP_IDX_SyncJumpWidthOverride,
  CP_IDX_TimingSet,
  CP_IDX_UseExtendedTiming,
  CP_IDX_WaitForEndOfMsg,
  CP_STATIC_COUNT
};

#define CP_TOTAL_CAP (CP_STATIC_COUNT + DPDU_DYNAMIC_CP_MAX)

typedef struct {
  const char *name;
  T_PDU_PT    data_type;
  T_PDU_PC    param_class;
  UNUM32      def_u32;
} CpMeta;

static const CpMeta kStaticComParams[CP_STATIC_COUNT] = {
  {"CP_Baudrate",                      PDU_PT_UNUM32,      PDU_PC_BUSTYPE,        500000UL},
  {"CP_BitSamplePoint",                PDU_PT_UNUM32,      PDU_PC_BUSTYPE,        80UL},
  {"CP_SyncJumpWidth",                 PDU_PT_UNUM32,      PDU_PC_BUSTYPE,        15UL},
  {"CP_SamplesPerBit",                 PDU_PT_UNUM32,      PDU_PC_BUSTYPE,        0UL},
  {"CP_ListenOnly",                    PDU_PT_UNUM32,      PDU_PC_BUSTYPE,        0UL},
  {"CP_TerminationType",               PDU_PT_UNUM32,      PDU_PC_BUSTYPE,        0UL},
  {"CP_CanHighSpeedMode",              PDU_PT_UNUM32,      PDU_PC_BUSTYPE,        0UL},
  {"CP_SwCan_HighVoltage",             PDU_PT_UNUM32,      PDU_PC_BUSTYPE,        0UL},
  {"CP_SwCan_OverrideHighVoltage",     PDU_PT_UNUM32,      PDU_PC_BUSTYPE,        0UL},
  {"CP_CanFillerByte",                 PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_CanFillerByteHandling",         PDU_PT_UNUM32,      PDU_PC_COM,            1UL},
  {"CP_CanPhysReqFormat",              PDU_PT_UNUM32,      PDU_PC_UNIQUE_ID,      0x05UL},
  {"CP_CanPhysReqId",                  PDU_PT_UNUM32,      PDU_PC_UNIQUE_ID,      0x7E0UL},
  {"CP_CanPhysReqExtAddr",             PDU_PT_UNUM32,      PDU_PC_UNIQUE_ID,      0UL},
  {"CP_CanFuncReqFormat",              PDU_PT_UNUM32,      PDU_PC_COM,            0x05UL},
  {"CP_CanFuncReqId",                  PDU_PT_UNUM32,      PDU_PC_COM,            0x7DFUL},
  {"CP_CanFuncReqExtAddr",             PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_CanRespUSDTFormat",             PDU_PT_UNUM32,      PDU_PC_UNIQUE_ID,      0x05UL},
  {"CP_CanRespUSDTId",                 PDU_PT_UNUM32,      PDU_PC_UNIQUE_ID,      0x7E8UL},
  {"CP_CanRespUSDTExtAddr",            PDU_PT_UNUM32,      PDU_PC_UNIQUE_ID,      0UL},
  {"CP_CanRespUUDTFormat",             PDU_PT_UNUM32,      PDU_PC_UNIQUE_ID,      0x00UL},
  {"CP_CanRespUUDTId",                 PDU_PT_UNUM32,      PDU_PC_UNIQUE_ID,      0xFFFFFFFFUL},
  {"CP_CanRespUUDTExtAddr",            PDU_PT_UNUM32,      PDU_PC_UNIQUE_ID,      0UL},
  {"CP_CanDataSizeOffset",             PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_CanFirstConsecutiveFrameValue", PDU_PT_UNUM32,      PDU_PC_COM,            1UL},
  {"CP_CanMaxNumWaitFrames",           PDU_PT_UNUM32,      PDU_PC_COM,            16UL},
  {"CP_CanSeparationTime",             PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_CanTransmissionTime",           PDU_PT_UNUM32,      PDU_PC_TIMING,         100000UL},
  {"CP_AddressingMode",                PDU_PT_UNUM32,      PDU_PC_COM,            1UL},
  {"CP_RequestAddrMode",               PDU_PT_UNUM32,      PDU_PC_COM,            1UL},
  {"CP_BlockSize",                     PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_BlockSizeOverride",             PDU_PT_UNUM32,      PDU_PC_COM,            0xFFFFFFFFUL},
  {"CP_StMin",                         PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_StMinOverride",                 PDU_PT_UNUM32,      PDU_PC_COM,            0xFFFFFFFFUL},
  {"CP_SendRemoteFrame",               PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_As",                            PDU_PT_UNUM32,      PDU_PC_TIMING,         1000000UL},
  {"CP_Bs",                            PDU_PT_UNUM32,      PDU_PC_TIMING,         1000000UL},
  {"CP_Cs",                            PDU_PT_UNUM32,      PDU_PC_TIMING,         0UL},
  {"CP_Ar",                            PDU_PT_UNUM32,      PDU_PC_TIMING,         1000000UL},
  {"CP_Br",                            PDU_PT_UNUM32,      PDU_PC_TIMING,         0UL},
  {"CP_Cr",                            PDU_PT_UNUM32,      PDU_PC_TIMING,         1000000UL},
  {"CP_P1Min",                         PDU_PT_UNUM32,      PDU_PC_TIMING,         0UL},
  {"CP_P1Max",                         PDU_PT_UNUM32,      PDU_PC_TIMING,         20000UL},
  {"CP_P2Min",                         PDU_PT_UNUM32,      PDU_PC_TIMING,         25000UL},
  {"CP_P2Max",                         PDU_PT_UNUM32,      PDU_PC_TIMING,         50000UL},
  {"CP_P2Max_Ecu",                     PDU_PT_UNUM32,      PDU_PC_TIMING,         50000UL},
  {"CP_P2Star",                        PDU_PT_UNUM32,      PDU_PC_TIMING,         5000000UL},
  {"CP_P2Star_Ecu",                    PDU_PT_UNUM32,      PDU_PC_TIMING,         5000000UL},
  {"CP_P3Min",                         PDU_PT_UNUM32,      PDU_PC_TIMING,         55000UL},
  {"CP_P3Max",                         PDU_PT_UNUM32,      PDU_PC_TIMING,         5000000UL},
  {"CP_P3Func",                        PDU_PT_UNUM32,      PDU_PC_TIMING,         55000UL},
  {"CP_P3Phys",                        PDU_PT_UNUM32,      PDU_PC_TIMING,         55000UL},
  {"CP_P4Min",                         PDU_PT_UNUM32,      PDU_PC_TIMING,         5000UL},
  {"CP_P4Max",                         PDU_PT_UNUM32,      PDU_PC_TIMING,         20000UL},
  {"CP_W0",                            PDU_PT_UNUM32,      PDU_PC_INIT,           2000UL},
  {"CP_W1",                            PDU_PT_UNUM32,      PDU_PC_INIT,           300000UL},
  {"CP_W2",                            PDU_PT_UNUM32,      PDU_PC_INIT,           20000UL},
  {"CP_W3",                            PDU_PT_UNUM32,      PDU_PC_INIT,           20000UL},
  {"CP_W4",                            PDU_PT_UNUM32,      PDU_PC_INIT,           50000UL},
  {"CP_W4Min",                         PDU_PT_UNUM32,      PDU_PC_INIT,           25000UL},
  {"CP_W4Max",                         PDU_PT_UNUM32,      PDU_PC_INIT,           50000UL},
  {"CP_W5",                            PDU_PT_UNUM32,      PDU_PC_INIT,           300000UL},
  {"CP_TIdle",                         PDU_PT_UNUM32,      PDU_PC_INIT,           1000UL},
  {"CP_TInil",                         PDU_PT_UNUM32,      PDU_PC_INIT,           25000UL},
  {"CP_TWup",                          PDU_PT_UNUM32,      PDU_PC_INIT,           50000UL},
  {"CP_T1Max",                         PDU_PT_UNUM32,      PDU_PC_TIMING,         20000UL},
  {"CP_T2Max",                         PDU_PT_UNUM32,      PDU_PC_TIMING,         100000UL},
  {"CP_T3Max",                         PDU_PT_UNUM32,      PDU_PC_TIMING,         50000UL},
  {"CP_T4Max",                         PDU_PT_UNUM32,      PDU_PC_TIMING,         20000UL},
  {"CP_T5Max",                         PDU_PT_UNUM32,      PDU_PC_TIMING,         100000UL},
  {"CP_InitializationSettings",        PDU_PT_UNUM32,      PDU_PC_INIT,           2UL},
  {"CP_5BaudAddressPhys",              PDU_PT_UNUM32,      PDU_PC_INIT,           0x33UL},
  {"CP_5BaudAddressFunc",              PDU_PT_UNUM32,      PDU_PC_INIT,           0x33UL},
  {"CP_5BaudMode",                     PDU_PT_UNUM32,      PDU_PC_INIT,           0UL},
  {"CP_K_L_LineInit",                  PDU_PT_UNUM32,      PDU_PC_BUSTYPE,        0UL},
  {"CP_UARTConfig",                    PDU_PT_UNUM32,      PDU_PC_BUSTYPE,        0UL},
  {"CP_HeaderFormat",                  PDU_PT_UNUM32,      PDU_PC_COM,            4UL},
  {"CP_HeaderFormatKW",                PDU_PT_UNUM32,      PDU_PC_COM,            4UL},
  {"CP_HeaderFormatJ1850",             PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_ChecksumByte",                  PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_KeyByteHandling",               PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_SourceAddress",                 PDU_PT_UNUM32,      PDU_PC_COM,            0xF1UL},
  {"CP_TargetAddress",                 PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_TargetAddressPhys",             PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_TargetAddressFunc",             PDU_PT_UNUM32,      PDU_PC_COM,            0x33UL},
  {"CP_EcuRespSourceAddress",          PDU_PT_UNUM32,      PDU_PC_UNIQUE_ID,      0UL},
  {"CP_Loopback",                      PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_TransmitIndEnable",             PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_StartMsgIndEnable",             PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_ReceiveIndEnable",              PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_RepeatReqCountApp",             PDU_PT_UNUM32,      PDU_PC_ERRHDL,         0UL},
  {"CP_RepeatReqCountTrans",           PDU_PT_UNUM32,      PDU_PC_ERRHDL,         0UL},
  {"CP_SuspendQueueOnError",           PDU_PT_UNUM32,      PDU_PC_ERRHDL,         0UL},
  {"CP_RC21Handling",                  PDU_PT_UNUM32,      PDU_PC_ERRHDL,         0UL},
  {"CP_RC21CompletionTimeout",         PDU_PT_UNUM32,      PDU_PC_TIMING,         0UL},
  {"CP_RC21RequestTime",               PDU_PT_UNUM32,      PDU_PC_TIMING,         0UL},
  {"CP_RC23Handling",                  PDU_PT_UNUM32,      PDU_PC_ERRHDL,         0UL},
  {"CP_RC23CompletionTimeout",         PDU_PT_UNUM32,      PDU_PC_TIMING,         0UL},
  {"CP_RC23RequestTime",               PDU_PT_UNUM32,      PDU_PC_TIMING,         0UL},
  {"CP_RC78Handling",                  PDU_PT_UNUM32,      PDU_PC_ERRHDL,         0UL},
  {"CP_RC78CompletionTimeout",         PDU_PT_UNUM32,      PDU_PC_TIMING,         30000000UL},
  {"CP_TesterPresentHandling",         PDU_PT_UNUM32,      PDU_PC_TESTER_PRESENT, 0UL},
  {"CP_TesterPresentAddrMode",         PDU_PT_UNUM32,      PDU_PC_TESTER_PRESENT, 0UL},
  {"CP_TesterPresentReqRsp",           PDU_PT_UNUM32,      PDU_PC_TESTER_PRESENT, 0UL},
  {"CP_TesterPresentSendType",         PDU_PT_UNUM32,      PDU_PC_TESTER_PRESENT, 0UL},
  {"CP_TesterPresentTime",             PDU_PT_UNUM32,      PDU_PC_TESTER_PRESENT, 2000000UL},
  {"CP_TesterPresentMessage",          PDU_PT_BYTEFIELD,   PDU_PC_TESTER_PRESENT, 0UL},
  {"CP_TesterPresentExpPosResp",       PDU_PT_BYTEFIELD,   PDU_PC_TESTER_PRESENT, 0UL},
  {"CP_TesterPresentExpNegResp",       PDU_PT_BYTEFIELD,   PDU_PC_TESTER_PRESENT, 0UL},
  {"CP_ModifyTiming",                  PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_SessionTimingOverride",         PDU_PT_STRUCTFIELD, PDU_PC_TIMING,         0UL},
  {"CP_EnablePerformanceTest",         PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_MaximumNumberOfMessages",       PDU_PT_UNUM32,      PDU_PC_COM,            1UL},
  {"CP_FuncRespFormatPriorityTable",   PDU_PT_BYTEFIELD,   PDU_PC_COM,            0UL},
  {"CP_DataTransferSingleByte",        PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_ChangeSpeedCtrl",               PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_ChangeSpeedMessage",            PDU_PT_BYTEFIELD,   PDU_PC_COM,            0UL},
  {"CP_ChangeSpeedRate",               PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_ChangeSpeedResCtrl",            PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_ChangeSpeedTxDelay",            PDU_PT_UNUM32,      PDU_PC_TIMING,         0UL},
  {"CP_Wakeupbauds",                   PDU_PT_UNUM32,      PDU_PC_INIT,           0UL},
  {"CP_BreakLength",                   PDU_PT_UNUM32,      PDU_PC_INIT,           0UL},
  {"CP_BaudrateEffective",             PDU_PT_UNUM32,      PDU_PC_BUSTYPE,        0UL},
  {"CP_CyclicRespTimeout",             PDU_PT_UNUM32,      PDU_PC_TIMING,         0UL},
  {"CP_IFRHandling",                   PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_InFrameResponse",               PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_J1850SubAddr",                  PDU_PT_UNUM32,      PDU_PC_COM,            0UL},
  {"CP_NetworkNodeAddress",            PDU_PT_UNUM32,      PDU_PC_BUSTYPE,        0UL},
  {"CP_PreferredDLCPin",               PDU_PT_UNUM32,      PDU_PC_BUSTYPE,        0UL},
  {"CP_RecoveryTime",                  PDU_PT_UNUM32,      PDU_PC_TIMING,         0UL},
  {"CP_SyncJumpWidthOverride",         PDU_PT_UNUM32,      PDU_PC_BUSTYPE,        0UL},
  {"CP_TimingSet",                     PDU_PT_UNUM32,      PDU_PC_TIMING,         0UL},
  {"CP_UseExtendedTiming",             PDU_PT_UNUM32,      PDU_PC_TIMING,         0UL},
  {"CP_WaitForEndOfMsg",               PDU_PT_UNUM32,      PDU_PC_COM,            0UL}
};

/* ==========================================================================
 * Internal Runtime Structures
 * ========================================================================== */
typedef struct {
  uint32_t magic;
  uint32_t item_type;
  uint32_t total_size;
  uint32_t reserved;
} DpduAllocHdr;

typedef struct {
  UNUM32  u32;
  uint8_t bytes[DPDU_BYTEFIELD_CAP];
  uint8_t len;
} CpValue;

typedef struct {
  CpValue vals[CP_TOTAL_CAP];
} CpBank;

typedef enum {
  DPDU_PHYS_HSCAN = 0,
  DPDU_PHYS_SWCAN = 1,
  DPDU_PHYS_MSCAN = 2,
  DPDU_PHYS_KLINE = 3,
  DPDU_PHYS_VIRTUAL_OTHER = 4
} DpduPhysBusKind;

typedef struct {
  BOOL          open;
  BOOL          is_virtual;
  unsigned long channel_id;
  unsigned long filter_id;
  unsigned long j2534_proto;
  uint32_t      baudrate;
  uint32_t      j1962_pins;
  int           ref_count;
} SharedBusChannel;

typedef struct {
  BOOL    active;
  UNUM32  filter_number;
  UNUM32  filter_type; /* PDU_FLT_PASS (1) or PDU_FLT_BLOCK (2) */
  UNUM32  compare_size;
  uint8_t mask[12];
  uint8_t pattern[12];
} SoftFilterSlot;

typedef struct {
  UNUM32 unique_resp_id;
  UNUM32 phys_req_format;
  UNUM32 phys_req_id;
  UNUM32 phys_req_ext_addr;
  UNUM32 resp_usdt_format;
  UNUM32 resp_usdt_id;
  UNUM32 resp_usdt_ext_addr;
  UNUM32 resp_uudt_format;
  UNUM32 resp_uudt_id;
  UNUM32 resp_uudt_ext_addr;
} CanUniqueEntry;

typedef struct {
  UNUM32   response_type;
  UNUM32   acceptance_id;
  UNUM32   mask_pat_len;
  uint8_t *mask;
  uint8_t *pattern;
  UNUM32   num_unique_ids;
  UNUM32  *unique_ids;
} CopExpResp;

typedef struct {
  BOOL         in_use;
  BOOL         needs_worker_tx;
  BOOL         cancel_requested;
  BOOL         is_tag2;
  BOOL         emitted_result;
  UNUM32       hCop;
  T_PDU_COPT   cop_type;
  T_PDU_STATUS status;
  UNUM32       status_ts;
  void        *pCoPTag;
  CpBank       eff_params;
  UNUM32       timeout_ms;
  SNUM32       num_send_cycles;
  SNUM32       num_recv_cycles;
  SNUM32       got_recv_count;
  uint32_t     tx_flags;
  double       rx_deadline_ms;
  UNUM32       tx_len;
  uint8_t     *tx_data;
  UNUM32       num_exp_resp;
  CopExpResp  *exp_resp;
} DpduCop;

typedef struct {
  UNUM32       hCop;
  T_PDU_STATUS status;
  UNUM32       timestamp;
} CopHistoryEntry;

typedef struct DpduEvtNode {
  PDU_EVENT_ITEM     *item;
  struct DpduEvtNode *next;
} DpduEvtNode;

typedef struct {
  BOOL     active;
  uint32_t resp_can_id;
  uint32_t req_can_id;
  uint32_t req_format;
  uint32_t req_ext_addr;
  UNUM32   unique_resp_id;
  BOOL     ext_addr_used;
  uint8_t  ext_addr;
  BOOL     is_29bit;
  uint32_t total_len;
  uint32_t got_len;
  uint8_t  next_sn;
  uint32_t start_ts;
  double   last_rx_ms;
  uint8_t  buf[DPDU_ISOTP_MAX_PAYLOAD];
} IsoTpRxSlot;

typedef struct {
  uint16_t len;
  uint32_t timestamp_us;
  uint8_t  data[300];
} KlineBufferedFrame;

typedef struct {
  CRITICAL_SECTION cs;
  CRITICAL_SECTION cb_cs;
  BOOL             cs_inited;
  BOOL             alive;
  BOOL             destroying;
  uint16_t         generation;
  UNUM32           hCll;
  void            *pCllTag;
  FPT_PDU_CALLBACK callback;

  DpduPhysBusKind  bus_kind;
  UNUM32           bus_type_id;
  UNUM32           protocol_id;
  BOOL             is_raw_can;
  BOOL             is_isotp_can;
  BOOL             is_kline;
  BOOL             is_kw81_82;
  uint8_t          req_pin_mask; /* bit0=pin7, bit1=pin8 */
  uint32_t         kline_base_pins;
  uint32_t         kline_active_pins;

  T_PDU_STATUS     cll_status;
  BOOL             bus_attached;
  BOOL             resource_locked;

  CpBank           working;
  CpBank           active;

  SoftFilterSlot   filters[DPDU_MAX_FILTERS];
  UNUM32           num_unique;
  CanUniqueEntry   unique_table[DPDU_MAX_UNIQUE_ENTRIES];
  IsoTpRxSlot      isotp_rx[DPDU_ISOTP_SLOTS];

  uint8_t            early_kline_count;
  KlineBufferedFrame early_kline_rx[DPDU_MAX_EARLY_KLINE_RX];

  DpduCop          cops[DPDU_MAX_COPS_PER_CLL];
  uint32_t         hist_wr;
  CopHistoryEntry  cop_hist[DPDU_COP_HISTORY_LEN];

  DpduEvtNode     *evt_head;
  DpduEvtNode     *evt_tail;

  T_PDU_ERR_EVT    last_err_code;
  UNUM32           last_err_hcop;
  UNUM32           last_err_ts;
  UNUM32           last_err_extra;
} DpduCll;

typedef struct {
  uint8_t addr;
  int     pin;
} FastInitPinRule;

typedef struct {
  int             pin7;
  int             pin8;
  int             pin7and8;
  int             num_fast_rules;
  FastInitPinRule fast_rules[32];
  BOOL            log_enabled;
} DpduIniConfig;

/* ==========================================================================
 * Global State
 * ========================================================================== */
static HMODULE          g_hSelfModule    = NULL;
static CRITICAL_SECTION g_api_cs;
static CRITICAL_SECTION g_j2534_cs;
static CRITICAL_SECTION g_log_cs;
static BOOL             g_locks_inited   = FALSE;

static BOOL             g_constructed    = FALSE;
static BOOL             g_mod_connected  = FALSE;
static void            *g_api_tag        = NULL;
static char             g_opt_j2534_dll[MAX_PATH] = {0};

static LARGE_INTEGER    g_qpc_freq       = {{0}};
static LARGE_INTEGER    g_qpc_t0         = {{0}};

static J2534Api         g_pt             = {0};
static DpduIniConfig    g_ini            = {7, 8, 7, 0, {{0, 0}}, FALSE};
static SharedBusChannel g_shared_buses[4]= {{0}}; /* HSCAN, SWCAN, MSCAN, KLINE */
static DpduCll          g_clls[DPDU_MAX_CLLS];
static LONG             g_next_hcop      = 100;

static int              g_dyn_cp_count   = 0;
static char             g_dyn_cp_names[DPDU_DYNAMIC_CP_MAX][64];

static T_PDU_ERR_EVT    g_mod_last_err   = PDU_ERR_EVT_NOERROR;
static UNUM32           g_mod_last_hcop  = PDU_HANDLE_UNDEF;
static UNUM32           g_mod_last_ts    = 0;
static UNUM32           g_mod_last_extra = 0;

static HANDLE           g_pump_thread    = NULL;
static HANDLE           g_pump_wake_evt  = NULL;
static volatile LONG    g_pump_stop      = 0;

static CHAR8            s_vendor_mod_name[] = "Gunk_Dongle";
static CHAR8            s_vendor_add_info[] = "Connection=USB";

/* ==========================================================================
 * Timing, Logging, and Allocation Helpers
 * ========================================================================== */
static double dpdu_now_ms(void) {
  LARGE_INTEGER now;
  if (g_qpc_freq.QuadPart == 0) {
    QueryPerformanceFrequency(&g_qpc_freq);
    QueryPerformanceCounter(&g_qpc_t0);
  }
  QueryPerformanceCounter(&now);
  return (double)(now.QuadPart - g_qpc_t0.QuadPart) * 1000.0 / (double)g_qpc_freq.QuadPart;
}

static UNUM32 dpdu_now_us(void) {
  double us = dpdu_now_ms() * 1000.0;
  if (us < 0.0) return 0UL;
  return (UNUM32)((uint64_t)us & 0xFFFFFFFFULL);
}

static void dpdu_log(const char *fmt, ...) {
  FILE *fp;
  SYSTEMTIME st;
  va_list ap;
  if (!g_ini.log_enabled || !g_locks_inited) return;
  EnterCriticalSection(&g_log_cs);
  fp = fopen(DPDU_DEFAULT_LOG_PATH, "ab");
  if (fp) {
    GetLocalTime(&st);
    fprintf(fp, "[%02u:%02u:%02u.%03u] ",
            (unsigned)st.wHour, (unsigned)st.wMinute,
            (unsigned)st.wSecond, (unsigned)st.wMilliseconds);
    va_start(ap, fmt);
    vfprintf(fp, fmt, ap);
    va_end(ap);
    fputs("\r\n", fp);
    fclose(fp);
  }
  LeaveCriticalSection(&g_log_cs);
}

static void *dpdu_alloc_item(T_PDU_IT item_type, size_t payload_bytes) {
  size_t total = sizeof(DpduAllocHdr) + payload_bytes;
  DpduAllocHdr *hdr = (DpduAllocHdr *)calloc(1U, total);
  if (!hdr) return NULL;
  hdr->magic      = DPDU_ITEM_MAGIC;
  hdr->item_type  = item_type;
  hdr->total_size = (uint32_t)total;
  return (void *)(hdr + 1);
}

static BOOL dpdu_free_item(void *pItem) {
  DpduAllocHdr *hdr;
  if (!pItem) return FALSE;
  hdr = ((DpduAllocHdr *)pItem) - 1;
  if (hdr->magic != DPDU_ITEM_MAGIC) return FALSE;
  hdr->magic = 0;
  free(hdr);
  return TRUE;
}

static UNUM32 next_valid_hcop(void) {
  for (;;) {
    UNUM32 v = (UNUM32)InterlockedIncrement(&g_next_hcop);
    if (v != 0UL && v != PDU_HANDLE_UNDEF && v != PDU_ID_UNDEF) {
      return v;
    }
  }
}

static uint32_t parse_be_flags(const PDU_FLAG_DATA *f) {
  uint32_t v = 0;
  UNUM32 i;
  if (!f || !f->pFlagData || f->NumFlagBytes == 0UL) return 0UL;
  for (i = 0; i < f->NumFlagBytes && i < 4UL; ++i) {
    v = (v << 8) | (uint32_t)f->pFlagData[i];
  }
  return v;
}

static void write_be32(uint8_t out[4], uint32_t v) {
  out[0] = (uint8_t)((v >> 24) & 0xFFU);
  out[1] = (uint8_t)((v >> 16) & 0xFFU);
  out[2] = (uint8_t)((v >> 8) & 0xFFU);
  out[3] = (uint8_t)(v & 0xFFU);
}

/* ==========================================================================
 * INI Configuration Loader (C:\ProgramData\GunkDongle\gunkdongle.ini)
 * ========================================================================== */
static int sanitize_pin_cfg(int v, int def_val) {
  return (v == 7 || v == 8 || v == 78) ? v : def_val;
}

static void parse_fast_init_rules(const char *str, DpduIniConfig *cfg) {
  const char *p = str;
  cfg->num_fast_rules = 0;
  if (!p) return;
  while (*p != '\0' && cfg->num_fast_rules < 32) {
    unsigned addr = 0;
    int pin = 0;
    int n = 0;
    while (*p == ' ' || *p == '\t' || *p == ',') ++p;
    if (*p == '\0') break;
    if (sscanf(p, "%x:%d%n", &addr, &pin, &n) == 2 && n > 0) {
      if (addr < 0x100U && (pin == 7 || pin == 8 || pin == 78)) {
        cfg->fast_rules[cfg->num_fast_rules].addr = (uint8_t)addr;
        cfg->fast_rules[cfg->num_fast_rules].pin  = pin;
        cfg->num_fast_rules++;
      }
      p += n;
    } else {
      while (*p != '\0' && *p != ' ' && *p != '\t' && *p != ',') ++p;
    }
  }
}

static void reload_gunkdongle_ini(void) {
  DpduIniConfig cfg;
  char fbuf[512] = {0};
  cfg.pin7        = 7;
  cfg.pin8        = 8;
  cfg.pin7and8    = 7;
  cfg.log_enabled = FALSE;
  parse_fast_init_rules("24:8 28:8 70:8", &cfg);

  if (GetFileAttributesA(DPDU_DEFAULT_INI_PATH) != INVALID_FILE_ATTRIBUTES) {
    cfg.pin7        = sanitize_pin_cfg((int)GetPrivateProfileIntA("kline", "Pin7", 7, DPDU_DEFAULT_INI_PATH), 7);
    cfg.pin8        = sanitize_pin_cfg((int)GetPrivateProfileIntA("kline", "Pin8", 8, DPDU_DEFAULT_INI_PATH), 8);
    cfg.pin7and8    = sanitize_pin_cfg((int)GetPrivateProfileIntA("kline", "Pin7and8", 7, DPDU_DEFAULT_INI_PATH), 7);
    cfg.log_enabled = GetPrivateProfileIntA("settings", "Log", 0, DPDU_DEFAULT_INI_PATH) != 0;
    GetPrivateProfileStringA("kline", "FastInitPins", "24:8 28:8 70:8",
                             fbuf, sizeof(fbuf), DPDU_DEFAULT_INI_PATH);
    parse_fast_init_rules(fbuf, &cfg);
  }
  g_ini = cfg;
}

static uint32_t map_pin_choice_to_j1962(int choice) {
  if (choice == 8)  return 0x0800UL;
  if (choice == 78) return 0x0708UL;
  return 0x0700UL;
}

/* ==========================================================================
 * J2534 DLL Loader & Helpers
 * ========================================================================== */
static BOOL resolve_j2534_dll_path(char *out_path, size_t cap) {
  char self_path[MAX_PATH] = {0};
  char *slash;
  HKEY hk = NULL;
  DWORD type = 0, cb;

  out_path[0] = '\0';

  if (g_opt_j2534_dll[0] != '\0' &&
      GetFileAttributesA(g_opt_j2534_dll) != INVALID_FILE_ATTRIBUTES) {
    strncpy(out_path, g_opt_j2534_dll, cap - 1U);
    out_path[cap - 1U] = '\0';
    return TRUE;
  }

  /* 1. If loaded from a custom/temp test folder containing a sibling GunkDongleJ2534.dll,
   *    check C:\ProgramData\GunkDongle\GunkDongleJ2534.dll primary path first, then sibling. */
  if (GetFileAttributesA(DPDU_DEFAULT_J2534_DLL) != INVALID_FILE_ATTRIBUTES) {
    strncpy(out_path, DPDU_DEFAULT_J2534_DLL, cap - 1U);
    out_path[cap - 1U] = '\0';
    return TRUE;
  }

  if (g_hSelfModule && GetModuleFileNameA(g_hSelfModule, self_path, MAX_PATH) > 0) {
    slash = strrchr(self_path, '\\');
    if (!slash) slash = strrchr(self_path, '/');
    if (slash) {
      slash[1] = '\0';
      if (strlen(self_path) + strlen("GunkDongleJ2534.dll") < cap) {
        snprintf(out_path, cap, "%sGunkDongleJ2534.dll", self_path);
        if (GetFileAttributesA(out_path) != INVALID_FILE_ATTRIBUTES) {
          return TRUE;
        }
      }
    }
  }

  cb = (DWORD)cap;
  if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\PassThruSupport.04.04\\Gunk Dongle",
                    0, KEY_READ, &hk) == ERROR_SUCCESS) {
    if (RegQueryValueExA(hk, "FunctionLibrary", NULL, &type, (LPBYTE)out_path, &cb) == ERROR_SUCCESS &&
        type == REG_SZ && out_path[0] != '\0' &&
        GetFileAttributesA(out_path) != INVALID_FILE_ATTRIBUTES) {
      RegCloseKey(hk);
      return TRUE;
    }
    RegCloseKey(hk);
  }

  out_path[0] = '\0';
  return FALSE;
}

static BOOL load_j2534_api_locked(void) {
  char dll_path[MAX_PATH] = {0};
  if (g_pt.hDll != NULL) return TRUE;
  if (!resolve_j2534_dll_path(dll_path, sizeof(dll_path))) {
    dpdu_log("load_j2534_api: GunkDongleJ2534.dll not found");
    return FALSE;
  }

  g_pt.hDll = LoadLibraryA(dll_path);
  if (!g_pt.hDll) {
    dpdu_log("load_j2534_api: LoadLibraryA(%s) failed err=%lu", dll_path, GetLastError());
    return FALSE;
  }

  g_pt.Open           = (PFN_PT_Open)GetProcAddress(g_pt.hDll, "PassThruOpen");
  g_pt.Close          = (PFN_PT_Close)GetProcAddress(g_pt.hDll, "PassThruClose");
  g_pt.Connect        = (PFN_PT_Connect)GetProcAddress(g_pt.hDll, "PassThruConnect");
  g_pt.Disconnect     = (PFN_PT_Disconnect)GetProcAddress(g_pt.hDll, "PassThruDisconnect");
  g_pt.ReadMsgs       = (PFN_PT_ReadMsgs)GetProcAddress(g_pt.hDll, "PassThruReadMsgs");
  g_pt.WriteMsgs      = (PFN_PT_WriteMsgs)GetProcAddress(g_pt.hDll, "PassThruWriteMsgs");
  g_pt.StartMsgFilter = (PFN_PT_StartMsgFilter)GetProcAddress(g_pt.hDll, "PassThruStartMsgFilter");
  g_pt.StopMsgFilter  = (PFN_PT_StopMsgFilter)GetProcAddress(g_pt.hDll, "PassThruStopMsgFilter");
  g_pt.ReadVersion    = (PFN_PT_ReadVersion)GetProcAddress(g_pt.hDll, "PassThruReadVersion");
  g_pt.GetLastError   = (PFN_PT_GetLastError)GetProcAddress(g_pt.hDll, "PassThruGetLastError");
  g_pt.Ioctl          = (PFN_PT_Ioctl)GetProcAddress(g_pt.hDll, "PassThruIoctl");

  if (!g_pt.Open || !g_pt.Close || !g_pt.Connect || !g_pt.Disconnect ||
      !g_pt.ReadMsgs || !g_pt.WriteMsgs || !g_pt.StartMsgFilter ||
      !g_pt.StopMsgFilter || !g_pt.Ioctl) {
    FreeLibrary(g_pt.hDll);
    memset(&g_pt, 0, sizeof(g_pt));
    return FALSE;
  }
  dpdu_log("Loaded J2534 driver: %s", dll_path);
  return TRUE;
}

static void unload_j2534_api_locked(void) {
  int i;
  for (i = 0; i < 4; ++i) {
    if (g_shared_buses[i].open && !g_shared_buses[i].is_virtual && g_pt.devOpen && g_pt.Disconnect) {
      g_pt.Disconnect(g_shared_buses[i].channel_id);
    }
    memset(&g_shared_buses[i], 0, sizeof(g_shared_buses[i]));
  }
  if (g_pt.devOpen && g_pt.Close) {
    g_pt.Close(g_pt.devId);
    g_pt.devOpen = FALSE;
  }
  if (g_pt.hDll) {
    FreeLibrary(g_pt.hDll);
  }
  memset(&g_pt, 0, sizeof(g_pt));
}

static long j2534_set_cfg_locked(unsigned long ch, unsigned long param, unsigned long val) {
  SCONFIG cfg;
  SCONFIG_LIST list;
  cfg.Parameter    = param;
  cfg.Value        = val;
  list.NumOfParams = 1UL;
  list.ConfigPtr   = &cfg;
  return g_pt.Ioctl(ch, SET_CONFIG, &list, NULL);
}

static long j2534_get_cfg_locked(unsigned long ch, unsigned long param, unsigned long *out_val) {
  SCONFIG cfg;
  SCONFIG_LIST list;
  long rc;
  cfg.Parameter    = param;
  cfg.Value        = 0UL;
  list.NumOfParams = 1UL;
  list.ConfigPtr   = &cfg;
  rc = g_pt.Ioctl(ch, GET_CONFIG, &list, NULL);
  if (rc == STATUS_NOERROR && out_val) {
    *out_val = cfg.Value;
  }
  return rc;
}

static long j2534_pass_all_filter_locked(unsigned long ch, unsigned long proto,
                                         unsigned long sz, unsigned long *out_fid) {
  PASSTHRU_MSG mask, pat;
  memset(&mask, 0, sizeof(mask));
  memset(&pat, 0, sizeof(pat));
  mask.ProtocolID = proto;
  mask.DataSize   = sz;
  pat.ProtocolID  = proto;
  pat.DataSize    = sz;
  return g_pt.StartMsgFilter(ch, PASS_FILTER, &mask, &pat, NULL, out_fid);
}

/* ==========================================================================
 * Event Creation, Queueing & Callback Delivery
 * ========================================================================== */
static PDU_EVENT_ITEM *alloc_status_event(UNUM32 hCop, void *pCoPTag, T_PDU_STATUS st) {
  uint8_t *blk = (uint8_t *)dpdu_alloc_item(PDU_IT_STATUS, sizeof(PDU_EVENT_ITEM) + sizeof(T_PDU_STATUS));
  PDU_EVENT_ITEM *ev;
  T_PDU_STATUS *pst;
  if (!blk) return NULL;
  ev  = (PDU_EVENT_ITEM *)blk;
  pst = (T_PDU_STATUS *)(blk + sizeof(PDU_EVENT_ITEM));
  *pst = st;
  ev->ItemType  = PDU_IT_STATUS;
  ev->hCop      = hCop;
  ev->pCoPTag   = pCoPTag;
  ev->Timestamp = dpdu_now_us();
  ev->pData     = pst;
  return ev;
}

static PDU_EVENT_ITEM *alloc_error_event(UNUM32 hCop, void *pCoPTag,
                                         T_PDU_ERR_EVT err_code, UNUM32 extra_info) {
  uint8_t *blk = (uint8_t *)dpdu_alloc_item(PDU_IT_ERROR, sizeof(PDU_EVENT_ITEM) + sizeof(PDU_ERROR_DATA));
  PDU_EVENT_ITEM *ev;
  PDU_ERROR_DATA *pe;
  if (!blk) return NULL;
  ev = (PDU_EVENT_ITEM *)blk;
  pe = (PDU_ERROR_DATA *)(blk + sizeof(PDU_EVENT_ITEM));
  pe->ErrorCodeId      = err_code;
  pe->ExtraErrorInfoId = extra_info;
  ev->ItemType  = PDU_IT_ERROR;
  ev->hCop      = hCop;
  ev->pCoPTag   = pCoPTag;
  ev->Timestamp = dpdu_now_us();
  ev->pData     = pe;
  return ev;
}

static PDU_EVENT_ITEM *alloc_result_event(UNUM32 hCop, void *pCoPTag,
                                          uint32_t rx_flag_val,
                                          UNUM32 unique_resp_id,
                                          UNUM32 acceptance_id,
                                          UNUM32 start_ts,
                                          UNUM32 done_ts,
                                          const uint8_t *payload,
                                          UNUM32 payload_len) {
  size_t data_alloc = (payload_len > 0UL) ? (size_t)payload_len : 1U;
  size_t total_sz   = sizeof(PDU_EVENT_ITEM) + sizeof(PDU_RESULT_DATA) + 4U + 4U + data_alloc;
  uint8_t *blk      = (uint8_t *)dpdu_alloc_item(PDU_IT_RESULT, total_sz);
  PDU_EVENT_ITEM  *ev;
  PDU_RESULT_DATA *rd;
  uint8_t         *rx_flg_buf;
  uint8_t         *ts_flg_buf;
  uint8_t         *data_buf;

  if (!blk) return NULL;
  ev         = (PDU_EVENT_ITEM *)blk;
  rd         = (PDU_RESULT_DATA *)(blk + sizeof(PDU_EVENT_ITEM));
  rx_flg_buf = blk + sizeof(PDU_EVENT_ITEM) + sizeof(PDU_RESULT_DATA);
  ts_flg_buf = rx_flg_buf + 4U;
  data_buf   = ts_flg_buf + 4U;

  write_be32(rx_flg_buf, rx_flag_val);
  write_be32(ts_flg_buf, 0UL);
  if (payload && payload_len > 0UL) {
    memcpy(data_buf, payload, payload_len);
  } else {
    data_buf[0] = 0U;
  }

  rd->RxFlag.NumFlagBytes         = 4UL;
  rd->RxFlag.pFlagData            = rx_flg_buf;
  rd->UniqueRespIdentifier        = unique_resp_id;
  rd->AcceptanceId                = acceptance_id;
  rd->TimestampFlags.NumFlagBytes = 4UL;
  rd->TimestampFlags.pFlagData    = ts_flg_buf;
  rd->TxMsgDoneTimestamp          = done_ts;
  rd->StartMsgTimestamp           = start_ts;
  rd->pExtraInfo                  = NULL;
  rd->NumDataBytes                = payload_len;
  rd->pDataBytes                  = data_buf;

  ev->ItemType  = PDU_IT_RESULT;
  ev->hCop      = hCop;
  ev->pCoPTag   = pCoPTag;
  ev->Timestamp = done_ts;
  ev->pData     = rd;
  return ev;
}

static void record_cop_history_locked(DpduCll *cll, UNUM32 hCop, T_PDU_STATUS st, UNUM32 ts) {
  uint32_t i;
  if (hCop == 0UL || hCop == PDU_HANDLE_UNDEF) return;
  for (i = 0; i < DPDU_COP_HISTORY_LEN; ++i) {
    if (cll->cop_hist[i].hCop == hCop) {
      cll->cop_hist[i].status    = st;
      cll->cop_hist[i].timestamp = ts;
      return;
    }
  }
  i = cll->hist_wr % DPDU_COP_HISTORY_LEN;
  cll->cop_hist[i].hCop      = hCop;
  cll->cop_hist[i].status    = st;
  cll->cop_hist[i].timestamp = ts;
  cll->hist_wr++;
}

static void push_cll_event(DpduCll *cll, PDU_EVENT_ITEM *ev) {
  DpduEvtNode *node;
  UNUM32 hCll_snap = 0;
  void  *cll_tag   = NULL;
  void  *api_tag   = NULL;

  if (!cll || !ev) {
    if (ev) dpdu_free_item(ev);
    return;
  }

  node = (DpduEvtNode *)malloc(sizeof(DpduEvtNode));
  if (!node) {
    dpdu_free_item(ev);
    return;
  }
  node->item = ev;
  node->next = NULL;

  EnterCriticalSection(&cll->cs);
  if (!cll->alive || cll->destroying) {
    LeaveCriticalSection(&cll->cs);
    free(node);
    dpdu_free_item(ev);
    return;
  }

  if (ev->ItemType == PDU_IT_ERROR && ev->pData) {
    const PDU_ERROR_DATA *ed = (const PDU_ERROR_DATA *)ev->pData;
    cll->last_err_code  = ed->ErrorCodeId;
    cll->last_err_hcop  = ev->hCop;
    cll->last_err_ts    = ev->Timestamp;
    cll->last_err_extra = ed->ExtraErrorInfoId;
    g_mod_last_err      = ed->ErrorCodeId;
    g_mod_last_hcop     = ev->hCop;
    g_mod_last_ts       = ev->Timestamp;
    g_mod_last_extra    = ed->ExtraErrorInfoId;
  }

  if (cll->evt_tail) {
    cll->evt_tail->next = node;
    cll->evt_tail       = node;
  } else {
    cll->evt_head = node;
    cll->evt_tail = node;
  }
  hCll_snap = cll->hCll;
  cll_tag   = cll->pCllTag;
  api_tag   = g_api_tag;
  LeaveCriticalSection(&cll->cs);

  /* Fire __stdcall callback AFTER pushing item; cll->cb_cs guarantees we never
   * fire after PDUDestroyComLogicalLink and holds zero data locks during cb! */
  EnterCriticalSection(&cll->cb_cs);
  if (cll->alive && !cll->destroying && cll->callback != NULL) {
    cll->callback(PDU_EVT_DATA_AVAILABLE, DPDU_MOD_HANDLE, hCll_snap, cll_tag, api_tag);
  }
  LeaveCriticalSection(&cll->cb_cs);
}

/* ==========================================================================
 * CLL Lookup, ComParam Helpers & CoP Cleanup
 * ========================================================================== */
static DpduCll *find_cll_by_handle(UNUM32 hCLL) {
  int i;
  if (hCLL == 0UL || hCLL == PDU_HANDLE_UNDEF) return NULL;
  for (i = 0; i < DPDU_MAX_CLLS; ++i) {
    if (g_clls[i].cs_inited && g_clls[i].alive &&
        !g_clls[i].destroying && g_clls[i].hCll == hCLL) {
      return &g_clls[i];
    }
  }
  return NULL;
}

static void init_default_cp_bank(CpBank *bank, DpduPhysBusKind bus_kind) {
  int i;
  memset(bank, 0, sizeof(*bank));
  for (i = 0; i < CP_STATIC_COUNT; ++i) {
    bank->vals[i].u32 = kStaticComParams[i].def_u32;
  }
  /*TesterPresent bytefield defaults*/
  bank->vals[CP_IDX_TesterPresentMessage].bytes[0] = 0x3EU;
  bank->vals[CP_IDX_TesterPresentMessage].bytes[1] = 0x00U;
  bank->vals[CP_IDX_TesterPresentMessage].len      = 2U;
  bank->vals[CP_IDX_TesterPresentExpPosResp].bytes[0] = 0x7EU;
  bank->vals[CP_IDX_TesterPresentExpPosResp].len      = 1U;
  bank->vals[CP_IDX_TesterPresentExpNegResp].bytes[0] = 0x7FU;
  bank->vals[CP_IDX_TesterPresentExpNegResp].bytes[1] = 0x3EU;
  bank->vals[CP_IDX_TesterPresentExpNegResp].len      = 2U;

  if (bus_kind == DPDU_PHYS_SWCAN) {
    bank->vals[CP_IDX_Baudrate].u32 = 33333UL;
  } else if (bus_kind == DPDU_PHYS_MSCAN) {
    bank->vals[CP_IDX_Baudrate].u32 = 95238UL;
  } else if (bus_kind == DPDU_PHYS_KLINE) {
    bank->vals[CP_IDX_Baudrate].u32 = 10400UL;
  } else {
    bank->vals[CP_IDX_Baudrate].u32 = 500000UL;
  }
}

static BOOL get_cp_meta(UNUM32 param_id, T_PDU_PT *out_type, T_PDU_PC *out_class) {
  UNUM32 idx;
  if (param_id == 0UL) return FALSE;
  idx = param_id - 1UL;
  if (idx < (UNUM32)CP_STATIC_COUNT) {
    if (out_type)  *out_type  = kStaticComParams[idx].data_type;
    if (out_class) *out_class = kStaticComParams[idx].param_class;
    return TRUE;
  }
  if (idx < (UNUM32)(CP_STATIC_COUNT + g_dyn_cp_count)) {
    if (out_type)  *out_type  = PDU_PT_UNUM32;
    if (out_class) *out_class = PDU_PC_COM;
    return TRUE;
  }
  return FALSE;
}

static void free_cop_storage(DpduCop *cop) {
  UNUM32 i;
  if (cop->tx_data) {
    free(cop->tx_data);
    cop->tx_data = NULL;
  }
  if (cop->exp_resp) {
    for (i = 0; i < cop->num_exp_resp; ++i) {
      free(cop->exp_resp[i].mask);
      free(cop->exp_resp[i].pattern);
      free(cop->exp_resp[i].unique_ids);
    }
    free(cop->exp_resp);
    cop->exp_resp = NULL;
  }
  cop->num_exp_resp = 0;
  cop->tx_len       = 0;
  cop->in_use       = FALSE;
}

static void flush_cll_events_locked(DpduCll *cll) {
  DpduEvtNode *cur = cll->evt_head;
  while (cur) {
    DpduEvtNode *nxt = cur->next;
    if (cur->item) dpdu_free_item(cur->item);
    free(cur);
    cur = nxt;
  }
  cll->evt_head = NULL;
  cll->evt_tail = NULL;
}

static BOOL is_tag2_tester_present(const void *pCoPTag) {
  uintptr_t addr = (uintptr_t)pCoPTag;
  if (addr < 0x10000U) return FALSE;
  if (IsBadReadPtr(pCoPTag, sizeof(int))) return FALSE;
  return (*(const int *)pCoPTag == 2);
}

/* ==========================================================================
 * Physical J2534 Bus Channel Lifecycle (Shared Per Physical Bus)
 * ========================================================================== */
static T_PDU_ERROR attach_physical_bus_j2534(DpduPhysBusKind kind, uint32_t baudrate,
                                             unsigned long kline_proto, uint32_t kline_pins) {
  SharedBusChannel *sb;
  unsigned long ch = 0, fid = 0;
  long rc;

  if (kind == DPDU_PHYS_VIRTUAL_OTHER) {
    return PDU_STATUS_NOERROR;
  }

  EnterCriticalSection(&g_j2534_cs);
  if (!g_mod_connected || !g_pt.devOpen) {
    LeaveCriticalSection(&g_j2534_cs);
    return PDU_ERR_MODULE_NOT_CONNECTED;
  }

  sb = &g_shared_buses[(int)kind];
  if (sb->open) {
    sb->ref_count++;
    /* If K-Line is re-used, ensure requested base pin is selected */
    if (kind == DPDU_PHYS_KLINE && !sb->is_virtual && sb->j1962_pins != kline_pins) {
      j2534_set_cfg_locked(sb->channel_id, J1962_PINS, kline_pins);
      sb->j1962_pins = kline_pins;
    }
    LeaveCriticalSection(&g_j2534_cs);
    return PDU_STATUS_NOERROR;
  }

  if (kind == DPDU_PHYS_HSCAN) {
    uint32_t br = (baudrate > 0UL) ? baudrate : 500000UL;
    rc = g_pt.Connect(g_pt.devId, CAN, CAN_ID_BOTH, br, &ch);
    if (rc != STATUS_NOERROR) {
      dpdu_log("HS-CAN PassThruConnect(%lu) failed rc=0x%lX", (unsigned long)br, rc);
      LeaveCriticalSection(&g_j2534_cs);
      return PDU_ERR_COMM_PC_TO_VCI_FAILED;
    }
    j2534_set_cfg_locked(ch, LOOPBACK, 0UL);
    j2534_set_cfg_locked(ch, BIT_SAMPLE_POINT, 80UL);
    j2534_set_cfg_locked(ch, SYNC_JUMP_WIDTH, 15UL);
    j2534_pass_all_filter_locked(ch, CAN, 4UL, &fid);
    sb->open         = TRUE;
    sb->is_virtual   = FALSE;
    sb->channel_id   = ch;
    sb->filter_id    = fid;
    sb->j2534_proto  = CAN;
    sb->baudrate     = br;
    sb->j1962_pins   = 0x060EUL;
    sb->ref_count    = 1;
    dpdu_log("Opened shared HS-CAN channel=%lu baud=%lu", ch, (unsigned long)br);
  } else if (kind == DPDU_PHYS_SWCAN) {
    uint32_t br = (baudrate > 0UL) ? baudrate : 33333UL;
    rc = g_pt.Connect(g_pt.devId, SW_CAN_PS, CAN_ID_BOTH, br, &ch);
    if (rc != STATUS_NOERROR) {
      dpdu_log("SW-CAN PassThruConnect(%lu) failed rc=0x%lX", (unsigned long)br, rc);
      LeaveCriticalSection(&g_j2534_cs);
      return PDU_ERR_COMM_PC_TO_VCI_FAILED;
    }
    j2534_set_cfg_locked(ch, J1962_PINS, 0x0100UL);
    j2534_set_cfg_locked(ch, LOOPBACK, 0UL);
    if (br >= 80000UL) {
      g_pt.Ioctl(ch, SW_CAN_HS, NULL, NULL);
    } else {
      g_pt.Ioctl(ch, SW_CAN_NS, NULL, NULL);
    }
    j2534_pass_all_filter_locked(ch, SW_CAN_PS, 4UL, &fid);
    sb->open         = TRUE;
    sb->is_virtual   = FALSE;
    sb->channel_id   = ch;
    sb->filter_id    = fid;
    sb->j2534_proto  = SW_CAN_PS;
    sb->baudrate     = br;
    sb->j1962_pins   = 0x0100UL;
    sb->ref_count    = 1;
    dpdu_log("Opened shared SW-CAN channel=%lu baud=%lu", ch, (unsigned long)br);
  } else if (kind == DPDU_PHYS_MSCAN) {
    uint32_t br = (baudrate > 0UL) ? baudrate : 95238UL;
    rc = g_pt.Connect(g_pt.devId, CAN_PS, CAN_ID_BOTH, br, &ch);
    if (rc == STATUS_NOERROR) {
      rc = j2534_set_cfg_locked(ch, J1962_PINS, 0x030BUL);
      if (rc != STATUS_NOERROR) {
        g_pt.Disconnect(ch);
        ch = 0;
      }
    }
    if (rc == STATUS_NOERROR) {
      j2534_set_cfg_locked(ch, LOOPBACK, 0UL);
      j2534_pass_all_filter_locked(ch, CAN_PS, 4UL, &fid);
      sb->open        = TRUE;
      sb->is_virtual  = FALSE;
      sb->channel_id  = ch;
      sb->filter_id   = fid;
      sb->j2534_proto = CAN_PS;
      sb->baudrate    = br;
      sb->j1962_pins  = 0x030BUL;
      sb->ref_count   = 1;
      dpdu_log("Opened physical MS-CAN channel=%lu", ch);
    } else {
      /* J2534 rejected 0x030B -> seamlessly run MS-CAN as a virtual link! */
      sb->open        = TRUE;
      sb->is_virtual  = TRUE;
      sb->channel_id  = 0;
      sb->filter_id   = 0;
      sb->j2534_proto = CAN_PS;
      sb->baudrate    = br;
      sb->j1962_pins  = 0x030BUL;
      sb->ref_count   = 1;
      dpdu_log("MS-CAN 0x030B unsupported on hardware -> activated virtual MS-CAN link");
    }
  } else if (kind == DPDU_PHYS_KLINE) {
    uint32_t br = (baudrate > 0UL) ? baudrate : 10400UL;
    unsigned long kp = (kline_proto != 0UL) ? kline_proto : ISO14230_PS;
    rc = g_pt.Connect(g_pt.devId, kp, ISO9141_NO_CHECKSUM | ISO9141_K_LINE_ONLY, br, &ch);
    if (rc != STATUS_NOERROR) {
      dpdu_log("K-Line PassThruConnect(proto=0x%lX, baud=%lu) failed rc=0x%lX",
               kp, (unsigned long)br, rc);
      LeaveCriticalSection(&g_j2534_cs);
      return PDU_ERR_COMM_PC_TO_VCI_FAILED;
    }
    j2534_set_cfg_locked(ch, J1962_PINS, kline_pins);
    j2534_set_cfg_locked(ch, LOOPBACK, 0UL);
    j2534_pass_all_filter_locked(ch, kp, 1UL, &fid);
    sb->open        = TRUE;
    sb->is_virtual  = FALSE;
    sb->channel_id  = ch;
    sb->filter_id   = fid;
    sb->j2534_proto = kp;
    sb->baudrate    = br;
    sb->j1962_pins  = kline_pins;
    sb->ref_count   = 1;
    dpdu_log("Opened K-Line channel=%lu proto=0x%lX pins=0x%04lX baud=%lu",
             ch, kp, (unsigned long)kline_pins, (unsigned long)br);
  }

  LeaveCriticalSection(&g_j2534_cs);
  return PDU_STATUS_NOERROR;
}

static void detach_physical_bus_j2534(DpduPhysBusKind kind) {
  SharedBusChannel *sb;
  if (kind == DPDU_PHYS_VIRTUAL_OTHER) return;
  EnterCriticalSection(&g_j2534_cs);
  sb = &g_shared_buses[(int)kind];
  if (sb->open) {
    sb->ref_count--;
    if (sb->ref_count <= 0) {
      if (!sb->is_virtual && g_pt.devOpen && g_pt.Disconnect) {
        g_pt.Disconnect(sb->channel_id);
      }
      dpdu_log("Closed shared bus kind=%d", (int)kind);
      memset(sb, 0, sizeof(*sb));
    }
  }
  LeaveCriticalSection(&g_j2534_cs);
}

static void update_bus_baudrate_j2534(DpduPhysBusKind kind, uint32_t new_baud, uint32_t hs_mode) {
  SharedBusChannel *sb;
  if (kind == DPDU_PHYS_VIRTUAL_OTHER || new_baud == 0UL) return;
  EnterCriticalSection(&g_j2534_cs);
  sb = &g_shared_buses[(int)kind];
  if (sb->open && !sb->is_virtual && g_pt.devOpen) {
    if (kind == DPDU_PHYS_SWCAN) {
      uint32_t target_baud = (hs_mode != 0UL && new_baud < 80000UL) ? 83333UL : new_baud;
      if (target_baud != sb->baudrate) {
        g_pt.Ioctl(sb->channel_id, (target_baud >= 80000UL) ? SW_CAN_HS : SW_CAN_NS, NULL, NULL);
        j2534_set_cfg_locked(sb->channel_id, DATA_RATE, target_baud);
        sb->baudrate = target_baud;
        dpdu_log("SW-CAN re-rated to %lu bps", (unsigned long)target_baud);
      }
    } else if (new_baud != sb->baudrate) {
      j2534_set_cfg_locked(sb->channel_id, DATA_RATE, new_baud);
      sb->baudrate = new_baud;
      dpdu_log("Bus kind=%d re-rated to %lu bps", (int)kind, (unsigned long)new_baud);
    }
  }
  LeaveCriticalSection(&g_j2534_cs);
}

/* ==========================================================================
 * Software Filter & Expected-Response Matching
 * ========================================================================== */
static BOOL cll_passes_soft_filters_locked(const DpduCll *cll, const uint8_t *msg, UNUM32 msg_len) {
  int i;
  BOOL has_pass_filters = FALSE;
  BOOL matched_pass     = FALSE;

  for (i = 0; i < DPDU_MAX_FILTERS; ++i) {
    const SoftFilterSlot *f = &cll->filters[i];
    UNUM32 b, cmp_n;
    BOOL match = TRUE;
    if (!f->active) continue;
    cmp_n = f->compare_size;
    if (cmp_n > 12UL) cmp_n = 12UL;
    if (cmp_n > msg_len) {
      match = FALSE;
    } else {
      for (b = 0; b < cmp_n; ++b) {
        if ((msg[b] & f->mask[b]) != (f->pattern[b] & f->mask[b])) {
          match = FALSE;
          break;
        }
      }
    }
    if (f->filter_type == PDU_FLT_BLOCK) {
      if (match) return FALSE;
    } else if (f->filter_type == PDU_FLT_PASS) {
      has_pass_filters = TRUE;
      if (match) matched_pass = TRUE;
    }
  }
  return (!has_pass_filters || matched_pass);
}

static BOOL cop_matches_expected_locked(const DpduCop *cop, UNUM32 unique_resp_id,
                                        const uint8_t *pdu, UNUM32 pdu_len,
                                        UNUM32 *out_acceptance_id) {
  UNUM32 i, u, b;
  if (cop->num_exp_resp == 0UL || !cop->exp_resp) {
    *out_acceptance_id = 0UL;
    return TRUE;
  }
  /* Strictly evaluate in ascending index order: lowest index wins! */
  for (i = 0; i < cop->num_exp_resp; ++i) {
    const CopExpResp *er = &cop->exp_resp[i];
    if (er->num_unique_ids > 0UL && er->unique_ids != NULL && unique_resp_id != PDU_ID_UNDEF) {
      BOOL uid_ok = FALSE;
      for (u = 0; u < er->num_unique_ids; ++u) {
        if (er->unique_ids[u] == unique_resp_id) {
          uid_ok = TRUE;
          break;
        }
      }
      if (!uid_ok) continue;
    }
    if (er->mask_pat_len > pdu_len) continue;
    if (er->mask_pat_len > 0UL && er->mask && er->pattern) {
      BOOL pat_ok = TRUE;
      for (b = 0; b < er->mask_pat_len; ++b) {
        if ((pdu[b] & er->mask[b]) != (er->pattern[b] & er->mask[b])) {
          pat_ok = FALSE;
          break;
        }
      }
      if (!pat_ok) continue;
    }
    *out_acceptance_id = er->acceptance_id;
    return TRUE;
  }
  return FALSE;
}

static void deliver_rx_pdu_to_cll(DpduCll *cll, uint32_t rx_flag_val,
                                  UNUM32 unique_resp_id, UNUM32 start_ts, UNUM32 done_ts,
                                  const uint8_t *pdu, UNUM32 pdu_len) {
  PDU_EVENT_ITEM *to_post[DPDU_MAX_COPS_PER_CLL * 2];
  int post_cnt = 0;
  int i;

  EnterCriticalSection(&cll->cs);
  if (!cll->alive || cll->destroying || cll->cll_status == PDU_CLLST_OFFLINE) {
    LeaveCriticalSection(&cll->cs);
    return;
  }

  for (i = 0; i < DPDU_MAX_COPS_PER_CLL; ++i) {
    DpduCop *cop = &cll->cops[i];
    UNUM32 acc_id = 0UL;
    PDU_EVENT_ITEM *rev;
    if (!cop->in_use || cop->status != PDU_COPST_EXECUTING || cop->needs_worker_tx) continue;
    if (cop->cop_type != PDU_COPT_SENDRECV || cop->num_recv_cycles == 0) continue;

    if (!cop_matches_expected_locked(cop, unique_resp_id, pdu, pdu_len, &acc_id)) {
      continue;
    }

    rev = alloc_result_event(cop->hCop, cop->pCoPTag, rx_flag_val,
                             unique_resp_id, acc_id, start_ts, done_ts, pdu, pdu_len);
    if (rev && post_cnt < (int)(sizeof(to_post) / sizeof(to_post[0]))) {
      to_post[post_cnt++] = rev;
    }
    cop->emitted_result = TRUE;
    cop->got_recv_count++;

    if (cop->num_recv_cycles > 0 && cop->got_recv_count >= cop->num_recv_cycles) {
      PDU_EVENT_ITEM *fev;
      UNUM32 ts = dpdu_now_us();
      cop->status    = PDU_COPST_FINISHED;
      cop->status_ts = ts;
      record_cop_history_locked(cll, cop->hCop, PDU_COPST_FINISHED, ts);
      fev = alloc_status_event(cop->hCop, cop->pCoPTag, PDU_COPST_FINISHED);
      if (fev && post_cnt < (int)(sizeof(to_post) / sizeof(to_post[0]))) {
        to_post[post_cnt++] = fev;
      }
      free_cop_storage(cop);
    }
  }
  LeaveCriticalSection(&cll->cs);

  for (i = 0; i < post_cnt; ++i) {
    push_cll_event(cll, to_post[i]);
  }
}

/* ==========================================================================
 * Incoming CAN & K-Line Frame Demuxer + Software ISO-TP RX Reassembly
 * ========================================================================== */
typedef struct {
  BOOL     need_fc_tx;
  DpduPhysBusKind bus_kind;
  uint32_t fc_can_id;
  BOOL     fc_is_29bit;
  BOOL     fc_has_ext;
  uint8_t  fc_ext_addr;
} PendingFcReply;

typedef struct {
  BOOL     waiting;
  DpduPhysBusKind bus_kind;
  uint32_t resp_can_id;
  BOOL     has_ext;
  uint8_t  ext_addr;
  BOOL     got_fc;
  uint8_t  fs;
  uint8_t  bs;
  uint8_t  stmin;
} IsoTpTxFcWaiter;

static IsoTpTxFcWaiter g_tx_fc_waiter = {0};

static void send_isotp_fc_cts(const PendingFcReply *fc) {
  SharedBusChannel *sb;
  PASSTHRU_MSG msg;
  unsigned long one = 1UL;

  EnterCriticalSection(&g_j2534_cs);
  sb = &g_shared_buses[(int)fc->bus_kind];
  if (sb->open && !sb->is_virtual && g_pt.devOpen) {
    memset(&msg, 0, sizeof(msg));
    msg.ProtocolID = sb->j2534_proto;
    msg.TxFlags    = fc->fc_is_29bit ? CAN_29BIT_ID : 0UL;
    msg.DataSize   = 12UL;
    write_be32(msg.Data, fc->fc_can_id);
    if (fc->fc_has_ext) {
      msg.Data[4] = fc->fc_ext_addr;
      msg.Data[5] = 0x30U; /* FC CTS */
      msg.Data[6] = 0x00U; /* BS = 0 */
      msg.Data[7] = 0x00U; /* STmin = 0 */
    } else {
      msg.Data[4] = 0x30U; /* 30 00 00 00 00 00 00 00 */
      msg.Data[5] = 0x00U;
      msg.Data[6] = 0x00U;
    }
    (void)g_pt.WriteMsgs(sb->channel_id, &msg, &one, 50UL);
  }
  LeaveCriticalSection(&g_j2534_cs);
}

static void process_incoming_can_frame(DpduPhysBusKind bus_kind, const PASSTHRU_MSG *rx) {
  uint32_t can_id;
  BOOL is_29bit;
  UNUM32 dlc, raw_len;
  UNUM32 done_ts;
  int c;

  if (!rx || rx->DataSize < 4UL) return;
  if ((rx->RxStatus & TX_MSG_TYPE) != 0UL) return; /* Ignore TX echoes */

  can_id   = ((uint32_t)rx->Data[0] << 24) | ((uint32_t)rx->Data[1] << 16) |
             ((uint32_t)rx->Data[2] << 8)  | (uint32_t)rx->Data[3];
  is_29bit = ((rx->RxStatus & CAN_29BIT_ID) != 0UL) || (can_id > 0x7FFUL);
  dlc      = (rx->DataSize > 12UL) ? 8UL : (rx->DataSize - 4UL);
  raw_len  = 4UL + dlc;
  done_ts  = (rx->Timestamp != 0UL) ? (UNUM32)rx->Timestamp : dpdu_now_us();

  /* Check if multi-frame ISO-TP TX on this bus is waiting for Flow Control (0x30..0x32) */
  if (g_tx_fc_waiter.waiting && g_tx_fc_waiter.bus_kind == bus_kind &&
      can_id == g_tx_fc_waiter.resp_can_id) {
    UNUM32 pci_off = g_tx_fc_waiter.has_ext ? 5UL : 4UL;
    if ((!g_tx_fc_waiter.has_ext || (dlc >= 4UL && rx->Data[4] == g_tx_fc_waiter.ext_addr)) &&
        rx->DataSize >= (pci_off + 3UL) && ((rx->Data[pci_off] & 0xF0U) == 0x30U)) {
      g_tx_fc_waiter.fs     = (uint8_t)(rx->Data[pci_off] & 0x0FU);
      g_tx_fc_waiter.bs     = rx->Data[pci_off + 1UL];
      g_tx_fc_waiter.stmin  = rx->Data[pci_off + 2UL];
      g_tx_fc_waiter.got_fc = TRUE;
    }
  }

  for (c = 0; c < DPDU_MAX_CLLS; ++c) {
    DpduCll *cll = &g_clls[c];
    PendingFcReply fc_reply;
    uint8_t *deliver_buf = NULL;
    UNUM32   deliver_len = 0;
    uint32_t deliver_flg = 0;
    UNUM32   deliver_uid = PDU_ID_UNDEF;
    UNUM32   deliver_sts = done_ts;
    BOOL     should_deliver = FALSE;

    if (!cll->cs_inited || !cll->alive || cll->destroying) continue;
    memset(&fc_reply, 0, sizeof(fc_reply));

    EnterCriticalSection(&cll->cs);
    if (!cll->alive || cll->destroying || cll->bus_kind != bus_kind ||
        cll->cll_status == PDU_CLLST_OFFLINE ||
        !cll_passes_soft_filters_locked(cll, rx->Data, raw_len)) {
      LeaveCriticalSection(&cll->cs);
      continue;
    }

    if (cll->is_raw_can) {
      deliver_buf = (uint8_t *)malloc(raw_len);
      if (deliver_buf) {
        memcpy(deliver_buf, rx->Data, raw_len);
        deliver_len    = raw_len;
        deliver_flg    = is_29bit ? PDU_FLG_CAN_29BIT_ID : 0UL;
        deliver_uid    = PDU_ID_UNDEF;
        should_deliver = TRUE;
      }
    } else if (cll->is_isotp_can) {
      UNUM32 u;
      BOOL matched_usdt = FALSE;
      BOOL matched_uudt = FALSE;

      for (u = 0; u < cll->num_unique; ++u) {
        const CanUniqueEntry *ent = &cll->unique_table[u];
        BOOL ext = ((ent->resp_usdt_format & 0x02UL) != 0UL);
        if (ent->resp_usdt_id == can_id &&
            (!ext || (dlc >= 2UL && rx->Data[4] == (uint8_t)(ent->resp_usdt_ext_addr & 0xFFUL)))) {
          UNUM32 pci_off = ext ? 5UL : 4UL;
          matched_usdt = TRUE;
          if (raw_len > pci_off) {
            uint8_t pci0 = rx->Data[pci_off];
            uint8_t ptype = (uint8_t)((pci0 >> 4) & 0x0FU);

            if (ptype == 0x0U) {
              /* Single Frame (SF) */
              UNUM32 sf_len = (UNUM32)(pci0 & 0x0FU);
              UNUM32 avail  = raw_len - (pci_off + 1UL);
              if (sf_len > 0UL && sf_len <= avail) {
                UNUM32 hdr_bytes = ext ? 5UL : 4UL;
                deliver_len = hdr_bytes + sf_len;
                deliver_buf = (uint8_t *)malloc(deliver_len);
                if (deliver_buf) {
                  write_be32(deliver_buf, can_id);
                  if (ext) deliver_buf[4] = rx->Data[4];
                  memcpy(deliver_buf + hdr_bytes, rx->Data + pci_off + 1UL, sf_len);
                  deliver_flg    = PDU_FLG_CAN_PAD_OR_USDT |
                                   (ext ? PDU_FLG_EXT_ADDR : 0UL) |
                                   (is_29bit ? PDU_FLG_CAN_29BIT_ID : 0UL);
                  deliver_uid    = ent->unique_resp_id;
                  should_deliver = TRUE;
                }
              }
            } else if (ptype == 0x1U && raw_len >= (pci_off + 2UL)) {
              /* First Frame (FF) -> store & immediately send 30 00 00 00 00 00 00 00 FC */
              uint32_t ff_len = (((uint32_t)(pci0 & 0x0FU)) << 8) | (uint32_t)rx->Data[pci_off + 1UL];
              uint32_t chunk  = (uint32_t)(raw_len - (pci_off + 2UL));
              if (ff_len > chunk && ff_len <= DPDU_ISOTP_MAX_PAYLOAD) {
                int s, chosen = 0;
                double oldest = 1e30;
                for (s = 0; s < DPDU_ISOTP_SLOTS; ++s) {
                  if (cll->isotp_rx[s].active && cll->isotp_rx[s].resp_can_id == can_id) {
                    chosen = s;
                    break;
                  }
                  if (!cll->isotp_rx[s].active) {
                    chosen = s;
                    oldest = -1.0;
                  } else if (oldest >= 0.0 && cll->isotp_rx[s].last_rx_ms < oldest) {
                    oldest = cll->isotp_rx[s].last_rx_ms;
                    chosen = s;
                  }
                }
                IsoTpRxSlot *slot   = &cll->isotp_rx[chosen];
                slot->active        = TRUE;
                slot->resp_can_id   = can_id;
                slot->req_can_id    = ent->phys_req_id;
                slot->req_format    = ent->phys_req_format;
                slot->req_ext_addr  = ent->phys_req_ext_addr;
                slot->unique_resp_id= ent->unique_resp_id;
                slot->ext_addr_used = ext;
                slot->ext_addr      = ext ? rx->Data[4] : 0U;
                slot->is_29bit      = is_29bit;
                slot->total_len     = ff_len;
                slot->got_len       = chunk;
                slot->next_sn       = 1U;
                slot->start_ts      = done_ts;
                slot->last_rx_ms    = dpdu_now_ms();
                memcpy(slot->buf, rx->Data + pci_off + 2UL, chunk);

                fc_reply.need_fc_tx  = TRUE;
                fc_reply.bus_kind    = bus_kind;
                fc_reply.fc_can_id   = ent->phys_req_id;
                fc_reply.fc_is_29bit = ((ent->phys_req_format & 0x08UL) != 0UL) || (ent->phys_req_id > 0x7FFUL);
                fc_reply.fc_has_ext  = ((ent->phys_req_format & 0x02UL) != 0UL);
                fc_reply.fc_ext_addr = (uint8_t)(ent->phys_req_ext_addr & 0xFFUL);
              }
            } else if (ptype == 0x2U) {
              /* Consecutive Frame (CF) */
              int s;
              for (s = 0; s < DPDU_ISOTP_SLOTS; ++s) {
                IsoTpRxSlot *slot = &cll->isotp_rx[s];
                if (slot->active && slot->resp_can_id == can_id &&
                    slot->ext_addr_used == ext && (!ext || slot->ext_addr == rx->Data[4])) {
                  uint8_t sn = (uint8_t)(pci0 & 0x0FU);
                  if (sn != slot->next_sn) {
                    slot->active = FALSE;
                  } else {
                    uint32_t avail = (uint32_t)(raw_len - (pci_off + 1UL));
                    uint32_t rem   = slot->total_len - slot->got_len;
                    uint32_t copy_n = (avail < rem) ? avail : rem;
                    memcpy(slot->buf + slot->got_len, rx->Data + pci_off + 1UL, copy_n);
                    slot->got_len   += copy_n;
                    slot->next_sn    = (uint8_t)((slot->next_sn + 1U) & 0x0FU);
                    slot->last_rx_ms = dpdu_now_ms();
                    if (slot->got_len >= slot->total_len) {
                      UNUM32 hdr_bytes = slot->ext_addr_used ? 5UL : 4UL;
                      deliver_len = hdr_bytes + slot->total_len;
                      deliver_buf = (uint8_t *)malloc(deliver_len);
                      if (deliver_buf) {
                        write_be32(deliver_buf, can_id);
                        if (slot->ext_addr_used) deliver_buf[4] = slot->ext_addr;
                        memcpy(deliver_buf + hdr_bytes, slot->buf, slot->total_len);
                        deliver_flg    = PDU_FLG_CAN_PAD_OR_USDT |
                                         (slot->ext_addr_used ? PDU_FLG_EXT_ADDR : 0UL) |
                                         (slot->is_29bit ? PDU_FLG_CAN_29BIT_ID : 0UL);
                        deliver_uid    = slot->unique_resp_id;
                        deliver_sts    = slot->start_ts;
                        should_deliver = TRUE;
                      }
                      slot->active = FALSE;
                    }
                  }
                  break;
                }
              }
            }
          }
          break;
        }
      }

      if (!matched_usdt) {
        for (u = 0; u < cll->num_unique; ++u) {
          const CanUniqueEntry *ent = &cll->unique_table[u];
          if (ent->resp_uudt_id != 0xFFFFFFFFUL && ent->resp_uudt_id == can_id) {
            matched_uudt = TRUE;
            deliver_buf = (uint8_t *)malloc(raw_len);
            if (deliver_buf) {
              memcpy(deliver_buf, rx->Data, raw_len);
              deliver_len    = raw_len;
              deliver_flg    = is_29bit ? PDU_FLG_CAN_29BIT_ID : 0UL; /* 0x40 bit clear! */
              deliver_uid    = ent->unique_resp_id;
              should_deliver = TRUE;
            }
            break;
          }
        }
        (void)matched_uudt;
      }
    }
    LeaveCriticalSection(&cll->cs);

    if (fc_reply.need_fc_tx) {
      send_isotp_fc_cts(&fc_reply);
    }
    if (should_deliver && deliver_buf) {
      deliver_rx_pdu_to_cll(cll, deliver_flg, deliver_uid, deliver_sts, done_ts,
                            deliver_buf, deliver_len);
    }
    free(deliver_buf);
  }
}

static void process_incoming_kline_frame(const PASSTHRU_MSG *rx) {
  UNUM32 ts;
  int c;
  if (!rx || rx->DataSize == 0UL || (rx->RxStatus & TX_MSG_TYPE) != 0UL) return;
  ts = (rx->Timestamp != 0UL) ? (UNUM32)rx->Timestamp : dpdu_now_us();

  for (c = 0; c < DPDU_MAX_CLLS; ++c) {
    DpduCll *cll = &g_clls[c];
    if (!cll->cs_inited || !cll->alive || cll->destroying) continue;
    if (cll->bus_kind == DPDU_PHYS_KLINE && cll->cll_status != PDU_CLLST_OFFLINE) {
      deliver_rx_pdu_to_cll(cll, 0UL, PDU_ID_UNDEF, ts, ts, rx->Data, rx->DataSize);
    }
  }
}

static void poll_all_j2534_rx_once(void) {
  int b;
  PASSTHRU_MSG msgs[16];

  for (b = 0; b < 4; ++b) {
    unsigned long got = 0;
    long rc = ERR_BUFFER_EMPTY;
    EnterCriticalSection(&g_j2534_cs);
    if (g_mod_connected && g_pt.devOpen &&
        g_shared_buses[b].open && !g_shared_buses[b].is_virtual) {
      got = 16UL;
      rc = g_pt.ReadMsgs(g_shared_buses[b].channel_id, msgs, &got, 0UL);
    }
    LeaveCriticalSection(&g_j2534_cs);

    if ((rc == STATUS_NOERROR || got > 0UL) && got <= 16UL) {
      unsigned long i;
      for (i = 0; i < got; ++i) {
        if ((DpduPhysBusKind)b == DPDU_PHYS_KLINE) {
          process_incoming_kline_frame(&msgs[i]);
        } else {
          process_incoming_can_frame((DpduPhysBusKind)b, &msgs[i]);
        }
      }
    }
  }
}

/* ==========================================================================
 * Worker Execution for STARTCOMM & SENDRECV TX / Timeouts
 * ========================================================================== */
static void execute_kline_startcomm(DpduCll *cll, UNUM32 hCop, void *pCoPTag,
                                    const CpBank *eff, const uint8_t *tx_data, UNUM32 tx_len) {
  UNUM32 init_mode = eff->vals[CP_IDX_InitializationSettings].u32;
  PDU_EVENT_ITEM *ev1 = NULL, *ev2 = NULL;
  BOOL comm_ok = FALSE;

  if (init_mode == 2UL) {
    /* Fast Init (ISO 14230-2 KWP2000) + Saab FastInitPins auto-switching */
    PASSTHRU_MSG req, rsp;
    long rc;
    uint32_t desired_pins;
    uint8_t fmt  = (tx_data && tx_len >= 1UL) ? tx_data[0] : 0U;
    uint8_t addr = ((fmt & 0x80U) != 0U && tx_data && tx_len >= 2UL) ? tx_data[1] : 0U;
    UNUM32 tidle_ms = eff->vals[CP_IDX_TIdle].u32 / 1000UL;
    UNUM32 tinil_ms = eff->vals[CP_IDX_TInil].u32 / 1000UL;
    UNUM32 twup_ms  = eff->vals[CP_IDX_TWup].u32 / 1000UL;
    int r;

    if (tidle_ms == 0UL || tidle_ms > 100UL) tidle_ms = 1UL;
    if (tinil_ms == 0UL) tinil_ms = 25UL;
    if (twup_ms == 0UL)  twup_ms  = 50UL;

    reload_gunkdongle_ini();
    desired_pins = cll->kline_base_pins;
    if (addr != 0U) {
      for (r = 0; r < g_ini.num_fast_rules; ++r) {
        if (g_ini.fast_rules[r].addr == addr) {
          desired_pins = map_pin_choice_to_j1962(g_ini.fast_rules[r].pin);
          break;
        }
      }
    }

    memset(&req, 0, sizeof(req));
    memset(&rsp, 0, sizeof(rsp));

    EnterCriticalSection(&g_j2534_cs);
    if (g_shared_buses[DPDU_PHYS_KLINE].open && g_pt.devOpen) {
      unsigned long ch = g_shared_buses[DPDU_PHYS_KLINE].channel_id;
      j2534_set_cfg_locked(ch, J1962_PINS, desired_pins);
      g_shared_buses[DPDU_PHYS_KLINE].j1962_pins = desired_pins;
      j2534_set_cfg_locked(ch, TIDLE, tidle_ms);
      j2534_set_cfg_locked(ch, TINIL, tinil_ms);
      j2534_set_cfg_locked(ch, TWUP,  twup_ms);

      req.ProtocolID = g_shared_buses[DPDU_PHYS_KLINE].j2534_proto;
      req.DataSize   = (tx_len <= sizeof(req.Data)) ? tx_len : (UNUM32)sizeof(req.Data);
      if (tx_data && req.DataSize > 0UL) {
        memcpy(req.Data, tx_data, req.DataSize);
      }
      rc = g_pt.Ioctl(ch, FAST_INIT, &req, &rsp);
    } else {
      rc = ERR_DEVICE_NOT_CONNECTED;
    }
    LeaveCriticalSection(&g_j2534_cs);

    dpdu_log("K-Line FAST_INIT target=0x%02X pins=0x%04lX rc=0x%lX rspLen=%lu",
             (unsigned)addr, (unsigned long)desired_pins, rc, rsp.DataSize);

    if (rc == STATUS_NOERROR && rsp.DataSize > 0UL) {
      UNUM32 ts = dpdu_now_us();
      comm_ok = TRUE;
      ev1 = alloc_result_event(hCop, pCoPTag, 0UL, PDU_ID_UNDEF, 0UL, ts, ts, rsp.Data, rsp.DataSize);
    } else {
      ev1 = alloc_error_event(hCop, pCoPTag, PDU_ERR_EVT_INIT_ERROR, 0UL);
    }
  } else if (init_mode == 1UL) {
    /* 5-Baud Init (ISO 9141-2 / KW81 / KW82 / KW08) */
    uint8_t addr_byte = (uint8_t)(eff->vals[CP_IDX_5BaudAddressPhys].u32 & 0xFFUL);
    uint8_t kb_bytes[4] = {0};
    SBYTE_ARRAY in_arr  = {1UL, &addr_byte};
    SBYTE_ARRAY out_arr = {2UL, kb_bytes};
    unsigned long measured_baud = 0UL;
    PASSTHRU_MSG early_msgs[DPDU_MAX_EARLY_KLINE_RX];
    unsigned long early_got = 0UL;
    long rc;
    UNUM32 fb_mod = (cll->is_kw81_82 || eff->vals[CP_IDX_5BaudMode].u32 != 0UL) ? 1UL : 0UL;
    UNUM32 w1_ms  = eff->vals[CP_IDX_W1].u32 / 1000UL;
    UNUM32 w2_ms  = eff->vals[CP_IDX_W2].u32 / 1000UL;
    UNUM32 w3_ms  = eff->vals[CP_IDX_W3].u32 / 1000UL;
    UNUM32 w4_ms  = eff->vals[CP_IDX_W4].u32 / 1000UL;

    EnterCriticalSection(&g_j2534_cs);
    if (g_shared_buses[DPDU_PHYS_KLINE].open && g_pt.devOpen) {
      unsigned long ch = g_shared_buses[DPDU_PHYS_KLINE].channel_id;
      j2534_set_cfg_locked(ch, J1962_PINS, cll->kline_base_pins);
      g_shared_buses[DPDU_PHYS_KLINE].j1962_pins = cll->kline_base_pins;
      j2534_set_cfg_locked(ch, FIVE_BAUD_MOD, fb_mod);
      if (w1_ms > 0UL) j2534_set_cfg_locked(ch, W1, w1_ms);
      if (w2_ms > 0UL) j2534_set_cfg_locked(ch, W2, w2_ms);
      if (w3_ms > 0UL) j2534_set_cfg_locked(ch, W3, w3_ms);
      if (w4_ms > 0UL) j2534_set_cfg_locked(ch, W4, w4_ms);

      rc = g_pt.Ioctl(ch, FIVE_BAUD_INIT, &in_arr, &out_arr);
      if (rc == STATUS_NOERROR) {
        (void)j2534_get_cfg_locked(ch, DATA_RATE, &measured_baud);
        early_got = DPDU_MAX_EARLY_KLINE_RX;
        if (g_pt.ReadMsgs(ch, early_msgs, &early_got, 25UL) != STATUS_NOERROR && early_got == 0UL) {
          early_got = 0UL;
        }
      }
    } else {
      rc = ERR_DEVICE_NOT_CONNECTED;
    }
    LeaveCriticalSection(&g_j2534_cs);

    dpdu_log("K-Line FIVE_BAUD_INIT addr=0x%02X mod=%lu rc=0x%lX baud=%lu KB=%02X %02X early=%lu",
             (unsigned)addr_byte, (unsigned long)fb_mod, rc, measured_baud,
             (unsigned)kb_bytes[0], (unsigned)kb_bytes[1], early_got);

    if (rc == STATUS_NOERROR) {
      UNUM32 ts = dpdu_now_us();
      comm_ok = TRUE;
      EnterCriticalSection(&cll->cs);
      if (measured_baud > 0UL) {
        cll->working.vals[CP_IDX_Baudrate].u32 = (UNUM32)measured_baud;
        cll->active.vals[CP_IDX_Baudrate].u32  = (UNUM32)measured_baud;
      }
      cll->early_kline_count = 0;
      for (unsigned long e = 0; e < early_got && cll->early_kline_count < DPDU_MAX_EARLY_KLINE_RX; ++e) {
        if (early_msgs[e].DataSize > 0UL && early_msgs[e].DataSize <= 300UL &&
            (early_msgs[e].RxStatus & TX_MSG_TYPE) == 0UL) {
          KlineBufferedFrame *bf = &cll->early_kline_rx[cll->early_kline_count++];
          bf->len          = (uint16_t)early_msgs[e].DataSize;
          bf->timestamp_us = early_msgs[e].Timestamp ? early_msgs[e].Timestamp : ts;
          memcpy(bf->data, early_msgs[e].Data, bf->len);
        }
      }
      LeaveCriticalSection(&cll->cs);
      ev1 = alloc_result_event(hCop, pCoPTag, 0UL, PDU_ID_UNDEF, 0UL, ts, ts, kb_bytes, 2UL);
    } else {
      ev1 = alloc_error_event(hCop, pCoPTag, PDU_ERR_EVT_INIT_ERROR, 0UL);
    }
  } else {
    comm_ok = TRUE;
  }

  EnterCriticalSection(&cll->cs);
  if (comm_ok && cll->cll_status != PDU_CLLST_OFFLINE) {
    cll->cll_status = PDU_CLLST_COMM_STARTED;
  }
  record_cop_history_locked(cll, hCop, PDU_COPST_FINISHED, dpdu_now_us());
  for (int i = 0; i < DPDU_MAX_COPS_PER_CLL; ++i) {
    if (cll->cops[i].in_use && cll->cops[i].hCop == hCop) {
      free_cop_storage(&cll->cops[i]);
      break;
    }
  }
  LeaveCriticalSection(&cll->cs);

  ev2 = alloc_status_event(hCop, pCoPTag, PDU_COPST_FINISHED);
  if (ev1) push_cll_event(cll, ev1);
  if (ev2) push_cll_event(cll, ev2);
}

static BOOL find_paired_resp_id_locked(const DpduCll *cll, uint32_t req_id,
                                       uint32_t *out_resp_id, BOOL *out_resp_ext, uint8_t *out_ext_byte) {
  UNUM32 u;
  for (u = 0; u < cll->num_unique; ++u) {
    if (cll->unique_table[u].phys_req_id == req_id) {
      *out_resp_id  = cll->unique_table[u].resp_usdt_id;
      *out_resp_ext = ((cll->unique_table[u].resp_usdt_format & 0x02UL) != 0UL);
      *out_ext_byte = (uint8_t)(cll->unique_table[u].resp_usdt_ext_addr & 0xFFUL);
      return TRUE;
    }
  }
  *out_resp_id  = (req_id == 0x7DFUL) ? 0x7E8UL : (req_id + 8UL);
  *out_resp_ext = FALSE;
  *out_ext_byte = 0U;
  return FALSE;
}

static long j2534_write_one_can(DpduPhysBusKind bus_kind, const uint8_t *id4,
                                const uint8_t *payload, UNUM32 dlc,
                                unsigned long tx_flags, unsigned long timeout_ms,
                                BOOL *out_is_virtual) {
  SharedBusChannel *sb;
  PASSTHRU_MSG msg;
  unsigned long one = 1UL;
  long rc;

  EnterCriticalSection(&g_j2534_cs);
  sb = &g_shared_buses[(int)bus_kind];
  if (!sb->open) {
    LeaveCriticalSection(&g_j2534_cs);
    if (out_is_virtual) *out_is_virtual = FALSE;
    return ERR_CHANNEL_IN_USE;
  }
  if (sb->is_virtual) {
    LeaveCriticalSection(&g_j2534_cs);
    if (out_is_virtual) *out_is_virtual = TRUE;
    return STATUS_NOERROR;
  }
  if (out_is_virtual) *out_is_virtual = FALSE;
  if (!g_pt.devOpen) {
    LeaveCriticalSection(&g_j2534_cs);
    return ERR_DEVICE_NOT_CONNECTED;
  }

  memset(&msg, 0, sizeof(msg));
  msg.ProtocolID = sb->j2534_proto;
  msg.TxFlags    = tx_flags;
  msg.DataSize   = 4UL + dlc;
  memcpy(msg.Data, id4, 4U);
  if (payload && dlc > 0UL) {
    memcpy(msg.Data + 4U, payload, dlc);
  }
  rc = g_pt.WriteMsgs(sb->channel_id, &msg, &one, timeout_ms);
  LeaveCriticalSection(&g_j2534_cs);
  return (rc == STATUS_NOERROR && one == 1UL) ? STATUS_NOERROR : ((rc != STATUS_NOERROR) ? rc : ERR_TIMEOUT);
}

static void execute_can_sendrecv_tx(DpduCll *cll, int cop_slot) {
  DpduPhysBusKind bus_kind;
  BOOL is_raw, is_swcan_hv, pad_frames, has_ext, is_29bit, is_virtual = FALSE;
  uint8_t filler_byte = 0x00U;
  uint32_t tx_flags_pdu, can_id;
  unsigned long pt_tx_flags = 0UL;
  UNUM32 hCop, tx_len, bs_timeout_ms;
  SNUM32 num_recv;
  void *pCoPTag;
  uint8_t *tx_copy = NULL;
  long tx_rc = STATUS_NOERROR;

  EnterCriticalSection(&cll->cs);
  {
    DpduCop *cop = &cll->cops[cop_slot];
    if (!cop->in_use || cop->cancel_requested) {
      LeaveCriticalSection(&cll->cs);
      return;
    }
    bus_kind      = cll->bus_kind;
    is_raw        = cll->is_raw_can;
    hCop          = cop->hCop;
    pCoPTag       = cop->pCoPTag;
    tx_flags_pdu  = cop->tx_flags;
    num_recv      = cop->num_recv_cycles;
    tx_len        = cop->tx_len;
    is_swcan_hv   = (bus_kind == DPDU_PHYS_SWCAN) &&
                    (cop->eff_params.vals[CP_IDX_SwCan_HighVoltage].u32 != 0UL);
    pad_frames    = ((tx_flags_pdu & PDU_FLG_CAN_PAD_OR_USDT) != 0UL) ||
                    (cop->eff_params.vals[CP_IDX_CanFillerByteHandling].u32 != 0UL);
    filler_byte   = (uint8_t)(cop->eff_params.vals[CP_IDX_CanFillerByte].u32 & 0xFFUL);
    bs_timeout_ms = cop->eff_params.vals[CP_IDX_Bs].u32 / 1000UL;
    if (bs_timeout_ms < 250UL) bs_timeout_ms = 1000UL;
    if (tx_len > 0UL && cop->tx_data) {
      tx_copy = (uint8_t *)malloc(tx_len);
      if (tx_copy) memcpy(tx_copy, cop->tx_data, tx_len);
    }
  }
  LeaveCriticalSection(&cll->cs);

  if (!tx_copy || tx_len < 4UL) {
    free(tx_copy);
    tx_rc = ERR_INVALID_MSG;
  } else {
    can_id   = ((uint32_t)tx_copy[0] << 24) | ((uint32_t)tx_copy[1] << 16) |
               ((uint32_t)tx_copy[2] << 8)  | (uint32_t)tx_copy[3];
    is_29bit = ((tx_flags_pdu & PDU_FLG_CAN_29BIT_ID) != 0UL) || (can_id > 0x7FFUL);
    has_ext  = ((tx_flags_pdu & PDU_FLG_EXT_ADDR) != 0UL);
    if (is_29bit)    pt_tx_flags |= CAN_29BIT_ID;
    if (is_swcan_hv) pt_tx_flags |= SW_CAN_HV_TX;

    if (is_raw) {
      uint8_t wire[8] = {filler_byte, filler_byte, filler_byte, filler_byte,
                         filler_byte, filler_byte, filler_byte, filler_byte};
      UNUM32 dlc = (tx_len > 12UL) ? 8UL : (tx_len - 4UL);
      if (dlc > 0UL) memcpy(wire, tx_copy + 4U, dlc);
      if (pad_frames && !is_swcan_hv && dlc > 0UL && dlc < 8UL) {
        dlc = 8UL;
      }
      tx_rc = j2534_write_one_can(bus_kind, tx_copy, wire, dlc, pt_tx_flags, 120UL, &is_virtual);
    } else {
      /* Software ISO 15765-2 (ISO-TP) TX */
      UNUM32 hdr_off = has_ext ? 5UL : 4UL;
      uint8_t ext_b  = has_ext && (tx_len >= 5UL) ? tx_copy[4] : 0U;
      if (tx_len <= hdr_off) {
        tx_rc = ERR_INVALID_MSG;
      } else {
        const uint8_t *pl = tx_copy + hdr_off;
        UNUM32 pl_len     = tx_len - hdr_off;
        UNUM32 max_sf     = has_ext ? 6UL : 7UL;

        if (pl_len > DPDU_ISOTP_MAX_PAYLOAD) {
          /* Classic ISO 15765-2 12-bit FF_DL max payload is 4095 bytes */
          tx_rc = ERR_INVALID_MSG;
        } else if (pl_len <= max_sf) {
          /* Single Frame (SF) */
          uint8_t wire[8];
          UNUM32 pos = 0;
          memset(wire, filler_byte, sizeof(wire));
          if (has_ext) wire[pos++] = ext_b;
          wire[pos++] = (uint8_t)(pl_len & 0x0FUL);
          memcpy(&wire[pos], pl, pl_len);
          pos += pl_len;
          tx_rc = j2534_write_one_can(bus_kind, tx_copy, wire, pad_frames ? 8UL : pos,
                                      pt_tx_flags, 120UL, &is_virtual);
        } else {
          /* Multi-Frame (FF -> ECU FC -> CF...) */
          uint32_t resp_id = 0;
          BOOL resp_ext    = FALSE;
          uint8_t resp_eb  = 0;
          uint8_t wire[8];
          UNUM32 sent = 0, pos = 0;
          uint8_t sn = 1U;

          EnterCriticalSection(&cll->cs);
          (void)find_paired_resp_id_locked(cll, can_id, &resp_id, &resp_ext, &resp_eb);
          LeaveCriticalSection(&cll->cs);

          g_tx_fc_waiter.bus_kind    = bus_kind;
          g_tx_fc_waiter.resp_can_id = resp_id;
          g_tx_fc_waiter.has_ext     = resp_ext;
          g_tx_fc_waiter.ext_addr    = resp_eb;
          g_tx_fc_waiter.got_fc      = FALSE;
          g_tx_fc_waiter.waiting     = TRUE;

          memset(wire, filler_byte, sizeof(wire));
          if (has_ext) wire[pos++] = ext_b;
          wire[pos++] = (uint8_t)(0x10U | ((pl_len >> 8) & 0x0FU));
          wire[pos++] = (uint8_t)(pl_len & 0xFFU);
          sent = 8UL - pos;
          memcpy(&wire[pos], pl, sent);

          tx_rc = j2534_write_one_can(bus_kind, tx_copy, wire, 8UL, pt_tx_flags, 120UL, &is_virtual);
          if (tx_rc == STATUS_NOERROR && !is_virtual) {
            uint8_t block_rem = 0;
            uint8_t stmin_ms  = 0;
            BOOL need_fc      = TRUE;
            int wait_frames   = 0;

            while (sent < pl_len && tx_rc == STATUS_NOERROR) {
              if (need_fc) {
                double dl = dpdu_now_ms() + (double)bs_timeout_ms;
                while (!g_tx_fc_waiter.got_fc && dpdu_now_ms() < dl && !g_pump_stop) {
                  poll_all_j2534_rx_once();
                  if (!g_tx_fc_waiter.got_fc) Sleep(1);
                }
                if (!g_tx_fc_waiter.got_fc) {
                  tx_rc = ERR_TIMEOUT;
                  break;
                }
                g_tx_fc_waiter.got_fc = FALSE;
                if (g_tx_fc_waiter.fs == 1U) { /* WAIT */
                  if (++wait_frames > 16) { tx_rc = ERR_TIMEOUT; break; }
                  continue;
                }
                if (g_tx_fc_waiter.fs != 0U) { /* OVFLW / invalid */
                  tx_rc = ERR_FAILED;
                  break;
                }
                block_rem = g_tx_fc_waiter.bs; /* 0 = unlimited */
                if (g_tx_fc_waiter.stmin <= 0x7FU) {
                  stmin_ms = g_tx_fc_waiter.stmin;
                } else if (g_tx_fc_waiter.stmin >= 0xF1U && g_tx_fc_waiter.stmin <= 0xF9U) {
                  stmin_ms = 1U;
                } else {
                  stmin_ms = 0U;
                }
                need_fc = FALSE;
              }

              if (stmin_ms > 0U) Sleep(stmin_ms);

              memset(wire, filler_byte, sizeof(wire));
              pos = 0;
              if (has_ext) wire[pos++] = ext_b;
              wire[pos++] = (uint8_t)(0x20U | (sn & 0x0FU));
              sn = (uint8_t)((sn + 1U) & 0x0FU);
              {
                UNUM32 chunk = 8UL - pos;
                if (chunk > (pl_len - sent)) chunk = pl_len - sent;
                memcpy(&wire[pos], pl + sent, chunk);
                pos  += chunk;
                sent += chunk;
              }
              tx_rc = j2534_write_one_can(bus_kind, tx_copy, wire,
                                          pad_frames ? 8UL : pos, pt_tx_flags, 120UL, &is_virtual);
              if (block_rem > 0U && sent < pl_len) {
                block_rem--;
                if (block_rem == 0U) need_fc = TRUE;
              }
            }
          }
          g_tx_fc_waiter.waiting = FALSE;
        }
      }
    }
  }

  /* Post TX indication / ERROR / FINISHED according to ISO 22900-2 & Tech2Win rules */
  {
    PDU_EVENT_ITEM *ev_res = NULL, *ev_err = NULL, *ev_fin = NULL;
    UNUM32 ts = dpdu_now_us();
    BOOL finish_now = FALSE;

    if (tx_rc == STATUS_NOERROR || is_swcan_hv) {
      /* On SW-CAN 12V HV Wakeup (TxFlag == 0), sleeping ECUs may not ACK the wakeup pulse;
       * post FINISHED cleanly with NO 0x08 TX-indication RESULT unless TxFlag has 0x40. */
      if (tx_rc == STATUS_NOERROR && (tx_flags_pdu & PDU_FLG_CAN_PAD_OR_USDT) != 0UL && tx_copy) {
        ev_res = alloc_result_event(hCop, pCoPTag, PDU_FLG_TX_INDICATION,
                                    PDU_ID_UNDEF, 0UL, ts, ts, tx_copy, 4UL);
      }
      if (num_recv == 0) {
        finish_now = TRUE;
      }
    } else {
      ev_err     = alloc_error_event(hCop, pCoPTag, PDU_ERR_EVT_TX_ERROR, 0UL);
      finish_now = TRUE;
    }

    EnterCriticalSection(&cll->cs);
    if (cll->cops[cop_slot].in_use && cll->cops[cop_slot].hCop == hCop) {
      DpduCop *cop = &cll->cops[cop_slot];
      cop->needs_worker_tx = FALSE;
      if (cop->cancel_requested) {
        cop->status    = PDU_COPST_CANCELLED;
        cop->status_ts = ts;
        record_cop_history_locked(cll, hCop, PDU_COPST_CANCELLED, ts);
        ev_fin = alloc_status_event(hCop, pCoPTag, PDU_COPST_CANCELLED);
        free_cop_storage(cop);
      } else if (finish_now) {
        cop->status    = PDU_COPST_FINISHED;
        cop->status_ts = ts;
        record_cop_history_locked(cll, hCop, PDU_COPST_FINISHED, ts);
        ev_fin = alloc_status_event(hCop, pCoPTag, PDU_COPST_FINISHED);
        free_cop_storage(cop);
      } else {
        double wait_ms = (cop->timeout_ms > 0UL) ? (double)cop->timeout_ms : 1000.0;
        cop->rx_deadline_ms = (cop->num_recv_cycles > 0) ? (dpdu_now_ms() + wait_ms) : 0.0;
      }
    }
    LeaveCriticalSection(&cll->cs);

    if (ev_res) push_cll_event(cll, ev_res);
    if (ev_err) push_cll_event(cll, ev_err);
    if (ev_fin) push_cll_event(cll, ev_fin);
  }

  free(tx_copy);
}

static void execute_kline_sendrecv_tx(DpduCll *cll, int cop_slot) {
  UNUM32 hCop = 0, tx_len = 0, p2_ms = 500;
  SNUM32 num_send = 0, num_recv = 0;
  uint32_t tx_flags_pdu = 0;
  BOOL is_tag2 = FALSE;
  void *pCoPTag = NULL;
  uint8_t *tx_copy = NULL;
  long tx_rc = STATUS_NOERROR;

  EnterCriticalSection(&cll->cs);
  {
    DpduCop *cop = &cll->cops[cop_slot];
    if (!cop->in_use || cop->cancel_requested) {
      LeaveCriticalSection(&cll->cs);
      return;
    }
    hCop         = cop->hCop;
    pCoPTag      = cop->pCoPTag;
    num_send     = cop->num_send_cycles;
    num_recv     = cop->num_recv_cycles;
    tx_flags_pdu = cop->tx_flags;
    is_tag2      = cop->is_tag2;
    tx_len       = cop->tx_len;
    p2_ms        = (cop->timeout_ms > 0UL)
                       ? cop->timeout_ms
                       : (cop->eff_params.vals[CP_IDX_P2Max].u32 / 1000UL);
    if (p2_ms < 100UL) p2_ms = 350UL;
    if (num_send > 0 && tx_len > 0UL && cop->tx_data) {
      tx_copy = (uint8_t *)malloc(tx_len);
      if (tx_copy) memcpy(tx_copy, cop->tx_data, tx_len);
    }
  }
  LeaveCriticalSection(&cll->cs);

  if (num_send > 0 && tx_copy && tx_len > 0UL) {
    PASSTHRU_MSG msg;
    unsigned long one = 1UL;
    memset(&msg, 0, sizeof(msg));
    EnterCriticalSection(&g_j2534_cs);
    if (g_shared_buses[DPDU_PHYS_KLINE].open && g_pt.devOpen) {
      msg.ProtocolID = g_shared_buses[DPDU_PHYS_KLINE].j2534_proto;
      msg.DataSize   = (tx_len <= sizeof(msg.Data)) ? tx_len : (UNUM32)sizeof(msg.Data);
      memcpy(msg.Data, tx_copy, msg.DataSize);
      tx_rc = g_pt.WriteMsgs(g_shared_buses[DPDU_PHYS_KLINE].channel_id, &msg, &one, 300UL);
    } else {
      tx_rc = ERR_DEVICE_NOT_CONNECTED;
    }
    LeaveCriticalSection(&g_j2534_cs);
  }

  {
    PDU_EVENT_ITEM *ev1 = NULL, *ev2 = NULL;
    UNUM32 ts = dpdu_now_us();

    EnterCriticalSection(&cll->cs);
    if (cll->cops[cop_slot].in_use && cll->cops[cop_slot].hCop == hCop) {
      DpduCop *cop = &cll->cops[cop_slot];
      cop->needs_worker_tx = FALSE;

      if (tx_rc != STATUS_NOERROR) {
        if (is_tag2) {
          /* CRITICAL Tag-2 TesterPresent rule: NEVER emit ERROR, emit 0-byte RESULT! */
          ev1 = alloc_result_event(hCop, pCoPTag, 0UL, PDU_ID_UNDEF, 0UL, ts, ts, NULL, 0UL);
          cop->emitted_result = TRUE;
        } else {
          ev1 = alloc_error_event(hCop, pCoPTag, PDU_ERR_EVT_TX_ERROR, 0UL);
        }
        cop->status    = PDU_COPST_FINISHED;
        cop->status_ts = ts;
        record_cop_history_locked(cll, hCop, PDU_COPST_FINISHED, ts);
        ev2 = alloc_status_event(hCop, pCoPTag, PDU_COPST_FINISHED);
        free_cop_storage(cop);
      } else {
        if ((tx_flags_pdu & PDU_FLG_CAN_PAD_OR_USDT) != 0UL) {
          ev1 = alloc_result_event(hCop, pCoPTag, PDU_FLG_TX_INDICATION,
                                   PDU_ID_UNDEF, 0UL, ts, ts, tx_copy, tx_len);
          cop->emitted_result = TRUE;
        }
        if (num_recv == 0) {
          if (is_tag2 && !cop->emitted_result && !ev1) {
            ev1 = alloc_result_event(hCop, pCoPTag, 0UL, PDU_ID_UNDEF, 0UL, ts, ts, NULL, 0UL);
            cop->emitted_result = TRUE;
          }
          cop->status    = PDU_COPST_FINISHED;
          cop->status_ts = ts;
          record_cop_history_locked(cll, hCop, PDU_COPST_FINISHED, ts);
          ev2 = alloc_status_event(hCop, pCoPTag, PDU_COPST_FINISHED);
          free_cop_storage(cop);
        } else if (num_recv > 0) {
          cop->rx_deadline_ms = dpdu_now_ms() + (double)p2_ms;
        } else if (num_recv == -2 && cop->timeout_ms > 0UL) {
          cop->rx_deadline_ms = dpdu_now_ms() + (double)cop->timeout_ms;
        } else {
          cop->rx_deadline_ms = 0.0; /* Permanent -1 / -2 monitor */
        }
      }
    }
    LeaveCriticalSection(&cll->cs);

    if (ev1) push_cll_event(cll, ev1);
    if (ev2) push_cll_event(cll, ev2);
  }

  free(tx_copy);
}

static void drain_early_kline_frames(DpduCll *cll) {
  KlineBufferedFrame local_frames[DPDU_MAX_EARLY_KLINE_RX];
  uint8_t count = 0, i;
  BOOL has_active_rx = FALSE;

  EnterCriticalSection(&cll->cs);
  if (cll->is_kline && cll->early_kline_count > 0U) {
    for (int s = 0; s < DPDU_MAX_COPS_PER_CLL; ++s) {
      if (cll->cops[s].in_use && cll->cops[s].status == PDU_COPST_EXECUTING &&
          !cll->cops[s].needs_worker_tx && cll->cops[s].num_recv_cycles != 0) {
        has_active_rx = TRUE;
        break;
      }
    }
    if (has_active_rx) {
      count = cll->early_kline_count;
      memcpy(local_frames, cll->early_kline_rx, count * sizeof(KlineBufferedFrame));
      cll->early_kline_count = 0;
    }
  }
  LeaveCriticalSection(&cll->cs);

  for (i = 0; i < count; ++i) {
    deliver_rx_pdu_to_cll(cll, 0UL, PDU_ID_UNDEF,
                          local_frames[i].timestamp_us, local_frames[i].timestamp_us,
                          local_frames[i].data, local_frames[i].len);
  }
}

static void check_cop_rx_timeouts(void) {
  double now = dpdu_now_ms();
  int c, s;

  for (c = 0; c < DPDU_MAX_CLLS; ++c) {
    DpduCll *cll = &g_clls[c];
    if (!cll->cs_inited || !cll->alive || cll->destroying) continue;
    if (cll->is_kline) {
      drain_early_kline_frames(cll);
    }

    for (s = 0; s < DPDU_MAX_COPS_PER_CLL; ++s) {
      PDU_EVENT_ITEM *ev1 = NULL, *ev2 = NULL;
      EnterCriticalSection(&cll->cs);
      if (cll->cops[s].in_use && cll->cops[s].status == PDU_COPST_EXECUTING &&
          !cll->cops[s].needs_worker_tx &&
          cll->cops[s].rx_deadline_ms > 0.0 && now >= cll->cops[s].rx_deadline_ms) {
        DpduCop *cop = &cll->cops[s];
        UNUM32 ts = dpdu_now_us();

        /* Never emit ERROR on silence for NumReceiveCycles == -1 / -2, or for Tag-2 TesterPresent! */
        if (cop->is_tag2) {
          if (!cop->emitted_result) {
            ev1 = alloc_result_event(cop->hCop, cop->pCoPTag, 0UL, PDU_ID_UNDEF, 0UL, ts, ts, NULL, 0UL);
            cop->emitted_result = TRUE;
          }
        } else if (cop->num_recv_cycles > 0 && cop->got_recv_count == 0) {
          ev1 = alloc_error_event(cop->hCop, cop->pCoPTag, PDU_ERR_EVT_RX_TIMEOUT, 0UL);
        }

        cop->status    = PDU_COPST_FINISHED;
        cop->status_ts = ts;
        record_cop_history_locked(cll, cop->hCop, PDU_COPST_FINISHED, ts);
        ev2 = alloc_status_event(cop->hCop, cop->pCoPTag, PDU_COPST_FINISHED);
        free_cop_storage(cop);
      }
      LeaveCriticalSection(&cll->cs);

      if (ev1) push_cll_event(cll, ev1);
      if (ev2) push_cll_event(cll, ev2);
    }
  }
}

static DWORD WINAPI dpdu_pump_thread_proc(LPVOID param) {
  (void)param;
  while (InterlockedCompareExchange(&g_pump_stop, 0, 0) == 0) {
    BOOL did_work = FALSE;
    int c, s;

    /* 1. Service queued STARTCOMM / SENDRECV TX work across all CLLs */
    for (c = 0; c < DPDU_MAX_CLLS; ++c) {
      DpduCll *cll = &g_clls[c];
      if (!cll->cs_inited || !cll->alive || cll->destroying) continue;

      for (s = 0; s < DPDU_MAX_COPS_PER_CLL; ++s) {
        BOOL has_work   = FALSE;
        BOOL is_start   = FALSE;
        BOOL is_kl      = FALSE;
        UNUM32 hCop     = 0;
        void *pCoPTag   = NULL;
        CpBank eff;
        uint8_t *sc_buf = NULL;
        UNUM32   sc_len = 0;

        EnterCriticalSection(&cll->cs);
        if (cll->cops[s].in_use && cll->cops[s].needs_worker_tx && !cll->cops[s].cancel_requested) {
          has_work = TRUE;
          is_kl    = cll->is_kline;
          is_start = (cll->cops[s].cop_type == PDU_COPT_STARTCOMM);
          if (is_start) {
            cll->cops[s].needs_worker_tx = FALSE;
            hCop    = cll->cops[s].hCop;
            pCoPTag = cll->cops[s].pCoPTag;
            eff     = cll->cops[s].eff_params;
            sc_len  = cll->cops[s].tx_len;
            if (sc_len > 0UL && cll->cops[s].tx_data) {
              sc_buf = (uint8_t *)malloc(sc_len);
              if (sc_buf) memcpy(sc_buf, cll->cops[s].tx_data, sc_len);
            }
          }
        }
        LeaveCriticalSection(&cll->cs);

        if (has_work) {
          did_work = TRUE;
          if (is_start) {
            execute_kline_startcomm(cll, hCop, pCoPTag, &eff, sc_buf, sc_len);
            free(sc_buf);
          } else if (is_kl) {
            execute_kline_sendrecv_tx(cll, s);
          } else {
            execute_can_sendrecv_tx(cll, s);
          }
        }
      }
    }

    /* 2. Poll J2534 RX across all open physical channels */
    poll_all_j2534_rx_once();

    /* 3. Service RX deadlines & buffered early K-Line RX frames */
    check_cop_rx_timeouts();

    if (!did_work && g_pump_wake_evt) {
      WaitForSingleObject(g_pump_wake_evt, 2UL);
    }
  }
  return 0;
}

static void start_pump_thread_locked(void) {
  if (g_pump_thread != NULL) return;
  InterlockedExchange(&g_pump_stop, 0);
  if (!g_pump_wake_evt) {
    g_pump_wake_evt = CreateEventA(NULL, FALSE, FALSE, NULL);
  }
  g_pump_thread = CreateThread(NULL, 0, dpdu_pump_thread_proc, NULL, 0, NULL);
}

static void stop_pump_thread_locked(void) {
  if (g_pump_thread) {
    HANDLE ht = g_pump_thread;
    g_pump_thread = NULL;
    InterlockedExchange(&g_pump_stop, 1);
    if (g_pump_wake_evt) SetEvent(g_pump_wake_evt);
    /* Leave g_api_cs while joining just in case pump thread touches anything */
    WaitForSingleObject(ht, 3000UL);
    CloseHandle(ht);
  }
  if (g_pump_wake_evt) {
    CloseHandle(g_pump_wake_evt);
    g_pump_wake_evt = NULL;
  }
}

/* ==========================================================================
 * DLL Entry Point
 * ========================================================================== */
static void ensure_global_locks_init(void) {
  int i;
  if (g_locks_inited) return;
  InitializeCriticalSection(&g_api_cs);
  InitializeCriticalSection(&g_j2534_cs);
  InitializeCriticalSection(&g_log_cs);
  for (i = 0; i < DPDU_MAX_CLLS; ++i) {
    memset(&g_clls[i], 0, sizeof(DpduCll));
    InitializeCriticalSection(&g_clls[i].cs);
    InitializeCriticalSection(&g_clls[i].cb_cs);
    g_clls[i].cs_inited  = TRUE;
    g_clls[i].generation = 1U;
  }
  QueryPerformanceFrequency(&g_qpc_freq);
  QueryPerformanceCounter(&g_qpc_t0);
  g_locks_inited = TRUE;
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
  if (fdwReason == DLL_PROCESS_ATTACH) {
    g_hSelfModule = hinstDLL;
    DisableThreadLibraryCalls(hinstDLL);
    ensure_global_locks_init();
  } else if (fdwReason == DLL_PROCESS_DETACH && lpvReserved == NULL) {
    if (g_constructed) {
      PDUDestruct();
    }
    if (g_locks_inited) {
      int i;
      for (i = 0; i < DPDU_MAX_CLLS; ++i) {
        if (g_clls[i].cs_inited) {
          DeleteCriticalSection(&g_clls[i].cs);
          DeleteCriticalSection(&g_clls[i].cb_cs);
          g_clls[i].cs_inited = FALSE;
        }
      }
      g_locks_inited = FALSE;
      DeleteCriticalSection(&g_log_cs);
      DeleteCriticalSection(&g_j2534_cs);
      DeleteCriticalSection(&g_api_cs);
    }
  }
  return TRUE;
}

/* ==========================================================================
 * 29 ISO 22900-2 v2.2.0 Exported Functions (__stdcall)
 * ========================================================================== */

T_PDU_ERROR __stdcall PDUConstruct(CHAR8 *pOptionStr, void *pAPITag) {
  ensure_global_locks_init();
  EnterCriticalSection(&g_api_cs);
  if (g_constructed) {
    LeaveCriticalSection(&g_api_cs);
    return PDU_ERR_SHARING_VIOLATION;
  }

  QueryPerformanceCounter(&g_qpc_t0);
  g_opt_j2534_dll[0] = '\0';
  if (pOptionStr && pOptionStr[0] != '\0') {
    const char * opt = strstr(pOptionStr, "J2534DLL=");
    if (opt) {
      const char *val = opt + 9;
      size_t n = 0;
      while (val[n] != '\0' && val[n] != ';' && n < (sizeof(g_opt_j2534_dll) - 1U)) {
        g_opt_j2534_dll[n] = val[n];
        n++;
      }
      g_opt_j2534_dll[n] = '\0';
    }
  }

  reload_gunkdongle_ini();
  g_api_tag        = pAPITag;
  g_mod_connected  = FALSE;
  g_mod_last_err   = PDU_ERR_EVT_NOERROR;
  g_mod_last_hcop  = PDU_HANDLE_UNDEF;
  g_mod_last_ts    = 0;
  g_mod_last_extra = 0;
  g_constructed    = TRUE;
  dpdu_log("PDUConstruct(opt=\"%s\", apiTag=%p)", pOptionStr ? pOptionStr : "", pAPITag);
  LeaveCriticalSection(&g_api_cs);
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUDestruct(void) {
  int i;
  if (!g_locks_inited) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  EnterCriticalSection(&g_api_cs);
  if (!g_constructed) {
    LeaveCriticalSection(&g_api_cs);
    return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  }
  LeaveCriticalSection(&g_api_cs);

  /* Cleanly tear down any open CLLs and module connection before freeing */
  for (i = 0; i < DPDU_MAX_CLLS; ++i) {
    if (g_clls[i].cs_inited && g_clls[i].alive) {
      (void)PDUDestroyComLogicalLink(DPDU_MOD_HANDLE, g_clls[i].hCll);
    }
  }
  if (g_mod_connected) {
    (void)PDUModuleDisconnect(DPDU_MOD_HANDLE);
  }

  EnterCriticalSection(&g_api_cs);
  stop_pump_thread_locked();
  EnterCriticalSection(&g_j2534_cs);
  unload_j2534_api_locked();
  LeaveCriticalSection(&g_j2534_cs);
  g_constructed       = FALSE;
  g_api_tag           = NULL;
  g_opt_j2534_dll[0]  = '\0';
  dpdu_log("PDUDestruct complete");
  LeaveCriticalSection(&g_api_cs);
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUGetModuleIds(PDU_MODULE_ITEM **ppModuleIdList) {
  char dll_path[MAX_PATH] = {0};
  BOOL driver_present;
  uint8_t *blk;
  PDU_MODULE_ITEM *item;
  PDU_MODULE_DATA *mdata;

  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (!ppModuleIdList) return PDU_ERR_INVALID_PARAMETERS;

  driver_present = g_mod_connected || resolve_j2534_dll_path(dll_path, sizeof(dll_path));

  blk = (uint8_t *)dpdu_alloc_item(PDU_IT_MODULE_ID, sizeof(PDU_MODULE_ITEM) + sizeof(PDU_MODULE_DATA));
  if (!blk) return PDU_ERR_FCT_FAILED;

  item  = (PDU_MODULE_ITEM *)blk;
  mdata = (PDU_MODULE_DATA *)(blk + sizeof(PDU_MODULE_ITEM));

  mdata->ModuleTypeId          = 1UL;
  mdata->hMod                  = DPDU_MOD_HANDLE;
  mdata->pVendorModuleName     = s_vendor_mod_name;
  mdata->pVendorAdditionalInfo = s_vendor_add_info;
  mdata->ModuleStatus          = driver_present ? PDU_MODST_AVAIL : PDU_MODST_NOT_AVAIL;

  item->ItemType    = PDU_IT_MODULE_ID;
  item->NumEntries  = 1UL;
  item->pModuleData = mdata;

  *ppModuleIdList = item;
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUModuleConnect(UNUM32 hMod) {
  long rc;
  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE && hMod != PDU_HANDLE_UNDEF) return PDU_ERR_INVALID_HANDLE;

  EnterCriticalSection(&g_api_cs);
  reload_gunkdongle_ini();
  if (g_mod_connected) {
    LeaveCriticalSection(&g_api_cs);
    return PDU_STATUS_NOERROR;
  }

  EnterCriticalSection(&g_j2534_cs);
  if (!load_j2534_api_locked()) {
    LeaveCriticalSection(&g_j2534_cs);
    LeaveCriticalSection(&g_api_cs);
    return PDU_ERR_COMM_PC_TO_VCI_FAILED;
  }
  rc = g_pt.Open(NULL, &g_pt.devId);
  if (rc != STATUS_NOERROR) {
    dpdu_log("PDUModuleConnect: PassThruOpen failed rc=0x%lX", rc);
    unload_j2534_api_locked();
    LeaveCriticalSection(&g_j2534_cs);
    LeaveCriticalSection(&g_api_cs);
    return PDU_ERR_COMM_PC_TO_VCI_FAILED;
  }
  g_pt.devOpen    = TRUE;
  g_mod_connected = TRUE;
  LeaveCriticalSection(&g_j2534_cs);

  start_pump_thread_locked();
  dpdu_log("PDUModuleConnect(hMod=1) -> devId=%lu", g_pt.devId);
  LeaveCriticalSection(&g_api_cs);
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUModuleDisconnect(UNUM32 hMod) {
  int i;
  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE && hMod != PDU_HANDLE_UNDEF) return PDU_ERR_INVALID_HANDLE;

  for (i = 0; i < DPDU_MAX_CLLS; ++i) {
    if (g_clls[i].cs_inited && g_clls[i].alive) {
      (void)PDUDestroyComLogicalLink(DPDU_MOD_HANDLE, g_clls[i].hCll);
    }
  }

  EnterCriticalSection(&g_api_cs);
  stop_pump_thread_locked();
  EnterCriticalSection(&g_j2534_cs);
  g_mod_connected = FALSE;
  unload_j2534_api_locked();
  LeaveCriticalSection(&g_j2534_cs);
  dpdu_log("PDUModuleDisconnect(hMod=1)");
  LeaveCriticalSection(&g_api_cs);
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUGetVersion(UNUM32 hMod, PDU_VERSION_DATA *pVersionData) {
  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE) return PDU_ERR_INVALID_HANDLE;
  if (!pVersionData) return PDU_ERR_INVALID_PARAMETERS;

  memset(pVersionData, 0, sizeof(*pVersionData));
  pVersionData->MVCI_Part1StandardVersion = PDU_MVCI_PART1_STD_VERSION;
  pVersionData->MVCI_Part2StandardVersion = PDU_MVCI_PART2_STD_VERSION;
  pVersionData->HwSerialNumber            = 0x47554E4BUL;
  strncpy(pVersionData->HwName, "GunkDongle", sizeof(pVersionData->HwName) - 1U);
  pVersionData->HwVersion                 = GUNKDONGLE_DPDU_SW_VERSION;
  pVersionData->HwDate                    = GUNKDONGLE_DPDU_SW_DATE;
  pVersionData->HwInterface               = 0UL;
  strncpy(pVersionData->FwName, "GunkDong", sizeof(pVersionData->FwName) - 1U);
  pVersionData->FwVersion                 = GUNKDONGLE_DPDU_SW_VERSION;
  pVersionData->FwDate                    = GUNKDONGLE_DPDU_SW_DATE;
  strncpy(pVersionData->VendorName, "Sanderson Tech LLC", sizeof(pVersionData->VendorName) - 1U);
  strncpy(pVersionData->PDUApiSwName, "GunkDongleDPDU", sizeof(pVersionData->PDUApiSwName) - 1U);
  pVersionData->PDUApiSwVersion           = GUNKDONGLE_DPDU_SW_VERSION;
  pVersionData->PDUApiSwDate              = GUNKDONGLE_DPDU_SW_DATE;
  return PDU_STATUS_NOERROR;
}

static BOOL lookup_named_table(const NamedIdEntry *tbl, size_t count, const char *name, UNUM32 *out_id) {
  size_t i;
  for (i = 0; i < count; ++i) {
    if (_stricmp(tbl[i].name, name) == 0) {
      *out_id = tbl[i].id;
      return TRUE;
    }
  }
  return FALSE;
}

T_PDU_ERROR __stdcall PDUGetObjectId(T_PDU_OBJT pduObjectType, CHAR8 *pShortname, UNUM32 *pPduObjectId) {
  int i;
  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (!pShortname || !pPduObjectId || pShortname[0] == '\0') return PDU_ERR_INVALID_PARAMETERS;

  switch (pduObjectType) {
    case PDU_OBJT_BUSTYPE:
      if (lookup_named_table(kBusTypes, sizeof(kBusTypes) / sizeof(kBusTypes[0]), pShortname, pPduObjectId)) {
        return PDU_STATUS_NOERROR;
      }
      return PDU_ERR_ID_NOT_SUPPORTED;

    case PDU_OBJT_PROTOCOL:
      if (lookup_named_table(kProtocols, sizeof(kProtocols) / sizeof(kProtocols[0]), pShortname, pPduObjectId)) {
        return PDU_STATUS_NOERROR;
      }
      return PDU_ERR_ID_NOT_SUPPORTED;

    case PDU_OBJT_PINTYPE:
      if (lookup_named_table(kPinTypes, sizeof(kPinTypes) / sizeof(kPinTypes[0]), pShortname, pPduObjectId)) {
        return PDU_STATUS_NOERROR;
      }
      return PDU_ERR_ID_NOT_SUPPORTED;

    case PDU_OBJT_IO_CTRL:
      if (lookup_named_table(kIoCtls, sizeof(kIoCtls) / sizeof(kIoCtls[0]), pShortname, pPduObjectId)) {
        return PDU_STATUS_NOERROR;
      }
      return PDU_ERR_ID_NOT_SUPPORTED;

    case PDU_OBJT_COMPARAM:
      for (i = 0; i < CP_STATIC_COUNT; ++i) {
        if (_stricmp(kStaticComParams[i].name, pShortname) == 0) {
          *pPduObjectId = (UNUM32)(i + 1);
          return PDU_STATUS_NOERROR;
        }
      }
      /* Support vendor extension CP_* shortnames cleanly */
      if (_strnicmp(pShortname, "CP_", 3) == 0 && strlen(pShortname) < 63U) {
        EnterCriticalSection(&g_api_cs);
        for (i = 0; i < g_dyn_cp_count; ++i) {
          if (_stricmp(g_dyn_cp_names[i], pShortname) == 0) {
            *pPduObjectId = (UNUM32)(CP_STATIC_COUNT + i + 1);
            LeaveCriticalSection(&g_api_cs);
            return PDU_STATUS_NOERROR;
          }
        }
        if (g_dyn_cp_count < DPDU_DYNAMIC_CP_MAX) {
          strncpy(g_dyn_cp_names[g_dyn_cp_count], pShortname, 63U);
          g_dyn_cp_names[g_dyn_cp_count][63] = '\0';
          *pPduObjectId = (UNUM32)(CP_STATIC_COUNT + g_dyn_cp_count + 1);
          g_dyn_cp_count++;
          LeaveCriticalSection(&g_api_cs);
          return PDU_STATUS_NOERROR;
        }
        LeaveCriticalSection(&g_api_cs);
      }
      return PDU_ERR_ID_NOT_SUPPORTED;

    default:
      return PDU_ERR_INVALID_PARAMETERS;
  }
}

static void classify_rsc(const PDU_RSC_DATA *rsc, UNUM32 resourceId,
                         DpduPhysBusKind *out_kind, UNUM32 *out_bus_id, UNUM32 *out_proto_id,
                         BOOL *out_raw_can, BOOL *out_isotp_can, BOOL *out_kline, BOOL *out_kw81_82,
                         uint8_t *out_pin_mask) {
  UNUM32 bus_id   = rsc ? rsc->BusTypeId  : OBJ_BUS_ISO_11898_2_DWCAN;
  UNUM32 proto_id = rsc ? rsc->ProtocolId : OBJ_PROTO_ISO_15765_3_ON_15765_2;
  BOOL has_pin1 = FALSE, has_pin3 = FALSE, has_pin6 = FALSE, has_pin7 = FALSE, has_pin8 = FALSE;

  if (!rsc && resourceId != PDU_ID_UNDEF) {
    if (resourceId == 2UL)      { bus_id = OBJ_BUS_SAE_J2411_SWCAN;  has_pin1 = TRUE; }
    else if (resourceId == 3UL) { bus_id = OBJ_BUS_ISO_11898_2_DWCAN; has_pin3 = TRUE; }
    else if (resourceId == 4UL) { bus_id = OBJ_BUS_ISO_14230_1_UART; proto_id = OBJ_PROTO_ISO_14230_3_ON_14230_2; has_pin7 = TRUE; }
    else if (resourceId == 5UL) { bus_id = OBJ_BUS_ISO_14230_1_UART; proto_id = OBJ_PROTO_ISO_14230_3_ON_14230_2; has_pin8 = TRUE; }
    else                        { bus_id = OBJ_BUS_ISO_11898_2_DWCAN; has_pin6 = TRUE; }
  } else if (rsc && rsc->pDLCPinData) {
    UNUM32 i;
    for (i = 0; i < rsc->NumPinData; ++i) {
      UNUM32 p = rsc->pDLCPinData[i].DLCPinNumber;
      if (p == 1UL)                  has_pin1 = TRUE;
      if (p == 3UL || p == 11UL)     has_pin3 = TRUE;
      if (p == 6UL || p == 14UL)     has_pin6 = TRUE;
      if (p == 7UL)                  has_pin7 = TRUE;
      if (p == 8UL)                  has_pin8 = TRUE;
    }
  }

  *out_bus_id    = bus_id;
  *out_proto_id  = proto_id;
  *out_raw_can   = FALSE;
  *out_isotp_can = FALSE;
  *out_kline     = FALSE;
  *out_kw81_82   = FALSE;
  *out_pin_mask  = (uint8_t)((has_pin7 ? 0x01U : 0U) | (has_pin8 ? 0x02U : 0U));

  if (bus_id == OBJ_BUS_ISO_14230_1_UART || bus_id == OBJ_BUS_ISO_9141_2_UART ||
      bus_id == OBJ_BUS_GM_UART ||
      proto_id == OBJ_PROTO_ISO_14230_3_ON_14230_2 ||
      proto_id == OBJ_PROTO_ISO_15031_5_ON_9141_2 ||
      proto_id == OBJ_PROTO_SAE_J2190_ON_9141_2 ||
      proto_id == OBJ_PROTO_KW81 || proto_id == OBJ_PROTO_KW82 || proto_id == OBJ_PROTO_KW08 ||
      proto_id == OBJ_PROTO_ISO_9141_2_RAW || proto_id == OBJ_PROTO_ISO_14230_2_RAW ||
      has_pin7 || has_pin8) {
    *out_kind    = DPDU_PHYS_KLINE;
    *out_kline   = TRUE;
    *out_kw81_82 = (proto_id == OBJ_PROTO_KW81 || proto_id == OBJ_PROTO_KW82 || proto_id == OBJ_PROTO_KW08);
    if (*out_pin_mask == 0U) *out_pin_mask = 0x01U; /* Default Pin 7 */
    return;
  }

  if (bus_id == OBJ_BUS_SAE_J2411_SWCAN || has_pin1) {
    *out_kind = DPDU_PHYS_SWCAN;
  } else if (has_pin3 && !has_pin6) {
    *out_kind = DPDU_PHYS_MSCAN;
  } else if (bus_id == OBJ_BUS_ISO_11898_2_DWCAN || bus_id == OBJ_BUS_ISO_11898_3_FTCAN ||
             bus_id == OBJ_BUS_ISO_11992_1_CAN || has_pin6) {
    *out_kind = DPDU_PHYS_HSCAN;
  } else {
    *out_kind = DPDU_PHYS_VIRTUAL_OTHER;
  }

  if (*out_kind == DPDU_PHYS_HSCAN || *out_kind == DPDU_PHYS_SWCAN || *out_kind == DPDU_PHYS_MSCAN) {
    uint32_t raw_hint = 0;
    (void)raw_hint;
    if (proto_id == OBJ_PROTO_ISO_11898_RAW) {
      *out_raw_can = TRUE;
    } else {
      *out_isotp_can = TRUE;
    }
  }
}

T_PDU_ERROR __stdcall PDUCreateComLogicalLink(UNUM32 hMod, PDU_RSC_DATA *pRscData, UNUM32 resourceId,
                                              void *pCllTag, UNUM32 *phCLL, PDU_FLAG_DATA *pCllCreateFlag) {
  int slot = -1, i;
  DpduCll *cll;
  DpduPhysBusKind kind;
  UNUM32 bus_id, proto_id;
  BOOL is_raw, is_isotp, is_kl, is_kw;
  uint8_t pin_mask;
  uint32_t create_flgs;

  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE) return PDU_ERR_INVALID_HANDLE;
  if (!g_mod_connected) return PDU_ERR_MODULE_NOT_CONNECTED;
  if (!phCLL || (!pRscData && resourceId == PDU_ID_UNDEF)) return PDU_ERR_INVALID_PARAMETERS;

  reload_gunkdongle_ini();
  classify_rsc(pRscData, resourceId, &kind, &bus_id, &proto_id,
               &is_raw, &is_isotp, &is_kl, &is_kw, &pin_mask);
  create_flgs = parse_be_flags(pCllCreateFlag);
  (void)create_flgs;

  EnterCriticalSection(&g_api_cs);
  for (i = 0; i < DPDU_MAX_CLLS; ++i) {
    if (g_clls[i].cs_inited && !g_clls[i].alive) {
      slot = i;
      break;
    }
  }
  if (slot < 0) {
    LeaveCriticalSection(&g_api_cs);
    return PDU_ERR_RESOURCE_BUSY;
  }

  cll = &g_clls[slot];
  EnterCriticalSection(&cll->cs);
  EnterCriticalSection(&cll->cb_cs);

  cll->generation = (uint16_t)((cll->generation >= 0x7FFEU) ? 1U : (cll->generation + 1U));
  cll->hCll       = ((UNUM32)cll->generation << 8) | (UNUM32)(slot + 1);
  cll->pCllTag    = pCllTag;
  cll->callback   = NULL;
  cll->destroying = FALSE;
  cll->alive      = TRUE;

  cll->bus_kind     = kind;
  cll->bus_type_id  = bus_id;
  cll->protocol_id  = proto_id;
  cll->is_raw_can   = is_raw;
  cll->is_isotp_can = is_isotp;
  cll->is_kline     = is_kl;
  cll->is_kw81_82   = is_kw;
  cll->req_pin_mask = pin_mask;

  if (is_kl) {
    int chosen_pin;
    if ((pin_mask & 0x03U) == 0x03U)      chosen_pin = g_ini.pin7and8;
    else if ((pin_mask & 0x02U) != 0U)    chosen_pin = g_ini.pin8;
    else                                  chosen_pin = g_ini.pin7;
    cll->kline_base_pins   = map_pin_choice_to_j1962(chosen_pin);
    cll->kline_active_pins = cll->kline_base_pins;
  } else {
    cll->kline_base_pins   = 0;
    cll->kline_active_pins = 0;
  }

  cll->cll_status        = PDU_CLLST_OFFLINE;
  cll->bus_attached      = FALSE;
  cll->resource_locked   = FALSE;
  init_default_cp_bank(&cll->working, kind);
  cll->active            = cll->working;

  memset(cll->filters, 0, sizeof(cll->filters));
  cll->num_unique = 0;
  memset(cll->unique_table, 0, sizeof(cll->unique_table));
  memset(cll->isotp_rx, 0, sizeof(cll->isotp_rx));
  cll->early_kline_count = 0;
  memset(cll->cops, 0, sizeof(cll->cops));
  cll->hist_wr = 0;
  memset(cll->cop_hist, 0, sizeof(cll->cop_hist));
  flush_cll_events_locked(cll);

  cll->last_err_code  = PDU_ERR_EVT_NOERROR;
  cll->last_err_hcop  = PDU_HANDLE_UNDEF;
  cll->last_err_ts    = 0;
  cll->last_err_extra = 0;

  *phCLL = cll->hCll;

  LeaveCriticalSection(&cll->cb_cs);
  LeaveCriticalSection(&cll->cs);
  LeaveCriticalSection(&g_api_cs);

  dpdu_log("PDUCreateComLogicalLink -> hCLL=0x%lX kind=%d proto=0x%lX raw=%d kl=%d",
           (unsigned long)*phCLL, (int)kind, (unsigned long)proto_id, (int)is_raw, (int)is_kl);
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUDestroyComLogicalLink(UNUM32 hMod, UNUM32 hCLL) {
  DpduCll *cll;
  BOOL was_attached = FALSE;
  DpduPhysBusKind kind = DPDU_PHYS_VIRTUAL_OTHER;
  int i;

  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE) return PDU_ERR_INVALID_HANDLE;

  EnterCriticalSection(&g_api_cs);
  cll = find_cll_by_handle(hCLL);
  if (!cll) {
    LeaveCriticalSection(&g_api_cs);
    return PDU_ERR_INVALID_HANDLE;
  }

  EnterCriticalSection(&cll->cs);
  cll->destroying = TRUE;
  LeaveCriticalSection(&cll->cs);

  /* Serialize with any in-flight callback and permanently silence future callbacks */
  EnterCriticalSection(&cll->cb_cs);
  cll->callback = NULL;
  LeaveCriticalSection(&cll->cb_cs);

  EnterCriticalSection(&cll->cs);
  was_attached           = cll->bus_attached;
  kind                   = cll->bus_kind;
  cll->bus_attached      = FALSE;
  cll->cll_status        = PDU_CLLST_OFFLINE;
  cll->resource_locked   = FALSE;
  for (i = 0; i < DPDU_MAX_COPS_PER_CLL; ++i) {
    if (cll->cops[i].in_use) {
      free_cop_storage(&cll->cops[i]);
    }
  }
  flush_cll_events_locked(cll);
  cll->alive      = FALSE;
  cll->destroying = FALSE;
  cll->hCll       = 0UL;
  LeaveCriticalSection(&cll->cs);
  LeaveCriticalSection(&g_api_cs);

  if (was_attached) {
    detach_physical_bus_j2534(kind);
  }
  dpdu_log("PDUDestroyComLogicalLink(hCLL=0x%lX)", (unsigned long)hCLL);
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUConnect(UNUM32 hMod, UNUM32 hCLL) {
  DpduCll *cll;
  DpduPhysBusKind kind;
  uint32_t baud, kpins;
  unsigned long kproto = ISO14230_PS;
  BOOL already_attached;
  T_PDU_ERROR attach_rc = PDU_STATUS_NOERROR;
  PDU_EVENT_ITEM *ev;

  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE) return PDU_ERR_INVALID_HANDLE;

  cll = find_cll_by_handle(hCLL);
  if (!cll) return PDU_ERR_INVALID_HANDLE;

  EnterCriticalSection(&cll->cs);
  /* Commit working -> active ComParams at PDUConnect */
  cll->active      = cll->working;
  kind             = cll->bus_kind;
  baud             = cll->active.vals[CP_IDX_Baudrate].u32;
  already_attached = cll->bus_attached;
  kpins            = cll->kline_base_pins;
  if (cll->is_kline) {
    if (cll->is_kw81_82 || cll->protocol_id == OBJ_PROTO_ISO_15031_5_ON_9141_2 ||
        cll->protocol_id == OBJ_PROTO_SAE_J2190_ON_9141_2 ||
        cll->protocol_id == OBJ_PROTO_ISO_9141_2_RAW) {
      kproto = ISO9141_PS;
    } else {
      kproto = ISO14230_PS;
    }
  }
  LeaveCriticalSection(&cll->cs);

  if (!already_attached) {
    attach_rc = attach_physical_bus_j2534(kind, baud, kproto, kpins);
    if (attach_rc != PDU_STATUS_NOERROR) {
      return attach_rc;
    }
  }

  EnterCriticalSection(&cll->cs);
  cll->bus_attached = TRUE;
  if (cll->cll_status == PDU_CLLST_OFFLINE) {
    cll->cll_status = PDU_CLLST_ONLINE;
  }
  LeaveCriticalSection(&cll->cs);

  ev = alloc_status_event(PDU_HANDLE_UNDEF, NULL, PDU_CLLST_ONLINE);
  push_cll_event(cll, ev);
  if (g_pump_wake_evt) SetEvent(g_pump_wake_evt);
  dpdu_log("PDUConnect(hCLL=0x%lX) -> ONLINE", (unsigned long)hCLL);
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUDisconnect(UNUM32 hMod, UNUM32 hCLL) {
  DpduCll *cll;
  BOOL was_attached = FALSE;
  DpduPhysBusKind kind;
  PDU_EVENT_ITEM *ev;
  int i;

  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE) return PDU_ERR_INVALID_HANDLE;

  cll = find_cll_by_handle(hCLL);
  if (!cll) return PDU_ERR_INVALID_HANDLE;

  EnterCriticalSection(&cll->cs);
  was_attached      = cll->bus_attached;
  kind              = cll->bus_kind;
  cll->bus_attached = FALSE;
  cll->cll_status   = PDU_CLLST_OFFLINE;
  for (i = 0; i < DPDU_MAX_COPS_PER_CLL; ++i) {
    if (cll->cops[i].in_use) {
      record_cop_history_locked(cll, cll->cops[i].hCop, PDU_COPST_CANCELLED, dpdu_now_us());
      free_cop_storage(&cll->cops[i]);
    }
  }
  LeaveCriticalSection(&cll->cs);

  if (was_attached) {
    detach_physical_bus_j2534(kind);
  }

  /* Always post OFFLINE 0x8050 even if CLL was already disconnected */
  ev = alloc_status_event(PDU_HANDLE_UNDEF, NULL, PDU_CLLST_OFFLINE);
  push_cll_event(cll, ev);
  dpdu_log("PDUDisconnect(hCLL=0x%lX) -> OFFLINE", (unsigned long)hCLL);
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDURegisterEventCallback(UNUM32 hMod, UNUM32 hCLL,
                                               FPT_PDU_CALLBACK EventCallbackFunction) {
  DpduCll *cll;
  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE) return PDU_ERR_INVALID_HANDLE;
  if (hCLL == PDU_HANDLE_UNDEF) {
    /* Optional module-level callback registration */
    return PDU_STATUS_NOERROR;
  }

  cll = find_cll_by_handle(hCLL);
  if (!cll) return PDU_ERR_INVALID_HANDLE;

  EnterCriticalSection(&cll->cb_cs);
  if (cll->alive && !cll->destroying) {
    cll->callback = EventCallbackFunction;
  }
  LeaveCriticalSection(&cll->cb_cs);
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUSetComParam(UNUM32 hMod, UNUM32 hCLL, PDU_PARAM_ITEM *pParamItem) {
  DpduCll *cll;
  T_PDU_PT exp_type;
  T_PDU_PC exp_class;
  UNUM32 idx;

  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE) return PDU_ERR_INVALID_HANDLE;
  if (!pParamItem || !pParamItem->pComParamData) return PDU_ERR_INVALID_PARAMETERS;

  cll = find_cll_by_handle(hCLL);
  if (!cll) return PDU_ERR_INVALID_HANDLE;
  if (!get_cp_meta(pParamItem->ComParamId, &exp_type, &exp_class)) {
    return PDU_ERR_COMPARAM_NOT_SUPPORTED;
  }

  idx = pParamItem->ComParamId - 1UL;
  EnterCriticalSection(&cll->cs);
  switch (pParamItem->ComParamDataType) {
    case PDU_PT_UNUM8:
    case PDU_PT_SNUM8:
      cll->working.vals[idx].u32 = *(const UNUM8 *)pParamItem->pComParamData;
      break;
    case PDU_PT_UNUM16:
    case PDU_PT_SNUM16:
      cll->working.vals[idx].u32 = *(const UNUM16 *)pParamItem->pComParamData;
      break;
    case PDU_PT_UNUM32:
    case PDU_PT_SNUM32:
      cll->working.vals[idx].u32 = *(const UNUM32 *)pParamItem->pComParamData;
      break;
    case PDU_PT_BYTEFIELD: {
      const PDU_PARAM_BYTEFIELD_DATA *bf = (const PDU_PARAM_BYTEFIELD_DATA *)pParamItem->pComParamData;
      uint8_t n = (bf->ParamActLen > DPDU_BYTEFIELD_CAP) ? DPDU_BYTEFIELD_CAP : (uint8_t)bf->ParamActLen;
      cll->working.vals[idx].len = n;
      if (n > 0U && bf->pDataArray) {
        memcpy(cll->working.vals[idx].bytes, bf->pDataArray, n);
      }
      break;
    }
    case PDU_PT_STRUCTFIELD:
    case PDU_PT_LONGFIELD:
      break;
    default:
      LeaveCriticalSection(&cll->cs);
      return PDU_ERR_INVALID_PARAMETERS;
  }
  LeaveCriticalSection(&cll->cs);
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUGetComParam(UNUM32 hMod, UNUM32 hCLL, UNUM32 ParamId, PDU_PARAM_ITEM **ppParamItem) {
  DpduCll *cll;
  T_PDU_PT dtype;
  T_PDU_PC pclass;
  CpValue snap;
  uint8_t *blk;
  PDU_PARAM_ITEM *pi;

  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE) return PDU_ERR_INVALID_HANDLE;
  if (!ppParamItem) return PDU_ERR_INVALID_PARAMETERS;

  cll = find_cll_by_handle(hCLL);
  if (!cll) return PDU_ERR_INVALID_HANDLE;
  if (!get_cp_meta(ParamId, &dtype, &pclass)) return PDU_ERR_COMPARAM_NOT_SUPPORTED;

  EnterCriticalSection(&cll->cs);
  snap = cll->working.vals[ParamId - 1UL];
  LeaveCriticalSection(&cll->cs);

  if (dtype == PDU_PT_BYTEFIELD) {
    PDU_PARAM_BYTEFIELD_DATA *bf;
    uint8_t *arr;
    blk = (uint8_t *)dpdu_alloc_item(PDU_IT_PARAM,
                                     sizeof(PDU_PARAM_ITEM) + sizeof(PDU_PARAM_BYTEFIELD_DATA) + DPDU_BYTEFIELD_CAP);
    if (!blk) return PDU_ERR_FCT_FAILED;
    pi  = (PDU_PARAM_ITEM *)blk;
    bf  = (PDU_PARAM_BYTEFIELD_DATA *)(blk + sizeof(PDU_PARAM_ITEM));
    arr = blk + sizeof(PDU_PARAM_ITEM) + sizeof(PDU_PARAM_BYTEFIELD_DATA);
    memcpy(arr, snap.bytes, snap.len);
    bf->ParamMaxLen = DPDU_BYTEFIELD_CAP;
    bf->ParamActLen = snap.len;
    bf->pDataArray  = arr;
    pi->pComParamData = bf;
  } else if (dtype == PDU_PT_STRUCTFIELD) {
    PDU_PARAM_STRUCTFIELD_DATA *sf;
    uint8_t *arr;
    blk = (uint8_t *)dpdu_alloc_item(PDU_IT_PARAM,
                                     sizeof(PDU_PARAM_ITEM) + sizeof(PDU_PARAM_STRUCTFIELD_DATA) + 64U);
    if (!blk) return PDU_ERR_FCT_FAILED;
    pi  = (PDU_PARAM_ITEM *)blk;
    sf  = (PDU_PARAM_STRUCTFIELD_DATA *)(blk + sizeof(PDU_PARAM_ITEM));
    arr = blk + sizeof(PDU_PARAM_ITEM) + sizeof(PDU_PARAM_STRUCTFIELD_DATA);
    sf->ComParamStructType = PDU_CPST_SESSION_TIMING;
    sf->ParamMaxEntries    = 4UL;
    sf->ParamActEntries    = 0UL;
    sf->pStructArray       = arr;
    pi->pComParamData      = sf;
  } else {
    UNUM32 *pval;
    blk = (uint8_t *)dpdu_alloc_item(PDU_IT_PARAM, sizeof(PDU_PARAM_ITEM) + sizeof(UNUM32));
    if (!blk) return PDU_ERR_FCT_FAILED;
    pi   = (PDU_PARAM_ITEM *)blk;
    pval = (UNUM32 *)(blk + sizeof(PDU_PARAM_ITEM));
    *pval = snap.u32;
    pi->pComParamData = pval;
  }

  pi->ItemType         = PDU_IT_PARAM;
  pi->ComParamId       = ParamId;
  pi->ComParamDataType = dtype;
  pi->ComParamClass    = pclass;
  *ppParamItem         = pi;
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUSetUniqueRespIdTable(UNUM32 hMod, UNUM32 hCLL,
                                              PDU_UNIQUE_RESP_ID_TABLE_ITEM *pUniqueRespIdTable) {
  DpduCll *cll;
  UNUM32 i, p, count;

  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE) return PDU_ERR_INVALID_HANDLE;
  if (!pUniqueRespIdTable || pUniqueRespIdTable->ItemType != PDU_IT_UNIQUE_RESP_ID_TABLE) {
    return PDU_ERR_INVALID_PARAMETERS;
  }
  if (pUniqueRespIdTable->NumEntries > 0UL && !pUniqueRespIdTable->pUniqueData) {
    return PDU_ERR_INVALID_PARAMETERS;
  }

  cll = find_cll_by_handle(hCLL);
  if (!cll) return PDU_ERR_INVALID_HANDLE;

  count = pUniqueRespIdTable->NumEntries;
  if (count > DPDU_MAX_UNIQUE_ENTRIES) count = DPDU_MAX_UNIQUE_ENTRIES;

  EnterCriticalSection(&cll->cs);
  cll->num_unique = count;
  for (i = 0; i < count; ++i) {
    const PDU_ECU_UNIQUE_RESP_DATA *src = &pUniqueRespIdTable->pUniqueData[i];
    CanUniqueEntry *dst = &cll->unique_table[i];
    dst->unique_resp_id     = src->UniqueRespIdentifier;
    dst->phys_req_format    = 0x05UL;
    dst->phys_req_id        = 0x7E0UL;
    dst->phys_req_ext_addr  = 0UL;
    dst->resp_usdt_format   = 0x05UL;
    dst->resp_usdt_id       = 0xFFFFFFFFUL;
    dst->resp_usdt_ext_addr = 0UL;
    dst->resp_uudt_format   = 0x00UL;
    dst->resp_uudt_id       = 0xFFFFFFFFUL;
    dst->resp_uudt_ext_addr = 0UL;

    if (src->pParams) {
      for (p = 0; p < src->NumParamItems; ++p) {
        const PDU_PARAM_ITEM *pi = &src->pParams[p];
        UNUM32 val;
        if (!pi->pComParamData || pi->ComParamId == 0UL) continue;
        val = *(const UNUM32 *)pi->pComParamData;
        switch (pi->ComParamId - 1UL) {
          case CP_IDX_CanPhysReqFormat:   dst->phys_req_format    = val; break;
          case CP_IDX_CanPhysReqId:       dst->phys_req_id        = val; break;
          case CP_IDX_CanPhysReqExtAddr:  dst->phys_req_ext_addr  = val; break;
          case CP_IDX_CanRespUSDTFormat:  dst->resp_usdt_format   = val; break;
          case CP_IDX_CanRespUSDTId:      dst->resp_usdt_id       = val; break;
          case CP_IDX_CanRespUSDTExtAddr: dst->resp_usdt_ext_addr = val; break;
          case CP_IDX_CanRespUUDTFormat:  dst->resp_uudt_format   = val; break;
          case CP_IDX_CanRespUUDTId:      dst->resp_uudt_id       = val; break;
          case CP_IDX_CanRespUUDTExtAddr: dst->resp_uudt_ext_addr = val; break;
          default: break;
        }
      }
    }
  }
  LeaveCriticalSection(&cll->cs);
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUGetUniqueRespIdTable(UNUM32 hMod, UNUM32 hCLL,
                                              PDU_UNIQUE_RESP_ID_TABLE_ITEM **ppUniqueRespIdTable) {
  DpduCll *cll;
  UNUM32 count, i;
  size_t total_sz;
  uint8_t *blk;
  PDU_UNIQUE_RESP_ID_TABLE_ITEM *tbl;
  PDU_ECU_UNIQUE_RESP_DATA *rows;
  PDU_PARAM_ITEM *params;
  UNUM32 *vals;

  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE) return PDU_ERR_INVALID_HANDLE;
  if (!ppUniqueRespIdTable) return PDU_ERR_INVALID_PARAMETERS;

  cll = find_cll_by_handle(hCLL);
  if (!cll) return PDU_ERR_INVALID_HANDLE;

  EnterCriticalSection(&cll->cs);
  count = cll->num_unique;
  total_sz = sizeof(PDU_UNIQUE_RESP_ID_TABLE_ITEM) +
             count * (sizeof(PDU_ECU_UNIQUE_RESP_DATA) + 9U * sizeof(PDU_PARAM_ITEM) + 9U * sizeof(UNUM32));
  blk = (uint8_t *)dpdu_alloc_item(PDU_IT_UNIQUE_RESP_ID_TABLE, total_sz);
  if (!blk) {
    LeaveCriticalSection(&cll->cs);
    return PDU_ERR_FCT_FAILED;
  }

  tbl    = (PDU_UNIQUE_RESP_ID_TABLE_ITEM *)blk;
  rows   = (PDU_ECU_UNIQUE_RESP_DATA *)(blk + sizeof(PDU_UNIQUE_RESP_ID_TABLE_ITEM));
  params = (PDU_PARAM_ITEM *)((uint8_t *)rows + count * sizeof(PDU_ECU_UNIQUE_RESP_DATA));
  vals   = (UNUM32 *)((uint8_t *)params + count * 9U * sizeof(PDU_PARAM_ITEM));

  tbl->ItemType    = PDU_IT_UNIQUE_RESP_ID_TABLE;
  tbl->NumEntries  = count;
  tbl->pUniqueData = (count > 0UL) ? rows : NULL;

  for (i = 0; i < count; ++i) {
    static const UNUM32 kNineCpIdx[9] = {
      CP_IDX_CanPhysReqFormat,   CP_IDX_CanPhysReqId,       CP_IDX_CanPhysReqExtAddr,
      CP_IDX_CanRespUSDTFormat,  CP_IDX_CanRespUSDTId,      CP_IDX_CanRespUSDTExtAddr,
      CP_IDX_CanRespUUDTFormat,  CP_IDX_CanRespUUDTId,      CP_IDX_CanRespUUDTExtAddr
    };
    const CanUniqueEntry *ent = &cll->unique_table[i];
    UNUM32 row_vals[9] = {
      ent->phys_req_format,   ent->phys_req_id,       ent->phys_req_ext_addr,
      ent->resp_usdt_format,  ent->resp_usdt_id,      ent->resp_usdt_ext_addr,
      ent->resp_uudt_format,  ent->resp_uudt_id,      ent->resp_uudt_ext_addr
    };
    int k;
    rows[i].UniqueRespIdentifier = ent->unique_resp_id;
    rows[i].NumParamItems        = 9UL;
    rows[i].pParams              = &params[i * 9U];
    for (k = 0; k < 9; ++k) {
      PDU_PARAM_ITEM *pi = &params[i * 9U + (UNUM32)k];
      UNUM32 *pv         = &vals[i * 9U + (UNUM32)k];
      *pv                  = row_vals[k];
      pi->ItemType         = PDU_IT_PARAM;
      pi->ComParamId       = kNineCpIdx[k] + 1UL;
      pi->ComParamDataType = PDU_PT_UNUM32;
      pi->ComParamClass    = PDU_PC_UNIQUE_ID;
      pi->pComParamData    = pv;
    }
  }
  LeaveCriticalSection(&cll->cs);

  *ppUniqueRespIdTable = tbl;
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUStartComPrimitive(UNUM32 hMod, UNUM32 hCLL, T_PDU_COPT CoPType, UNUM32 CoPDataSize,
                                           UNUM8 *pCoPData, PDU_COP_CTRL_DATA *pCopCtrlData,
                                           void *pCoPTag, UNUM32 *phCoP) {
  DpduCll *cll;
  UNUM32 hCop;

  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE) return PDU_ERR_INVALID_HANDLE;
  if (!phCoP) return PDU_ERR_INVALID_PARAMETERS;

  cll = find_cll_by_handle(hCLL);
  if (!cll) return PDU_ERR_INVALID_HANDLE;

  hCop   = next_valid_hcop();
  *phCoP = hCop;

  /* 1. UPDATEPARAM (0x8003): pCopCtrlData == NULL allowed -> commit working -> active & post FINISHED */
  if (CoPType == PDU_COPT_UPDATEPARAM) {
    DpduPhysBusKind kind;
    uint32_t new_baud, hs_mode;
    BOOL attached;
    UNUM32 ts = dpdu_now_us();

    EnterCriticalSection(&cll->cs);
    cll->active = cll->working;
    kind        = cll->bus_kind;
    attached    = cll->bus_attached;
    new_baud    = cll->active.vals[CP_IDX_Baudrate].u32;
    hs_mode     = cll->active.vals[CP_IDX_CanHighSpeedMode].u32;
    record_cop_history_locked(cll, hCop, PDU_COPST_FINISHED, ts);
    LeaveCriticalSection(&cll->cs);

    if (attached) {
      update_bus_baudrate_j2534(kind, new_baud, hs_mode);
    }
    push_cll_event(cll, alloc_status_event(hCop, pCoPTag, PDU_COPST_EXECUTING));
    push_cll_event(cll, alloc_status_event(hCop, pCoPTag, PDU_COPST_FINISHED));
    return PDU_STATUS_NOERROR;
  }

  /* 2. RESTORE_PARAM (0x8006) / DELAY (0x8005) */
  if (CoPType == PDU_COPT_RESTORE_PARAM || CoPType == PDU_COPT_DELAY) {
    UNUM32 ts = dpdu_now_us();
    EnterCriticalSection(&cll->cs);
    if (CoPType == PDU_COPT_RESTORE_PARAM) {
      cll->working = cll->active;
    }
    record_cop_history_locked(cll, hCop, PDU_COPST_FINISHED, ts);
    LeaveCriticalSection(&cll->cs);
    push_cll_event(cll, alloc_status_event(hCop, pCoPTag, PDU_COPST_EXECUTING));
    push_cll_event(cll, alloc_status_event(hCop, pCoPTag, PDU_COPST_FINISHED));
    return PDU_STATUS_NOERROR;
  }

  /* 3. STOPCOMM (0x8002) */
  if (CoPType == PDU_COPT_STOPCOMM) {
    UNUM32 ts = dpdu_now_us();
    EnterCriticalSection(&cll->cs);
    if (pCopCtrlData && pCopCtrlData->TempParamUpdate == 1UL) {
      cll->working = cll->active;
    }
    if (cll->cll_status == PDU_CLLST_COMM_STARTED) {
      cll->cll_status = PDU_CLLST_ONLINE;
    }
    record_cop_history_locked(cll, hCop, PDU_COPST_FINISHED, ts);
    LeaveCriticalSection(&cll->cs);
    push_cll_event(cll, alloc_status_event(hCop, pCoPTag, PDU_COPST_EXECUTING));
    push_cll_event(cll, alloc_status_event(hCop, pCoPTag, PDU_COPST_FINISHED));
    return PDU_STATUS_NOERROR;
  }

  /* 4. STARTCOMM (0x8001) */
  if (CoPType == PDU_COPT_STARTCOMM) {
    BOOL is_kl;
    int slot = -1, i;
    UNUM32 ts = dpdu_now_us();

    EnterCriticalSection(&cll->cs);
    if (cll->cll_status == PDU_CLLST_OFFLINE) {
      LeaveCriticalSection(&cll->cs);
      return PDU_ERR_CLL_NOT_CONNECTED;
    }
    is_kl = cll->is_kline;
    if (!is_kl) {
      if (pCopCtrlData && pCopCtrlData->TempParamUpdate == 1UL) {
        cll->working = cll->active;
      }
      cll->cll_status = PDU_CLLST_COMM_STARTED;
      record_cop_history_locked(cll, hCop, PDU_COPST_FINISHED, ts);
      LeaveCriticalSection(&cll->cs);
      push_cll_event(cll, alloc_status_event(hCop, pCoPTag, PDU_COPST_EXECUTING));
      push_cll_event(cll, alloc_status_event(hCop, pCoPTag, PDU_COPST_FINISHED));
      return PDU_STATUS_NOERROR;
    }

    for (i = 0; i < DPDU_MAX_COPS_PER_CLL; ++i) {
      if (!cll->cops[i].in_use) { slot = i; break; }
    }
    if (slot < 0) {
      LeaveCriticalSection(&cll->cs);
      return PDU_ERR_TX_QUEUE_FULL;
    }
    {
      DpduCop *cop = &cll->cops[slot];
      memset(cop, 0, sizeof(*cop));
      cop->in_use          = TRUE;
      cop->needs_worker_tx = TRUE;
      cop->hCop            = hCop;
      cop->cop_type        = PDU_COPT_STARTCOMM;
      cop->status          = PDU_COPST_EXECUTING;
      cop->status_ts       = ts;
      cop->pCoPTag         = pCoPTag;
      if (pCopCtrlData && pCopCtrlData->TempParamUpdate == 1UL) {
        cop->eff_params = cll->working;
        cll->working    = cll->active;
      } else {
        cop->eff_params = cll->active;
      }
      if (CoPDataSize > 0UL && pCoPData) {
        cop->tx_data = (uint8_t *)malloc(CoPDataSize);
        if (cop->tx_data) {
          memcpy(cop->tx_data, pCoPData, CoPDataSize);
          cop->tx_len = CoPDataSize;
        }
      }
      record_cop_history_locked(cll, hCop, PDU_COPST_EXECUTING, ts);
    }
    LeaveCriticalSection(&cll->cs);

    push_cll_event(cll, alloc_status_event(hCop, pCoPTag, PDU_COPST_EXECUTING));
    if (g_pump_wake_evt) SetEvent(g_pump_wake_evt);
    return PDU_STATUS_NOERROR;
  }

  /* 5. SENDRECV (0x8004) */
  if (CoPType == PDU_COPT_SENDRECV) {
    int slot = -1, i;
    UNUM32 ts = dpdu_now_us();
    BOOL immediate_fin = FALSE;

    if (!pCopCtrlData) return PDU_ERR_INVALID_PARAMETERS;

    EnterCriticalSection(&cll->cs);
    if (cll->cll_status == PDU_CLLST_OFFLINE) {
      LeaveCriticalSection(&cll->cs);
      return PDU_ERR_CLL_NOT_CONNECTED;
    }
    for (i = 0; i < DPDU_MAX_COPS_PER_CLL; ++i) {
      if (!cll->cops[i].in_use) { slot = i; break; }
    }
    if (slot < 0) {
      LeaveCriticalSection(&cll->cs);
      return PDU_ERR_TX_QUEUE_FULL;
    }

    {
      DpduCop *cop = &cll->cops[slot];
      memset(cop, 0, sizeof(*cop));
      cop->in_use          = TRUE;
      cop->hCop            = hCop;
      cop->cop_type        = PDU_COPT_SENDRECV;
      cop->status          = PDU_COPST_EXECUTING;
      cop->status_ts       = ts;
      cop->pCoPTag         = pCoPTag;
      cop->is_tag2         = is_tag2_tester_present(pCoPTag);
      cop->timeout_ms      = pCopCtrlData->Time;
      cop->num_send_cycles = pCopCtrlData->NumSendCycles;
      cop->num_recv_cycles = pCopCtrlData->NumReceiveCycles;
      cop->tx_flags        = parse_be_flags(&pCopCtrlData->TxFlag);

      if (pCopCtrlData->TempParamUpdate == 1UL) {
        cop->eff_params = cll->working;
        cll->working    = cll->active; /* Restore working := active immediately! */
      } else {
        cop->eff_params = cll->active;
      }

      if (CoPDataSize > 0UL && pCoPData) {
        cop->tx_data = (uint8_t *)malloc(CoPDataSize);
        if (!cop->tx_data) {
          cop->in_use = FALSE;
          LeaveCriticalSection(&cll->cs);
          return PDU_ERR_FCT_FAILED;
        }
        memcpy(cop->tx_data, pCoPData, CoPDataSize);
        cop->tx_len = CoPDataSize;
      }

      if (pCopCtrlData->NumPossibleExpectedResponses > 0UL &&
          pCopCtrlData->pExpectedResponseArray != NULL) {
        UNUM32 n_er = pCopCtrlData->NumPossibleExpectedResponses;
        UNUM32 e;
        cop->exp_resp = (CopExpResp *)calloc(n_er, sizeof(CopExpResp));
        if (cop->exp_resp) {
          cop->num_exp_resp = n_er;
          for (e = 0; e < n_er; ++e) {
            const PDU_EXP_RESP_DATA *src = &pCopCtrlData->pExpectedResponseArray[e];
            CopExpResp *dst = &cop->exp_resp[e];
            dst->response_type  = src->ResponseType;
            dst->acceptance_id  = src->AcceptanceId;
            dst->mask_pat_len   = src->NumMaskPatternBytes;
            if (src->NumMaskPatternBytes > 0UL && src->pMaskData && src->pPatternData) {
              dst->mask    = (uint8_t *)malloc(src->NumMaskPatternBytes);
              dst->pattern = (uint8_t *)malloc(src->NumMaskPatternBytes);
              if (dst->mask && dst->pattern) {
                memcpy(dst->mask, src->pMaskData, src->NumMaskPatternBytes);
                memcpy(dst->pattern, src->pPatternData, src->NumMaskPatternBytes);
              } else {
                dst->mask_pat_len = 0UL;
              }
            }
            if (src->NumUniqueRespIds > 0UL && src->pUniqueRespIds) {
              dst->unique_ids = (UNUM32 *)malloc(src->NumUniqueRespIds * sizeof(UNUM32));
              if (dst->unique_ids) {
                memcpy(dst->unique_ids, src->pUniqueRespIds, src->NumUniqueRespIds * sizeof(UNUM32));
                dst->num_unique_ids = src->NumUniqueRespIds;
              }
            }
          }
        }
      }

      if (cop->num_send_cycles > 0) {
        cop->needs_worker_tx = TRUE;
      } else if (cop->num_recv_cycles == 0) {
        immediate_fin = TRUE;
        cop->status   = PDU_COPST_FINISHED;
      } else if (cop->num_recv_cycles > 0) {
        UNUM32 wait_ms = (cop->timeout_ms > 0UL)
                             ? cop->timeout_ms
                             : (cop->eff_params.vals[CP_IDX_P2Max].u32 / 1000UL);
        if (wait_ms < 100UL) wait_ms = 350UL;
        cop->rx_deadline_ms = dpdu_now_ms() + (double)wait_ms;
      } else if (cll->is_kline && cop->num_recv_cycles == -2 && cop->timeout_ms > 0UL) {
        cop->rx_deadline_ms = dpdu_now_ms() + (double)cop->timeout_ms;
      } else {
        /* Permanent receiver (NumSendCycles == 0, NumReceiveCycles == -1): never self-finish! */
        cop->rx_deadline_ms = 0.0;
      }

      record_cop_history_locked(cll, hCop, cop->status, ts);
      if (immediate_fin) {
        free_cop_storage(cop);
      }
    }
    LeaveCriticalSection(&cll->cs);

    push_cll_event(cll, alloc_status_event(hCop, pCoPTag, PDU_COPST_EXECUTING));
    if (immediate_fin) {
      push_cll_event(cll, alloc_status_event(hCop, pCoPTag, PDU_COPST_FINISHED));
    } else if (g_pump_wake_evt) {
      SetEvent(g_pump_wake_evt);
    }
    return PDU_STATUS_NOERROR;
  }

  return PDU_ERR_VALUE_NOT_SUPPORTED;
}

T_PDU_ERROR __stdcall PDUCancelComPrimitive(UNUM32 hMod, UNUM32 hCLL, UNUM32 hCoP) {
  DpduCll *cll;
  PDU_EVENT_ITEM *ev_tag2 = NULL, *ev_canc = NULL;
  BOOL found_running = FALSE, is_kl = FALSE;
  int i;

  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE || hCoP == 0UL || hCoP == PDU_HANDLE_UNDEF) {
    return PDU_ERR_INVALID_HANDLE;
  }

  cll = find_cll_by_handle(hCLL);
  if (!cll) return PDU_ERR_INVALID_HANDLE;

  EnterCriticalSection(&cll->cs);
  is_kl = cll->is_kline;
  for (i = 0; i < DPDU_MAX_COPS_PER_CLL; ++i) {
    DpduCop *cop = &cll->cops[i];
    if (cop->in_use && cop->hCop == hCoP) {
      UNUM32 ts = dpdu_now_us();
      void *tag = cop->pCoPTag;
      found_running = TRUE;
      if (cop->is_tag2 && !cop->emitted_result) {
        ev_tag2 = alloc_result_event(hCoP, tag, 0UL, PDU_ID_UNDEF, 0UL, ts, ts, NULL, 0UL);
        cop->emitted_result = TRUE;
      }
      if (cop->needs_worker_tx) {
        /* Worker thread is queued or executing TX; mark cancel_requested */
        cop->cancel_requested = TRUE;
      } else {
        cop->status    = PDU_COPST_CANCELLED;
        cop->status_ts = ts;
        record_cop_history_locked(cll, hCoP, PDU_COPST_CANCELLED, ts);
        ev_canc = alloc_status_event(hCoP, tag, PDU_COPST_CANCELLED);
        free_cop_storage(cop);
      }
      break;
    }
  }
  if (!found_running && !is_kl) {
    /* On CAN permanent/completed CoPs, check history: if known CAN CoP, post CANCELLED & return 0 */
    uint32_t h;
    for (h = 0; h < DPDU_COP_HISTORY_LEN; ++h) {
      if (cll->cop_hist[h].hCop == hCoP) {
        UNUM32 ts = dpdu_now_us();
        found_running = TRUE;
        record_cop_history_locked(cll, hCoP, PDU_COPST_CANCELLED, ts);
        ev_canc = alloc_status_event(hCoP, NULL, PDU_COPST_CANCELLED);
        break;
      }
    }
  }
  LeaveCriticalSection(&cll->cs);

  if (!found_running) {
    /* K-Line non-running CoP returns non-zero PDU_ERR_CLL_IDLE */
    return is_kl ? PDU_ERR_CLL_IDLE : PDU_ERR_INVALID_HANDLE;
  }

  if (ev_tag2) push_cll_event(cll, ev_tag2);
  if (ev_canc) push_cll_event(cll, ev_canc);
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUGetEventItem(UNUM32 hMod, UNUM32 hCLL, PDU_EVENT_ITEM **ppEventItem) {
  DpduCll *cll;
  DpduEvtNode *node;

  if (ppEventItem) *ppEventItem = NULL;
  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (!ppEventItem) return PDU_ERR_INVALID_PARAMETERS;
  if (hMod != DPDU_MOD_HANDLE) return PDU_ERR_INVALID_HANDLE;
  if (hCLL == 0UL || hCLL == PDU_HANDLE_UNDEF) {
    return PDU_ERR_EVENT_QUEUE_EMPTY;
  }

  cll = find_cll_by_handle(hCLL);
  if (!cll) return PDU_ERR_INVALID_HANDLE;

  EnterCriticalSection(&cll->cs);
  node = cll->evt_head;
  if (!node) {
    LeaveCriticalSection(&cll->cs);
    return PDU_ERR_EVENT_QUEUE_EMPTY;
  }
  cll->evt_head = node->next;
  if (!cll->evt_head) {
    cll->evt_tail = NULL;
  }
  LeaveCriticalSection(&cll->cs);

  *ppEventItem = node->item;
  free(node);
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUDestroyItem(PDU_ITEM *pItem) {
  if (!pItem) return PDU_ERR_INVALID_PARAMETERS;
  return dpdu_free_item(pItem) ? PDU_STATUS_NOERROR : PDU_ERR_INVALID_PARAMETERS;
}

T_PDU_ERROR __stdcall PDUGetStatus(UNUM32 hMod, UNUM32 hCLL, UNUM32 hCoP,
                                   T_PDU_STATUS *pStatusCode, UNUM32 *pTimestamp, UNUM32 *pExtraInfo) {
  DpduCll *cll;
  uint32_t i;

  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE) return PDU_ERR_INVALID_HANDLE;
  if (!pStatusCode) return PDU_ERR_INVALID_PARAMETERS;

  if (pTimestamp) *pTimestamp = dpdu_now_us();
  if (pExtraInfo) *pExtraInfo = 0UL;

  if (hCLL == PDU_HANDLE_UNDEF && hCoP == PDU_HANDLE_UNDEF) {
    *pStatusCode = g_mod_connected ? PDU_MODST_READY : PDU_MODST_AVAIL;
    return PDU_STATUS_NOERROR;
  }

  cll = find_cll_by_handle(hCLL);
  if (!cll) return PDU_ERR_INVALID_HANDLE;

  if (hCoP == PDU_HANDLE_UNDEF) {
    EnterCriticalSection(&cll->cs);
    *pStatusCode = cll->cll_status;
    LeaveCriticalSection(&cll->cs);
    return PDU_STATUS_NOERROR;
  }

  if (hCoP == 0UL) {
    return PDU_ERR_INVALID_HANDLE;
  }

  EnterCriticalSection(&cll->cs);
  for (i = 0; i < DPDU_MAX_COPS_PER_CLL; ++i) {
    if (cll->cops[i].in_use && cll->cops[i].hCop == hCoP) {
      *pStatusCode = cll->cops[i].status;
      if (pTimestamp) *pTimestamp = cll->cops[i].status_ts;
      LeaveCriticalSection(&cll->cs);
      return PDU_STATUS_NOERROR;
    }
  }
  for (i = 0; i < DPDU_COP_HISTORY_LEN; ++i) {
    if (cll->cop_hist[i].hCop == hCoP) {
      *pStatusCode = cll->cop_hist[i].status;
      if (pTimestamp) *pTimestamp = cll->cop_hist[i].timestamp;
      LeaveCriticalSection(&cll->cs);
      return PDU_STATUS_NOERROR;
    }
  }
  LeaveCriticalSection(&cll->cs);
  return PDU_ERR_INVALID_HANDLE;
}

T_PDU_ERROR __stdcall PDUIoCtl(UNUM32 hMod, UNUM32 hCLL, UNUM32 IoCtlCommandId,
                               PDU_DATA_ITEM *pInputData, PDU_DATA_ITEM **ppOutputData) {
  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE && hMod != PDU_HANDLE_UNDEF) return PDU_ERR_INVALID_HANDLE;

  if (IoCtlCommandId == OBJ_IOCTL_READ_VBATT || IoCtlCommandId == OBJ_IOCTL_READ_PROG_VOLTAGE) {
    unsigned long mv = 0UL;
    long rc;
    uint8_t *blk;
    PDU_DATA_ITEM *out_item;
    UNUM32 *pval;

    if (!ppOutputData) return PDU_ERR_INVALID_PARAMETERS;
    if (!g_mod_connected) return PDU_ERR_MODULE_NOT_CONNECTED;

    EnterCriticalSection(&g_j2534_cs);
    rc = (g_pt.devOpen && g_pt.Ioctl) ? g_pt.Ioctl(0UL, READ_VBATT, NULL, &mv) : ERR_DEVICE_NOT_CONNECTED;
    LeaveCriticalSection(&g_j2534_cs);
    if (rc != STATUS_NOERROR) return PDU_ERR_COMM_PC_TO_VCI_FAILED;

    blk = (uint8_t *)dpdu_alloc_item(PDU_IT_IO_UNUM32, sizeof(PDU_DATA_ITEM) + sizeof(UNUM32));
    if (!blk) return PDU_ERR_FCT_FAILED;
    out_item = (PDU_DATA_ITEM *)blk;
    pval     = (UNUM32 *)(blk + sizeof(PDU_DATA_ITEM));
    *pval    = (UNUM32)mv;
    out_item->ItemType = PDU_IT_IO_UNUM32;
    out_item->pData    = pval;
    *ppOutputData      = out_item;
    return PDU_STATUS_NOERROR;
  }

  if (IoCtlCommandId == OBJ_IOCTL_CLEAR_MSG_FILTER) {
    DpduCll *cll = find_cll_by_handle(hCLL);
    if (!cll) return PDU_ERR_INVALID_HANDLE;
    EnterCriticalSection(&cll->cs);
    memset(cll->filters, 0, sizeof(cll->filters));
    LeaveCriticalSection(&cll->cs);
    return PDU_STATUS_NOERROR;
  }

  if (IoCtlCommandId == OBJ_IOCTL_STOP_MSG_FILTER) {
    DpduCll *cll = find_cll_by_handle(hCLL);
    if (!cll) return PDU_ERR_INVALID_HANDLE;
    if (pInputData && pInputData->ItemType == PDU_IT_IO_UNUM32 && pInputData->pData) {
      UNUM32 fnum = *(const UNUM32 *)pInputData->pData;
      int i;
      EnterCriticalSection(&cll->cs);
      for (i = 0; i < DPDU_MAX_FILTERS; ++i) {
        if (cll->filters[i].active && cll->filters[i].filter_number == fnum) {
          cll->filters[i].active = FALSE;
        }
      }
      LeaveCriticalSection(&cll->cs);
    }
    return PDU_STATUS_NOERROR;
  }

  if (IoCtlCommandId == OBJ_IOCTL_START_MSG_FILTER) {
    DpduCll *cll = find_cll_by_handle(hCLL);
    const PDU_IO_FILTER_LIST *flist;
    UNUM32 e;

    if (!cll) return PDU_ERR_INVALID_HANDLE;
    if (!pInputData || pInputData->ItemType != PDU_IT_IO_FILTER || !pInputData->pData) {
      return PDU_ERR_INVALID_PARAMETERS;
    }
    flist = (const PDU_IO_FILTER_LIST *)pInputData->pData;
    if (flist->NumFilterEntries > 0UL && !flist->pFilterData) {
      return PDU_ERR_INVALID_PARAMETERS;
    }

    EnterCriticalSection(&cll->cs);
    for (e = 0; e < flist->NumFilterEntries; ++e) {
      const PDU_IO_FILTER_DATA *fd = &flist->pFilterData[e];
      int slot = -1, i;
      for (i = 0; i < DPDU_MAX_FILTERS; ++i) {
        if (cll->filters[i].active && cll->filters[i].filter_number == fd->FilterNumber) {
          slot = i;
          break;
        }
      }
      if (slot < 0) {
        for (i = 0; i < DPDU_MAX_FILTERS; ++i) {
          if (!cll->filters[i].active) { slot = i; break; }
        }
      }
      if (slot >= 0) {
        cll->filters[slot].active        = TRUE;
        cll->filters[slot].filter_number = fd->FilterNumber;
        cll->filters[slot].filter_type   = fd->FilterType;
        cll->filters[slot].compare_size  = (fd->FilterCompareSize > 12UL) ? 12UL : fd->FilterCompareSize;
        memcpy(cll->filters[slot].mask, fd->FilterMaskMessage, 12U);
        memcpy(cll->filters[slot].pattern, fd->FilterPatternMessage, 12U);
      }
    }
    LeaveCriticalSection(&cll->cs);
    return PDU_STATUS_NOERROR;
  }

  if (IoCtlCommandId == OBJ_IOCTL_CLEAR_TX_QUEUE ||
      IoCtlCommandId == OBJ_IOCTL_CLEAR_RX_QUEUE ||
      IoCtlCommandId == OBJ_IOCTL_SUSPEND_TX_QUEUE ||
      IoCtlCommandId == OBJ_IOCTL_RESUME_TX_QUEUE ||
      IoCtlCommandId == OBJ_IOCTL_RESET ||
      IoCtlCommandId == OBJ_IOCTL_SET_EVENT_QUEUE_PROPERTIES) {
    return PDU_STATUS_NOERROR;
  }

  return PDU_ERR_ID_NOT_SUPPORTED;
}

T_PDU_ERROR __stdcall PDUGetLastError(UNUM32 hMod, UNUM32 hCLL, T_PDU_ERR_EVT *pErrorCode,
                                      UNUM32 *phCoP, UNUM32 *pTimestamp, UNUM32 *pExtraErrorInfo) {
  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE && hMod != PDU_HANDLE_UNDEF) return PDU_ERR_INVALID_HANDLE;
  if (!pErrorCode) return PDU_ERR_INVALID_PARAMETERS;

  if (hCLL == PDU_HANDLE_UNDEF) {
    *pErrorCode = g_mod_last_err;
    if (phCoP)           *phCoP           = g_mod_last_hcop;
    if (pTimestamp)      *pTimestamp      = g_mod_last_ts;
    if (pExtraErrorInfo) *pExtraErrorInfo = g_mod_last_extra;
    return PDU_STATUS_NOERROR;
  }

  {
    DpduCll *cll = find_cll_by_handle(hCLL);
    if (!cll) return PDU_ERR_INVALID_HANDLE;
    EnterCriticalSection(&cll->cs);
    *pErrorCode = cll->last_err_code;
    if (phCoP)           *phCoP           = cll->last_err_hcop;
    if (pTimestamp)      *pTimestamp      = cll->last_err_ts;
    if (pExtraErrorInfo) *pExtraErrorInfo = cll->last_err_extra;
    LeaveCriticalSection(&cll->cs);
  }
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUGetTimestamp(UNUM32 hMod, UNUM32 *pTimestamp) {
  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE) return PDU_ERR_INVALID_HANDLE;
  if (!pTimestamp) return PDU_ERR_INVALID_PARAMETERS;
  *pTimestamp = dpdu_now_us();
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDULockResource(UNUM32 hMod, UNUM32 hCLL) {
  DpduCll *cll;
  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE) return PDU_ERR_INVALID_HANDLE;
  cll = find_cll_by_handle(hCLL);
  if (!cll) return PDU_ERR_INVALID_HANDLE;
  EnterCriticalSection(&cll->cs);
  cll->resource_locked = TRUE;
  LeaveCriticalSection(&cll->cs);
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUUnlockResource(UNUM32 hMod, UNUM32 hCLL) {
  DpduCll *cll;
  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE) return PDU_ERR_INVALID_HANDLE;
  cll = find_cll_by_handle(hCLL);
  if (!cll) return PDU_ERR_INVALID_HANDLE;
  EnterCriticalSection(&cll->cs);
  cll->resource_locked = FALSE;
  LeaveCriticalSection(&cll->cs);
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUGetResourceIds(UNUM32 hMod, PDU_RSC_DATA *pResourceIdData,
                                        PDU_RSC_ID_ITEM **ppResourceIdList) {
  DpduPhysBusKind kind;
  UNUM32 bus_id, proto_id, rsc_id = 1UL;
  BOOL is_raw, is_isotp, is_kl, is_kw;
  uint8_t pin_mask;
  uint8_t *blk;
  PDU_RSC_ID_ITEM *item;
  PDU_RSC_ID_ITEM_DATA *entry;
  UNUM32 *id_arr;

  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (hMod != DPDU_MOD_HANDLE && hMod != PDU_HANDLE_UNDEF) return PDU_ERR_INVALID_HANDLE;
  if (!pResourceIdData || !ppResourceIdList) return PDU_ERR_INVALID_PARAMETERS;

  classify_rsc(pResourceIdData, PDU_ID_UNDEF, &kind, &bus_id, &proto_id,
               &is_raw, &is_isotp, &is_kl, &is_kw, &pin_mask);
  if (kind == DPDU_PHYS_SWCAN)      rsc_id = 2UL;
  else if (kind == DPDU_PHYS_MSCAN) rsc_id = 3UL;
  else if (kind == DPDU_PHYS_KLINE) rsc_id = ((pin_mask & 0x02U) && !(pin_mask & 0x01U)) ? 5UL : 4UL;
  else                              rsc_id = 1UL;

  blk = (uint8_t *)dpdu_alloc_item(PDU_IT_RSC_ID,
                                   sizeof(PDU_RSC_ID_ITEM) + sizeof(PDU_RSC_ID_ITEM_DATA) + sizeof(UNUM32));
  if (!blk) return PDU_ERR_FCT_FAILED;

  item   = (PDU_RSC_ID_ITEM *)blk;
  entry  = (PDU_RSC_ID_ITEM_DATA *)(blk + sizeof(PDU_RSC_ID_ITEM));
  id_arr = (UNUM32 *)(blk + sizeof(PDU_RSC_ID_ITEM) + sizeof(PDU_RSC_ID_ITEM_DATA));

  *id_arr                 = rsc_id;
  entry->hMod             = DPDU_MOD_HANDLE;
  entry->NumIds           = 1UL;
  entry->pResourceIdArray = id_arr;

  item->ItemType             = PDU_IT_RSC_ID;
  item->NumModules           = 1UL;
  item->pResourceIdDataArray = entry;
  *ppResourceIdList          = item;
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUGetConflictingResources(UNUM32 resourceId, PDU_MODULE_ITEM *pInputModuleList,
                                                 PDU_RSC_CONFLICT_ITEM **ppOutputConflictList) {
  PDU_RSC_CONFLICT_ITEM *item;
  (void)resourceId;
  (void)pInputModuleList;
  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (!ppOutputConflictList) return PDU_ERR_INVALID_PARAMETERS;

  item = (PDU_RSC_CONFLICT_ITEM *)dpdu_alloc_item(PDU_IT_RSC_CONFLICT, sizeof(PDU_RSC_CONFLICT_ITEM));
  if (!item) return PDU_ERR_FCT_FAILED;
  item->ItemType         = PDU_IT_RSC_CONFLICT;
  item->NumEntries       = 0UL;
  item->pRscConflictData = NULL;
  *ppOutputConflictList  = item;
  return PDU_STATUS_NOERROR;
}

T_PDU_ERROR __stdcall PDUGetResourceStatus(PDU_RSC_STATUS_ITEM *pResourceStatus) {
  UNUM32 i;
  if (!g_constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
  if (!pResourceStatus || pResourceStatus->ItemType != PDU_IT_RSC_STATUS) {
    return PDU_ERR_INVALID_PARAMETERS;
  }
  if (pResourceStatus->NumEntries > 0UL && !pResourceStatus->pResourceStatusData) {
    return PDU_ERR_INVALID_PARAMETERS;
  }

  for (i = 0; i < pResourceStatus->NumEntries; ++i) {
    UNUM32 rid = pResourceStatus->pResourceStatusData[i].ResourceId;
    if (pResourceStatus->pResourceStatusData[i].hMod != DPDU_MOD_HANDLE) {
      pResourceStatus->pResourceStatusData[i].ResourceStatus = PDU_RSCST_NOT_AVAIL;
    } else if (rid >= 1UL && rid <= 5UL) {
      pResourceStatus->pResourceStatusData[i].ResourceStatus = PDU_RSCST_AVAIL;
    } else {
      pResourceStatus->pResourceStatusData[i].ResourceStatus = PDU_RSCST_NOT_AVAIL;
    }
  }
  return PDU_STATUS_NOERROR;
}
