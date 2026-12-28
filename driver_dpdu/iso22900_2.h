/*
 * GunkDongleDPDU - Clean-Room ISO 22900-2:2009 (MVCI D-PDU API v2.2.0) Header
 * Copyright (c) 2026 Sanderson Tech LLC. All Commercial Rights Reserved.
 * Author: John Benjamin Sanderson / Sanderson Tech LLC
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * 32-bit Win32 (__stdcall) binary interface definitions per ISO 22900-2 v2.2.0.
 */
#ifndef GUNKDONGLE_ISO22900_2_H
#define GUNKDONGLE_ISO22900_2_H

#include <stddef.h>
#include <stdint.h>
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Basic ISO 22900-2 32-bit Win32 scalar types */
typedef uint8_t  UNUM8;
typedef int8_t   SNUM8;
typedef uint16_t UNUM16;
typedef int16_t  SNUM16;
typedef uint32_t UNUM32;
typedef int32_t  SNUM32;
typedef char     CHAR8;

typedef UNUM32   T_PDU_ERROR;
typedef UNUM32   T_PDU_IT;
typedef UNUM32   T_PDU_COPT;
typedef UNUM32   T_PDU_OBJT;
typedef UNUM32   T_PDU_STATUS;
typedef UNUM32   T_PDU_INFO;
typedef UNUM32   T_PDU_EVT_DATA;
typedef UNUM32   T_PDU_FILTER;
typedef UNUM32   T_PDU_ERR_EVT;
typedef UNUM32   T_PDU_PT;
typedef UNUM32   T_PDU_PC;
typedef UNUM32   T_PDU_CPST;

/* Reserved handles and undefined IDs */
#define PDU_ID_UNDEF                        0xFFFFFFFEUL
#define PDU_HANDLE_UNDEF                    0xFFFFFFFFUL

/* Standard Version Constants */
#define PDU_MVCI_PART1_STD_VERSION          0x02020000UL
#define PDU_MVCI_PART2_STD_VERSION          0x02020000UL
#define GUNKDONGLE_DPDU_SW_VERSION          0x02010000UL
#define GUNKDONGLE_DPDU_SW_DATE             20261227UL

/* T_PDU_IT: Item Type identifiers */
#define PDU_IT_IO_UNUM32                    0x1000UL
#define PDU_IT_IO_PROG_VOLTAGE              0x1001UL
#define PDU_IT_IO_BYTEARRAY                 0x1002UL
#define PDU_IT_IO_FILTER                    0x1003UL
#define PDU_IT_IO_EVENT_QUEUE_PROPERTY      0x1004UL
#define PDU_IT_RSC_STATUS                   0x1100UL
#define PDU_IT_PARAM                        0x1200UL
#define PDU_IT_RESULT                       0x1300UL
#define PDU_IT_STATUS                       0x1301UL
#define PDU_IT_ERROR                        0x1302UL
#define PDU_IT_INFO                         0x1303UL
#define PDU_IT_RSC_ID                       0x1400UL
#define PDU_IT_RSC_CONFLICT                 0x1500UL
#define PDU_IT_MODULE_ID                    0x1600UL
#define PDU_IT_UNIQUE_RESP_ID_TABLE         0x1700UL

/* T_PDU_COPT: ComPrimitive Types */
#define PDU_COPT_STARTCOMM                  0x8001UL
#define PDU_COPT_STOPCOMM                   0x8002UL
#define PDU_COPT_UPDATEPARAM                0x8003UL
#define PDU_COPT_SENDRECV                   0x8004UL
#define PDU_COPT_DELAY                      0x8005UL
#define PDU_COPT_RESTORE_PARAM              0x8006UL

/* T_PDU_OBJT: Object Types for PDUGetObjectId */
#define PDU_OBJT_PROTOCOL                   0x8021UL
#define PDU_OBJT_BUSTYPE                    0x8022UL
#define PDU_OBJT_IO_CTRL                    0x8023UL
#define PDU_OBJT_COMPARAM                   0x8024UL
#define PDU_OBJT_PINTYPE                    0x8025UL
#define PDU_OBJT_RESOURCE                   0x8026UL

