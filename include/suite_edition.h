/*
 * ============================================================================
 *  Gunk Dongle Suite — 3-Edition Platform Architecture (suite_edition.h)
 *  Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 *  SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 * ============================================================================
 *  Isolates incompatible vehicle bus timings, immobilizer EEPROM maps, and
 *  flash memory guards into three platform-code editions built on the shared
 *  GunkDong COBS / BLE 5.0 / USB-C / SAE J2534 / ISO 22900-2 / blkx_stage /
 *  Gunk68K core:
 *
 *    1. SUITE_EDITION_9440_9460 -> GunkDongleSuite_9440.exe (ACTIVE PRODUCTION)
 *       2003-2014 9440 & 2006-2010 9460 Dual-CAN Platforms
 *       500 kbps P-Bus + 33.333 kbps SW-CAN I-Bus (12V HVWU), Renesas M16C
 *       03_CIM (12842079AA + MOD749 + DID 0xF8 Data-Flash Registry) & 512 B
 *       93LC66A security architecture.
 *
 *    2. SUITE_EDITION_9400_9600 -> GunkDongleSuite_9400_9600.exe (PHASE 2)
 *       1998-2010 9600 & 1998-2003 9400 Dual-K-Line Platforms
 *       500 kbps P-Bus (T7 / T5), 47.619 kbps I-Bus, Dual Isolated 10.4 kbps
 *       KWP2000 / 5-baud KW82 K-Line on OBD Pin 7 & Pin 8. Strictly excludes
 *       9440 M16C $A5/$34 flash routines.
 *
 *    3. SUITE_EDITION_EU_EPSILON -> GunkDongleSuite_EUEpsilon.exe (PHASE 3)
 *       2002-2014 EU-Epsilon & Gamma CAN / SW-CAN Platforms
 *       500 kbps HS-CAN + 95.238 kbps MS-CAN + 33.333 kbps SW-CAN + Pin 7/12
 *       K-Line. Isolates 1 KB 93LC76 / HC912/9S12 column modules, body-control
 *       immobilizers, and 4-digit numeric PIN workflows.
 * ============================================================================
 */
#pragma once
#ifndef GUNKDONGLE_SUITE_EDITION_H_
#define GUNKDONGLE_SUITE_EDITION_H_

#define SUITE_EDITION_9440_9460 1
#define SUITE_EDITION_9400_9600 2
#define SUITE_EDITION_EU_EPSILON 3

// Backward-compatible macro aliases for compile guards
#define SUITE_EDITION_93NG_BLS  SUITE_EDITION_9440_9460
#define SUITE_EDITION_95_OG93   SUITE_EDITION_9400_9600
#define SUITE_EDITION_OPEL      SUITE_EDITION_EU_EPSILON

#ifndef SUITE_ACTIVE_EDITION
#define SUITE_ACTIVE_EDITION    SUITE_EDITION_9440_9460
#endif

#define SUITE_VERSION_MAJOR         3
#define SUITE_VERSION_MINOR         0
#define SUITE_VERSION_PATCH         0
#define SUITE_VERSION_STR_A         "3.0.0"
#define SUITE_VERSION_STR_W        L"3.0.0"

#define SUITE_GUNKSPS_FULL_TITLE_A  "Background Calibrator & Standalone Programmer"
#define SUITE_GUNKSPS_FULL_TITLE_W L"Background Calibrator & Standalone Programmer"

#if (SUITE_ACTIVE_EDITION == SUITE_EDITION_9440_9460)
  #define SUITE_EDITION_EXE_NAME_A        "GunkDongleSuite_9440.exe"
  #define SUITE_EDITION_EXE_NAME_W       L"GunkDongleSuite_9440.exe"
  #define SUITE_EDITION_WINDOW_TITLE_W   L"Gunk Dongle Suite (9440 & 9460 Platform Edition)"
  #define SUITE_EDITION_BANNER_W         L"GUNK DONGLE SUITE \u2014 9440 & 9460 EDITION"
  #define SUITE_EDITION_PLATFORMS_W      L"2003\u20132014 9440 & 2006\u20132010 9460 Dual-CAN Platforms"
  #define SUITE_ENABLE_9440_M16C_CIM      1
  #define SUITE_ENABLE_95_OG93_KLINE      0
  #define SUITE_ENABLE_OPEL_CARPASS       0
  #define SUITE_PBUS_BITRATE_BPS          500000UL
  #define SUITE_IBUS_BITRATE_BPS          33333UL
#elif (SUITE_ACTIVE_EDITION == SUITE_EDITION_9400_9600)
  #define SUITE_EDITION_EXE_NAME_A        "GunkDongleSuite_9400_9600.exe"
  #define SUITE_EDITION_EXE_NAME_W       L"GunkDongleSuite_9400_9600.exe"
  #define SUITE_EDITION_WINDOW_TITLE_W   L"Gunk Dongle Suite (9400 & 9600 Dual-K-Line Edition)"
  #define SUITE_EDITION_BANNER_W         L"GUNK DONGLE SUITE \u2014 9400 & 9600 DUAL-K-LINE EDITION"
  #define SUITE_EDITION_PLATFORMS_W      L"1998\u20132010 9600 & 1998\u20132003 9400 Dual-K-Line Platforms"
  #define SUITE_ENABLE_9440_M16C_CIM      0
  #define SUITE_ENABLE_95_OG93_KLINE      1
  #define SUITE_ENABLE_OPEL_CARPASS       0
  #define SUITE_PBUS_BITRATE_BPS          500000UL
  #define SUITE_IBUS_BITRATE_BPS          47619UL
#elif (SUITE_ACTIVE_EDITION == SUITE_EDITION_EU_EPSILON)
  #define SUITE_EDITION_EXE_NAME_A        "GunkDongleSuite_EUEpsilon.exe"
  #define SUITE_EDITION_EXE_NAME_W       L"GunkDongleSuite_EUEpsilon.exe"
  #define SUITE_EDITION_WINDOW_TITLE_W   L"Gunk Dongle Suite (EU-Epsilon & Gamma Platform Edition)"
  #define SUITE_EDITION_BANNER_W         L"GUNK DONGLE SUITE \u2014 EU-EPSILON & GAMMA EDITION"
  #define SUITE_EDITION_PLATFORMS_W      L"2002\u20132014 EU-Epsilon & Gamma CAN / SW-CAN Platforms"
  #define SUITE_ENABLE_9440_M16C_CIM      0
  #define SUITE_ENABLE_95_OG93_KLINE      0
  #define SUITE_ENABLE_OPEL_CARPASS       1
  #define SUITE_PBUS_BITRATE_BPS          500000UL
  #define SUITE_IBUS_BITRATE_BPS          95238UL
#else
  #error "Unknown SUITE_ACTIVE_EDITION value"
#endif

#endif // GUNKDONGLE_SUITE_EDITION_H_
