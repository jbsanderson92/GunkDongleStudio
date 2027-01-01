/*
 * ============================================================================
 *  GunkSuite 3-Edition Vehicle Platform Architecture (suite_edition.h)
 *  Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 *  SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 * ============================================================================
 *  Isolates incompatible vehicle bus timings, immobilizer EEPROM maps, and
 *  flash memory guards into three focused suites built on the shared GunkDong
 *  COBS / BLE 5.0 / USB-C / SAE J2534 / 4 MB blkx_stage / Gunk68K core:
 *
 *    1. SUITE_EDITION_93NG_BLS -> DongleSuite93BLS.exe (ACTIVE PRODUCTION)
 *       2003-2014 Saab 9-3NG (YS3F / 9440) & Cadillac BLS (9460)
 *       500 kbps P-Bus + 33.333 kbps SW-CAN I-Bus (12V HVWU), Renesas M16C
 *       03_CIM (12842079AA + MOD749) & 512 B 93LC66A security architecture.
 *
 *    2. SUITE_EDITION_95_OG93  -> DongleSuite95OG93.exe (PHASE 2 PROFILE)
 *       1998-2010 Saab 9-5 (9600) & 1998-2003 OG 9-3 (9400)
 *       500 kbps P-Bus (Trionic 7 / Trionic 5), 47.619 kbps I-Bus, Dual
 *       10.4 kbps KWP2000 K-Line on OBD Pin 7 & Saab Pin 8 (TWICE, DICE, MIU,
 *       SID, ACC, Bosch ABS/ESP, Xenon AHL). Strictly excludes 9440 M16C $A5/$34.
 *
 *    3. SUITE_EDITION_OPEL     -> DongleSuiteOpel.exe (PHASE 3 PROFILE)
 *       Opel / Vauxhall Vectra C, Signum, Astra H, Zafira B, Corsa D
 *       500 kbps HS-CAN + 95.238 kbps MS-CAN + 33.333 kbps SW-CAN + Pin 7/12
 *       K-Line. Isolates 1 KB 93LC76 / Motorola HC912/9S12 CIMs, Corsa D BCM
 *       immobilizer, and 4-digit numeric CarPass PIN workflows.
 * ============================================================================
 */
#pragma once
#ifndef GUNKDONGLE_SUITE_EDITION_H_
#define GUNKDONGLE_SUITE_EDITION_H_

#define SUITE_EDITION_93NG_BLS  1
#define SUITE_EDITION_95_OG93   2
#define SUITE_EDITION_OPEL      3

#ifndef SUITE_ACTIVE_EDITION
#define SUITE_ACTIVE_EDITION    SUITE_EDITION_93NG_BLS
#endif

#define SUITE_VERSION_MAJOR         3
#define SUITE_VERSION_MINOR         0
#define SUITE_VERSION_PATCH         0
#define SUITE_VERSION_STR_A         "3.0.0"
#define SUITE_VERSION_STR_W        L"3.0.0"

#define SUITE_GUNKSPS_FULL_TITLE_A  "GunkSPS (Gunk Standalone Programming System)"
#define SUITE_GUNKSPS_FULL_TITLE_W L"GunkSPS (Gunk Standalone Programming System)"

#if (SUITE_ACTIVE_EDITION == SUITE_EDITION_93NG_BLS)
  #define SUITE_EDITION_EXE_NAME_A        "DongleSuite93BLS.exe"
  #define SUITE_EDITION_EXE_NAME_W       L"DongleSuite93BLS.exe"
  #define SUITE_EDITION_WINDOW_TITLE_W   L"Gunk Dongle 9-3NG & BLS Suite"
  #define SUITE_EDITION_BANNER_W         L"GUNK DONGLE 9-3NG & BLS SUITE"
  #define SUITE_EDITION_PLATFORMS_W      L"2003\u20132014 Saab 9-3NG (YS3F/9440) & Cadillac BLS (9460)"
  #define SUITE_ENABLE_9440_M16C_CIM      1
  #define SUITE_ENABLE_95_OG93_KLINE      0
  #define SUITE_ENABLE_OPEL_CARPASS       0
  #define SUITE_PBUS_BITRATE_BPS          500000UL
  #define SUITE_IBUS_BITRATE_BPS          33333UL
#elif (SUITE_ACTIVE_EDITION == SUITE_EDITION_95_OG93)
  #define SUITE_EDITION_EXE_NAME_A        "DongleSuite95OG93.exe"
  #define SUITE_EDITION_EXE_NAME_W       L"DongleSuite95OG93.exe"
  #define SUITE_EDITION_WINDOW_TITLE_W   L"Gunk Dongle 9-5 & OG 9-3 Suite"
  #define SUITE_EDITION_BANNER_W         L"GUNK DONGLE 9-5 & OG 9-3 SUITE"
  #define SUITE_EDITION_PLATFORMS_W      L"1998\u20132010 Saab 9-5 (9600) & 1998\u20132003 OG 9-3 (9400)"
  #define SUITE_ENABLE_9440_M16C_CIM      0
  #define SUITE_ENABLE_95_OG93_KLINE      1
  #define SUITE_ENABLE_OPEL_CARPASS       0
  #define SUITE_PBUS_BITRATE_BPS          500000UL
  #define SUITE_IBUS_BITRATE_BPS          47619UL
#elif (SUITE_ACTIVE_EDITION == SUITE_EDITION_OPEL)
  #define SUITE_EDITION_EXE_NAME_A        "DongleSuiteOpel.exe"
  #define SUITE_EDITION_EXE_NAME_W       L"DongleSuiteOpel.exe"
  #define SUITE_EDITION_WINDOW_TITLE_W   L"Gunk Dongle Opel & Vauxhall Suite"
  #define SUITE_EDITION_BANNER_W         L"GUNK DONGLE OPEL & VAUXHALL SUITE"
  #define SUITE_EDITION_PLATFORMS_W      L"Opel / Vauxhall Vectra C, Signum, Astra H, Zafira B & Corsa D"
  #define SUITE_ENABLE_9440_M16C_CIM      0
  #define SUITE_ENABLE_95_OG93_KLINE      0
  #define SUITE_ENABLE_OPEL_CARPASS       1
  #define SUITE_PBUS_BITRATE_BPS          500000UL
  #define SUITE_IBUS_BITRATE_BPS          95238UL
#else
  #error "Unknown SUITE_ACTIVE_EDITION value"
#endif

#endif // GUNKDONGLE_SUITE_EDITION_H_