/* T_PDU_STATUS: CoP, Resource, CLL, and Module Status values */
#define PDU_COPST_IDLE                      0x8010UL
#define PDU_COPST_EXECUTING                 0x8011UL
#define PDU_COPST_FINISHED                  0x8012UL
#define PDU_COPST_CANCELLED                 0x8013UL
#define PDU_COPST_WAITING                   0x8014UL

#define PDU_RSCST_AVAIL                     0x8030UL
#define PDU_RSCST_IN_USE                    0x8031UL
#define PDU_RSCST_LOCKED                    0x8032UL
#define PDU_RSCST_NOT_AVAIL                 0x8033UL

#define PDU_CLLST_OFFLINE                   0x8050UL
#define PDU_CLLST_ONLINE                    0x8051UL
#define PDU_CLLST_COMM_STARTED              0x8052UL

#define PDU_MODST_READY                     0x8060UL
#define PDU_MODST_NOT_READY                 0x8061UL
#define PDU_MODST_AVAIL                     0x8063UL
#define PDU_MODST_NOT_AVAIL                 0x8064UL

/* T_PDU_EVT_DATA: Callback Notification Codes */
#define PDU_EVT_DATA_AVAILABLE              0x0801UL
#define PDU_EVT_MOD_CHANGE                  0x0802UL

/* T_PDU_FILTER: Message Filter Types */
#define PDU_FLT_PASS                        0x00000001UL
#define PDU_FLT_BLOCK                       0x00000002UL

/* T_PDU_PT: ComParam Data Types */
#define PDU_PT_UNUM8                        0x0101UL
#define PDU_PT_SNUM8                        0x0102UL
#define PDU_PT_UNUM16                       0x0103UL
#define PDU_PT_SNUM16                       0x0104UL
#define PDU_PT_UNUM32                       0x0105UL
#define PDU_PT_SNUM32                       0x0106UL
#define PDU_PT_BYTEFIELD                    0x0107UL
#define PDU_PT_STRUCTFIELD                  0x0108UL
#define PDU_PT_LONGFIELD                    0x0109UL

/* T_PDU_PC: ComParam Classes */
#define PDU_PC_TIMING                       1UL
#define PDU_PC_INIT                         2UL
#define PDU_PC_COM                          3UL
#define PDU_PC_ERRHDL                       4UL
#define PDU_PC_BUSTYPE                      5UL
#define PDU_PC_UNIQUE_ID                    6UL
#define PDU_PC_TESTER_PRESENT               7UL

/* T_PDU_CPST: Struct ComParam Subtypes */
#define PDU_CPST_SESSION_TIMING             0x0001UL
#define PDU_CPST_ACCESS_TIMING              0x0002UL

