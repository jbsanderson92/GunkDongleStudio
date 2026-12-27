/*
 * GunkDong(TM) SAE J2534-1 (04.04) & GM J2534-2 PassThru API Header
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once

#include <stdint.h>
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

#define J2534_API_VERSION "04.04"
#define J2534_DLL_VERSION "2.0.0"

/* Protocol IDs (SAE J2534-1 + GM J2534-2) */
#define J1850VPW                        0x01UL
#define J1850PWM                        0x02UL
#define ISO9141                         0x03UL
#define ISO14230                        0x04UL
#define CAN                             0x05UL
#define ISO15765                        0x06UL
#define SW_CAN_PS                       0x8004UL
#define SW_ISO15765_PS                  0x8005UL
#define ISO9141_PS                      0x8006UL
#define ISO14230_PS                     0x8007UL

/* Return / Error Codes */
#define STATUS_NOERROR                  0x00L
#define ERR_NOT_SUPPORTED               0x01L
#define ERR_INVALID_CHANNEL_ID          0x02L
#define ERR_INVALID_PROTOCOL_ID         0x03L
#define ERR_NULL_PARAMETER              0x04L
#define ERR_INVALID_IOCTL_VALUE         0x05L
#define ERR_INVALID_FLAGS               0x06L
#define ERR_FAILED                      0x07L
#define ERR_DEVICE_NOT_CONNECTED        0x08L
#define ERR_TIMEOUT                     0x09L
#define ERR_INVALID_MSG                 0x0AL
#define ERR_INVALID_TIME_INTERVAL       0x0BL
#define ERR_EXCEEDED_LIMIT              0x0CL
#define ERR_INVALID_MSG_ID              0x0DL
#define ERR_DEVICE_IN_USE               0x0EL
#define ERR_INVALID_IOCTL_ID            0x0FL
#define ERR_BUFFER_EMPTY                0x10L
#define ERR_BUFFER_FULL                 0x11L
#define ERR_BUFFER_OVERFLOW             0x12L
#define ERR_PIN_INVALID                 0x13L
#define ERR_CHANNEL_IN_USE              0x14L
#define ERR_MSG_PROTOCOL_ID             0x15L
#define ERR_INVALID_FILTER_ID           0x16L
#define ERR_NO_FLOW_CONTROL             0x17L
#define ERR_NOT_UNIQUE                  0x18L
#define ERR_INVALID_BAUDRATE            0x19L
#define ERR_INVALID_DEVICE_ID           0x1AL

/* IOCTL IDs */
#define GET_CONFIG                      0x01UL
#define SET_CONFIG                      0x02UL
#define READ_VBATT                      0x03UL
#define FIVE_BAUD_INIT                  0x04UL
#define FAST_INIT                       0x05UL
#define CLEAR_TX_BUFFER                 0x07UL
#define CLEAR_RX_BUFFER                 0x08UL
#define CLEAR_PERIODIC_MSGS             0x09UL
#define CLEAR_MSG_FILTERS               0x0AUL
#define SW_CAN_HS                       0x8000UL
#define SW_CAN_NS                       0x8001UL

/* Config Parameter IDs */
#define DATA_RATE                       0x01UL
#define LOOPBACK                        0x03UL
#define P1_MAX                          0x07UL
#define P2_MAX                          0x09UL
#define P3_MIN                          0x0AUL
#define P4_MIN                          0x0CUL
#define ISO15765_BS                     0x1EUL
#define ISO15765_STMIN                  0x1FUL
#define J1962_PINS                      0x8001UL

/* Filter Types */
#define PASS_FILTER                     0x01UL
#define BLOCK_FILTER                    0x02UL
#define FLOW_CONTROL_FILTER             0x03UL

/* Connect / Tx / Rx Flags */
#define ISO15765_FRAME_PAD              0x00000040UL
#define CAN_29BIT_ID                    0x00000100UL
#define ISO9141_NO_CHECKSUM             0x00000200UL
#define SW_CAN_HV_TX                    0x00000400UL
#define CAN_ID_BOTH                     0x00000800UL
#define TX_MSG_TYPE                     0x00000001UL
#define START_OF_MESSAGE                0x00000002UL

#pragma pack(push, 1)

typedef struct {
  unsigned long ProtocolID;
  unsigned long RxStatus;
  unsigned long TxFlags;
  unsigned long Timestamp;
  unsigned long DataSize;
  unsigned long ExtraDataIndex;
  unsigned char Data[4128];
} PASSTHRU_MSG;

typedef struct {
  unsigned long Parameter;
  unsigned long Value;
} SCONFIG;

typedef struct {
  unsigned long NumOfParams;
  SCONFIG      *ConfigPtr;
} SCONFIG_LIST;

typedef struct {
  unsigned long NumOfBytes;
  unsigned char *BytePtr;
} SBYTE_ARRAY;

#pragma pack(pop)

long __stdcall PassThruOpen(void *pName, unsigned long *pDeviceID);
long __stdcall PassThruClose(unsigned long DeviceID);
long __stdcall PassThruConnect(unsigned long DeviceID, unsigned long ProtocolID,
                               unsigned long Flags, unsigned long Baudrate,
                               unsigned long *pChannelID);
long __stdcall PassThruDisconnect(unsigned long ChannelID);
long __stdcall PassThruReadMsgs(unsigned long ChannelID, PASSTHRU_MSG *pMsg,
                                unsigned long *pNumMsgs, unsigned long Timeout);
long __stdcall PassThruWriteMsgs(unsigned long ChannelID, PASSTHRU_MSG *pMsg,
                                 unsigned long *pNumMsgs, unsigned long Timeout);
long __stdcall PassThruStartPeriodicMsg(unsigned long ChannelID, PASSTHRU_MSG *pMsg,
                                        unsigned long *pMsgID, unsigned long TimeInterval);
long __stdcall PassThruStopPeriodicMsg(unsigned long ChannelID, unsigned long MsgID);
long __stdcall PassThruStartMsgFilter(unsigned long ChannelID, unsigned long FilterType,
                                      PASSTHRU_MSG *pMaskMsg, PASSTHRU_MSG *pPatternMsg,
                                      PASSTHRU_MSG *pFlowControlMsg, unsigned long *pFilterID);
long __stdcall PassThruStopMsgFilter(unsigned long ChannelID, unsigned long FilterID);
long __stdcall PassThruSetProgrammingVoltage(unsigned long DeviceID, unsigned long PinNumber,
                                             unsigned long Voltage);
long __stdcall PassThruReadVersion(unsigned long DeviceID, char *pFirmwareVersion,
                                   char *pDllVersion, char *pApiVersion);
long __stdcall PassThruGetLastError(char *pErrorDescription);
long __stdcall PassThruIoctl(unsigned long ChannelID, unsigned long IoctlID,
                             void *pInput, void *pOutput);

#ifdef __cplusplus
}
#endif