/* T_PDU_ERROR: Synchronous API Return Codes */
#define PDU_STATUS_NOERROR                  0x0000UL
#define PDU_ERR_FCT_FAILED                  0x0001UL
#define PDU_ERR_RESERVED_1                  0x0010UL
#define PDU_ERR_COMM_PC_TO_VCI_FAILED       0x0011UL
#define PDU_ERR_PDUAPI_NOT_CONSTRUCTED      0x0020UL
#define PDU_ERR_SHARING_VIOLATION           0x0021UL
#define PDU_ERR_RESOURCE_BUSY               0x0030UL
#define PDU_ERR_RESOURCE_TABLE_CHANGED      0x0031UL
#define PDU_ERR_RESOURCE_ERROR              0x0032UL
#define PDU_ERR_CLL_NOT_CONNECTED           0x0040UL
#define PDU_ERR_CLL_NOT_STARTED             0x0041UL
#define PDU_ERR_CLL_IDLE                    0x0042UL
#define PDU_ERR_INVALID_PARAMETERS          0x0050UL
#define PDU_ERR_INVALID_HANDLE              0x0060UL
#define PDU_ERR_VALUE_NOT_SUPPORTED         0x0061UL
#define PDU_ERR_ID_NOT_SUPPORTED            0x0062UL
#define PDU_ERR_COMPARAM_NOT_SUPPORTED      0x0063UL
#define PDU_ERR_COMPARAM_LOCKED             0x0064UL
#define PDU_ERR_TX_QUEUE_FULL               0x0070UL
#define PDU_ERR_EVENT_QUEUE_EMPTY           0x0071UL
#define PDU_ERR_VOLTAGE_NOT_SUPPORTED       0x0080UL
#define PDU_ERR_MUX_RSC_NOT_SUPPORTED       0x0081UL
#define PDU_ERR_CABLE_UNKNOWN               0x0082UL
#define PDU_ERR_NO_CABLE_DETECTED           0x0083UL
#define PDU_ERR_CLL_CONNECTED               0x0084UL
#define PDU_ERR_TEMPPARAM_NOT_ALLOWED       0x0090UL
#define PDU_ERR_RSC_LOCKED                  0x00A0UL
#define PDU_ERR_RSC_LOCKED_BY_OTHER_CLL     0x00A1UL
#define PDU_ERR_RSC_NOT_LOCKED              0x00A2UL
#define PDU_ERR_MODULE_NOT_CONNECTED        0x00B0UL
#define PDU_ERR_API_SW_OUT_OF_DATE          0x00B1UL
#define PDU_ERR_MODULE_FW_OUT_OF_DATE       0x00B2UL
#define PDU_ERR_PIN_NOT_CONNECTED           0x00B3UL

/* T_PDU_ERR_EVT: Asynchronous PDU_IT_ERROR Event Error Codes */
#define PDU_ERR_EVT_NOERROR                 0x0000UL
#define PDU_ERR_EVT_FRAME_STRUCT            0x0100UL
#define PDU_ERR_EVT_TX_ERROR                0x0101UL
#define PDU_ERR_EVT_TESTER_PRESENT_ERROR    0x0102UL
#define PDU_ERR_EVT_RX_TIMEOUT              0x0103UL
#define PDU_ERR_EVT_RX_ERROR                0x0104UL
#define PDU_ERR_EVT_PROT_ERR                0x0105UL
#define PDU_ERR_EVT_LOST_COMM_TO_VCI        0x0106UL
#define PDU_ERR_EVT_VCI_HARDWARE_FAULT      0x0107UL
#define PDU_ERR_EVT_INIT_ERROR              0x0108UL
#define PDU_ERR_EVT_RSC_LOCKED              0x0109UL

/* TxFlag / RxFlag 32-bit Big-Endian Bit Definitions */
#define PDU_FLG_TX_INDICATION               0x00000008UL
#define PDU_FLG_CAN_PAD_OR_USDT             0x00000040UL
#define PDU_FLG_EXT_ADDR                    0x00000080UL
#define PDU_FLG_CAN_29BIT_ID                0x00000100UL

#pragma pack(push, 4)

typedef struct {
  T_PDU_IT ItemType;
} PDU_ITEM;

typedef struct {
  T_PDU_IT ItemType;
  void    *pData;
} PDU_DATA_ITEM;

typedef struct {
  T_PDU_FILTER FilterType;
  UNUM32       FilterNumber;
  UNUM32       FilterCompareSize;
  UNUM8        FilterMaskMessage[12];
  UNUM8        FilterPatternMessage[12];
} PDU_IO_FILTER_DATA;

typedef struct {
  UNUM32              NumFilterEntries;
  PDU_IO_FILTER_DATA *pFilterData;
} PDU_IO_FILTER_LIST;

typedef struct {
  UNUM32       ModuleTypeId;          /* +0x00 */
  UNUM32       hMod;                  /* +0x04 */
  CHAR8       *pVendorModuleName;     /* +0x08 */
  CHAR8       *pVendorAdditionalInfo; /* +0x0C */
  T_PDU_STATUS ModuleStatus;          /* +0x10 */
} PDU_MODULE_DATA;

typedef struct {
  T_PDU_IT         ItemType;
  UNUM32           NumEntries;
  PDU_MODULE_DATA *pModuleData;
} PDU_MODULE_ITEM;

typedef struct {
  UNUM32 MVCI_Part1StandardVersion;   /* +0x00 */
  UNUM32 MVCI_Part2StandardVersion;   /* +0x04 */
  UNUM32 HwSerialNumber;              /* +0x08 */
  CHAR8  HwName[64];                  /* +0x0C */
  UNUM32 HwVersion;                   /* +0x4C */
  UNUM32 HwDate;                      /* +0x50 */
  UNUM32 HwInterface;                 /* +0x54 */
  CHAR8  FwName[64];                  /* +0x58 */
  UNUM32 FwVersion;                   /* +0x98 */
  UNUM32 FwDate;                      /* +0x9C */
  CHAR8  VendorName[64];              /* +0xA0 */
  CHAR8  PDUApiSwName[64];            /* +0xE0 */
  UNUM32 PDUApiSwVersion;             /* +0x120 */
  UNUM32 PDUApiSwDate;                /* +0x124 */
} PDU_VERSION_DATA;

typedef struct {
  UNUM32 DLCPinNumber;
  UNUM32 DLCPinTypeId;
} PDU_PIN_DATA;

typedef struct {
  UNUM32        BusTypeId;
  UNUM32        ProtocolId;
  UNUM32        NumPinData;
  PDU_PIN_DATA *pDLCPinData;
} PDU_RSC_DATA;

typedef struct {
  UNUM32  hMod;
  UNUM32  NumIds;
  UNUM32 *pResourceIdArray;
} PDU_RSC_ID_ITEM_DATA;

typedef struct {
  T_PDU_IT              ItemType;
  UNUM32                NumModules;
  PDU_RSC_ID_ITEM_DATA *pResourceIdDataArray;
} PDU_RSC_ID_ITEM;

typedef struct {
  UNUM32 hMod;
  UNUM32 ResourceId;
} PDU_RSC_CONFLICT_DATA;

typedef struct {
  T_PDU_IT               ItemType;
  UNUM32                 NumEntries;
  PDU_RSC_CONFLICT_DATA *pRscConflictData;
} PDU_RSC_CONFLICT_ITEM;

typedef struct {
  UNUM32       hMod;
  UNUM32       ResourceId;
  T_PDU_STATUS ResourceStatus;
} PDU_RSC_STATUS_DATA;

typedef struct {
  T_PDU_IT             ItemType;
  UNUM32               NumEntries;
  PDU_RSC_STATUS_DATA *pResourceStatusData;
} PDU_RSC_STATUS_ITEM;

typedef struct {
  UNUM32 NumFlagBytes;
  UNUM8 *pFlagData;
} PDU_FLAG_DATA;

typedef struct {
  UNUM32 ParamMaxLen;
  UNUM32 ParamActLen;
  UNUM8 *pDataArray;
} PDU_PARAM_BYTEFIELD_DATA;

typedef struct {
  T_PDU_CPST ComParamStructType;
  UNUM32     ParamMaxEntries;
  UNUM32     ParamActEntries;
  void      *pStructArray;
} PDU_PARAM_STRUCTFIELD_DATA;

typedef struct {
  UNUM32  ParamMaxLen;
  UNUM32  ParamActLen;
  UNUM32 *pDataArray;
} PDU_PARAM_LONGFIELD_DATA;

typedef struct {
  T_PDU_IT ItemType;
  UNUM32   ComParamId;
  T_PDU_PT ComParamDataType;
  T_PDU_PC ComParamClass;
  void    *pComParamData;
} PDU_PARAM_ITEM;

typedef struct {
  UNUM32          UniqueRespIdentifier;
  UNUM32          NumParamItems;
  PDU_PARAM_ITEM *pParams;
} PDU_ECU_UNIQUE_RESP_DATA;

typedef struct {
  T_PDU_IT                  ItemType;
  UNUM32                    NumEntries;
  PDU_ECU_UNIQUE_RESP_DATA *pUniqueData;
} PDU_UNIQUE_RESP_ID_TABLE_ITEM;

typedef struct {
  UNUM32  ResponseType;        /* +0x00 */
  UNUM32  AcceptanceId;        /* +0x04 */
  UNUM32  NumMaskPatternBytes; /* +0x08 */
  UNUM8  *pMaskData;           /* +0x0C */
  UNUM8  *pPatternData;        /* +0x10 */
  UNUM32  NumUniqueRespIds;    /* +0x14 */
  UNUM32 *pUniqueRespIds;      /* +0x18 */
} PDU_EXP_RESP_DATA;

typedef struct {
  UNUM32             Time;                         /* +0x00 */
  SNUM32             NumSendCycles;                /* +0x04 */
  SNUM32             NumReceiveCycles;             /* +0x08 */
  UNUM32             TempParamUpdate;              /* +0x0C */
  PDU_FLAG_DATA      TxFlag;                       /* +0x10..0x17 */
  UNUM32             NumPossibleExpectedResponses; /* +0x18 */
  PDU_EXP_RESP_DATA *pExpectedResponseArray;       /* +0x1C */
} PDU_COP_CTRL_DATA;

typedef struct {
  T_PDU_IT ItemType;  /* +0x00 */
  UNUM32   hCop;      /* +0x04 */
  void    *pCoPTag;   /* +0x08 */
  UNUM32   Timestamp; /* +0x0C */
  void    *pData;     /* +0x10 */
} PDU_EVENT_ITEM;

typedef struct {
  PDU_FLAG_DATA RxFlag;               /* +0x00..0x07 */
  UNUM32        UniqueRespIdentifier; /* +0x08 */
  UNUM32        AcceptanceId;         /* +0x0C */
  PDU_FLAG_DATA TimestampFlags;       /* +0x10..0x17 */
  UNUM32        TxMsgDoneTimestamp;   /* +0x18 */
  UNUM32        StartMsgTimestamp;    /* +0x1C */
  void         *pExtraInfo;           /* +0x20 */
  UNUM32        NumDataBytes;         /* +0x24 */
  UNUM8        *pDataBytes;           /* +0x28 */
} PDU_RESULT_DATA;

typedef struct {
  T_PDU_ERR_EVT ErrorCodeId;
  UNUM32        ExtraErrorInfoId;
} PDU_ERROR_DATA;

typedef struct {
  T_PDU_INFO InfoCode;
  UNUM32     ExtraInfoData;
} PDU_INFO_DATA;

#pragma pack(pop)

#if defined(__STDC_VERSION__) && (__STDC_VERSION__ >= 201112L) && (UINTPTR_MAX == 0xFFFFFFFFUL)
_Static_assert(sizeof(PDU_MODULE_DATA) == 0x14, "PDU_MODULE_DATA must be 0x14 bytes");
_Static_assert(sizeof(PDU_VERSION_DATA) == 0x128, "PDU_VERSION_DATA must be 0x128 bytes");
_Static_assert(sizeof(PDU_EVENT_ITEM) == 0x14, "PDU_EVENT_ITEM must be 0x14 bytes");
_Static_assert(offsetof(PDU_EVENT_ITEM, ItemType) == 0x00, "PDU_EVENT_ITEM.ItemType");
_Static_assert(offsetof(PDU_EVENT_ITEM, hCop) == 0x04, "PDU_EVENT_ITEM.hCop");
_Static_assert(offsetof(PDU_EVENT_ITEM, pCoPTag) == 0x08, "PDU_EVENT_ITEM.pCoPTag");
_Static_assert(offsetof(PDU_EVENT_ITEM, Timestamp) == 0x0C, "PDU_EVENT_ITEM.Timestamp");
_Static_assert(offsetof(PDU_EVENT_ITEM, pData) == 0x10, "PDU_EVENT_ITEM.pData");
_Static_assert(sizeof(PDU_RESULT_DATA) == 0x2C, "PDU_RESULT_DATA must be 0x2C bytes");
_Static_assert(offsetof(PDU_RESULT_DATA, RxFlag) == 0x00, "PDU_RESULT_DATA.RxFlag");
_Static_assert(offsetof(PDU_RESULT_DATA, UniqueRespIdentifier) == 0x08, "PDU_RESULT_DATA.UniqueRespIdentifier");
_Static_assert(offsetof(PDU_RESULT_DATA, AcceptanceId) == 0x0C, "PDU_RESULT_DATA.AcceptanceId");
_Static_assert(offsetof(PDU_RESULT_DATA, TimestampFlags) == 0x10, "PDU_RESULT_DATA.TimestampFlags");
_Static_assert(offsetof(PDU_RESULT_DATA, TxMsgDoneTimestamp) == 0x18, "PDU_RESULT_DATA.TxMsgDoneTimestamp");
_Static_assert(offsetof(PDU_RESULT_DATA, StartMsgTimestamp) == 0x1C, "PDU_RESULT_DATA.StartMsgTimestamp");
_Static_assert(offsetof(PDU_RESULT_DATA, pExtraInfo) == 0x20, "PDU_RESULT_DATA.pExtraInfo");
_Static_assert(offsetof(PDU_RESULT_DATA, NumDataBytes) == 0x24, "PDU_RESULT_DATA.NumDataBytes");
_Static_assert(offsetof(PDU_RESULT_DATA, pDataBytes) == 0x28, "PDU_RESULT_DATA.pDataBytes");
_Static_assert(sizeof(PDU_EXP_RESP_DATA) == 0x1C, "PDU_EXP_RESP_DATA must be 0x1C bytes");
_Static_assert(sizeof(PDU_COP_CTRL_DATA) == 0x20, "PDU_COP_CTRL_DATA must be 0x20 bytes");
_Static_assert(sizeof(PDU_PARAM_ITEM) == 0x14, "PDU_PARAM_ITEM must be 0x14 bytes");
#endif

typedef void (__stdcall *FPT_PDU_CALLBACK)(T_PDU_EVT_DATA eventType,
                                           UNUM32 hMod,
                                           UNUM32 hCLL,
                                           void *pCllTag,
                                           void *pAPITag);

/* All 29 ISO 22900-2 v2.2.0 Entry Points */
T_PDU_ERROR __stdcall PDUConstruct(CHAR8 *pOptionStr, void *pAPITag);
T_PDU_ERROR __stdcall PDUDestruct(void);
T_PDU_ERROR __stdcall PDUGetModuleIds(PDU_MODULE_ITEM **ppModuleIdList);
T_PDU_ERROR __stdcall PDUModuleConnect(UNUM32 hMod);
T_PDU_ERROR __stdcall PDUModuleDisconnect(UNUM32 hMod);
T_PDU_ERROR __stdcall PDUGetVersion(UNUM32 hMod, PDU_VERSION_DATA *pVersionData);
T_PDU_ERROR __stdcall PDUGetObjectId(T_PDU_OBJT pduObjectType, CHAR8 *pShortname, UNUM32 *pPduObjectId);
T_PDU_ERROR __stdcall PDUCreateComLogicalLink(UNUM32 hMod, PDU_RSC_DATA *pRscData, UNUM32 resourceId,
                                              void *pCllTag, UNUM32 *phCLL, PDU_FLAG_DATA *pCllCreateFlag);
T_PDU_ERROR __stdcall PDUDestroyComLogicalLink(UNUM32 hMod, UNUM32 hCLL);
T_PDU_ERROR __stdcall PDUConnect(UNUM32 hMod, UNUM32 hCLL);
T_PDU_ERROR __stdcall PDUDisconnect(UNUM32 hMod, UNUM32 hCLL);
T_PDU_ERROR __stdcall PDURegisterEventCallback(UNUM32 hMod, UNUM32 hCLL, FPT_PDU_CALLBACK EventCallbackFunction);
T_PDU_ERROR __stdcall PDUSetComParam(UNUM32 hMod, UNUM32 hCLL, PDU_PARAM_ITEM *pParamItem);
T_PDU_ERROR __stdcall PDUGetComParam(UNUM32 hMod, UNUM32 hCLL, UNUM32 ParamId, PDU_PARAM_ITEM **ppParamItem);
T_PDU_ERROR __stdcall PDUSetUniqueRespIdTable(UNUM32 hMod, UNUM32 hCLL, PDU_UNIQUE_RESP_ID_TABLE_ITEM *pUniqueRespIdTable);
T_PDU_ERROR __stdcall PDUGetUniqueRespIdTable(UNUM32 hMod, UNUM32 hCLL, PDU_UNIQUE_RESP_ID_TABLE_ITEM **ppUniqueRespIdTable);
T_PDU_ERROR __stdcall PDUStartComPrimitive(UNUM32 hMod, UNUM32 hCLL, T_PDU_COPT CoPType, UNUM32 CoPDataSize,
                                           UNUM8 *pCoPData, PDU_COP_CTRL_DATA *pCopCtrlData,
                                           void *pCoPTag, UNUM32 *phCoP);
T_PDU_ERROR __stdcall PDUCancelComPrimitive(UNUM32 hMod, UNUM32 hCLL, UNUM32 hCoP);
T_PDU_ERROR __stdcall PDUGetEventItem(UNUM32 hMod, UNUM32 hCLL, PDU_EVENT_ITEM **ppEventItem);
T_PDU_ERROR __stdcall PDUDestroyItem(PDU_ITEM *pItem);
T_PDU_ERROR __stdcall PDUGetStatus(UNUM32 hMod, UNUM32 hCLL, UNUM32 hCoP,
                                   T_PDU_STATUS *pStatusCode, UNUM32 *pTimestamp, UNUM32 *pExtraInfo);
T_PDU_ERROR __stdcall PDUIoCtl(UNUM32 hMod, UNUM32 hCLL, UNUM32 IoCtlCommandId,
                               PDU_DATA_ITEM *pInputData, PDU_DATA_ITEM **ppOutputData);
T_PDU_ERROR __stdcall PDUGetLastError(UNUM32 hMod, UNUM32 hCLL, T_PDU_ERR_EVT *pErrorCode,
                                      UNUM32 *phCoP, UNUM32 *pTimestamp, UNUM32 *pExtraErrorInfo);
T_PDU_ERROR __stdcall PDUGetTimestamp(UNUM32 hMod, UNUM32 *pTimestamp);
T_PDU_ERROR __stdcall PDULockResource(UNUM32 hMod, UNUM32 hCLL);
T_PDU_ERROR __stdcall PDUUnlockResource(UNUM32 hMod, UNUM32 hCLL);
T_PDU_ERROR __stdcall PDUGetResourceIds(UNUM32 hMod, PDU_RSC_DATA *pResourceIdData, PDU_RSC_ID_ITEM **ppResourceIdList);
T_PDU_ERROR __stdcall PDUGetConflictingResources(UNUM32 resourceId, PDU_MODULE_ITEM *pInputModuleList,
                                                 PDU_RSC_CONFLICT_ITEM **ppOutputConflictList);
T_PDU_ERROR __stdcall PDUGetResourceStatus(PDU_RSC_STATUS_ITEM *pResourceStatus);

#ifdef __cplusplus
}
#endif

#endif /* GUNKDONGLE_ISO22900_2_H */
