/*
 * ============================================================================
 *  Gunk68K(TM) v3.0.0 - Standalone Windows Tech 2 68332 + CANdi 68331 VM
 *  Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 *  SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 * ============================================================================
 *  - Clean-Room Dual-CPU Motorola 68332 + CANdi 68331 Emulator (MIT Musashi core)
 *  - ZERO embedded GM/Saab ROMs, tech2.bin bytes, .gbf calibrations, or step tables
 *  - Non-destructive 32 MB tech2.bin import -> %LOCALAPPDATA%\GunkSuite\tech2\gunk_tech2_work.bin
 *    with instant-reset 4 KB Copy-on-Write (.cow) sector delta overlay
 *  - Crisp Win32 / GDI+ 320x240 scaled VFD display (Night Panel Green / Amber / Nordic Blue)
 *  - Full mouse + keyboard Tech 2 keypad (SF1..SF4, F0..F9, Arrows, ENTER, EXIT, MORE, PWR)
 *  - Top-right USB / BLE link pill + dual-color Amber TX (#FF9F0A) / Emerald RX (#30FF70) P/I/K HUD
 *  - Direct GunkDong COBS hardware transport (--port COMx & --ble) + In-Process Virtual TIS
 *    (Zero-Click Automatic Offline SAS + Standalone Programmer with GDJ2 4 MB blkx_stage handoff)
 * ============================================================================
 */
#include "gunk68k_res.h"
#include "gunk_virtual_tis.h"
#include "gunk_workspace_prep.h"
#include "studio_backend.h"
#include "studio_globaltis_import.h"
#include "studio_local_vault_ui.h"
#include "studio_ownerdraw_ui.h"
#include "studio_sec_local.h"

extern "C" {
#include "musashi/m68k.h"
}

#include <commdlg.h>
#include <dwmapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

// ============================================================================
// VFD Color Palettes (Night Panel Green / Cockpit Amber / Nordic Blue)
// ============================================================================
struct VfdPalette {
  const wchar_t *name;
  uint32_t       fg_rgb;
  uint32_t       bg_rgb;
  Gdiplus::ARGB  bezel_bdr;
};

static constexpr VfdPalette kPalettes[3] = {
  { L"Night Panel Green",  0x18FF78UL, 0x061A0EUL, 0xFF18D860UL },
  { L"Cockpit Amber",  0xFF9F0AUL, 0x1A0E03UL, 0xFFFF9F0AUL },
  { L"Nordic Blue", 0xECFAFFUL, 0x00205EUL, 0xFF00C8FFUL },
};

static constexpr Gdiplus::ARGB kColBgMain    = 0xFF000000UL; // True Black AMOLED
static constexpr Gdiplus::ARGB kColBgHeader  = 0xFF0A0A0EUL;
static constexpr Gdiplus::ARGB kColBgCard    = 0xFF14141CUL;
static constexpr Gdiplus::ARGB kColBgBtn     = 0xFF1B1B26UL;
static constexpr Gdiplus::ARGB kColBgBtnHov  = 0xFF282838UL;
static constexpr Gdiplus::ARGB kColBdrCard   = 0xFF2A2A38UL;
static constexpr Gdiplus::ARGB kColTxtPri    = 0xFFF4F7FAUL;
static constexpr Gdiplus::ARGB kColTxtSec    = 0xFFA2ABB8UL;
static constexpr Gdiplus::ARGB kColAmberTx   = 0xFFFF9F0AUL; // TX Amber
static constexpr Gdiplus::ARGB kColEmeraldRx = 0xFF30FF70UL; // RX Emerald
static constexpr Gdiplus::ARGB kColCyanBle   = 0xFF00C8FFUL;

// ============================================================================
// Tech 2 Hardware Constants (Main 68332 + CANdi 68331)
// ============================================================================
static constexpr uint32_t A24             = 0x00FFFFFFUL;
static constexpr uint32_t FLASH_SIZE      = 0x00040000UL; // 256 KB Boot Flash
static constexpr uint32_t RAM_BASE        = 0x00100000UL;
static constexpr uint32_t RAM_SIZE        = 0x00100000UL; // 1 MB RAM
static constexpr uint32_t CARD_BASE       = 0x00200000UL;
static constexpr uint32_t CARD_WIN        = 0x00100000UL;
static constexpr uint32_t BANK_SIZE       = 0x00100000UL;
static constexpr uint32_t ERAM_BASE       = 0x00300000UL;
static constexpr uint32_t ERAM_SIZE       = 0x00100000UL; // 1 MB ERAM
static constexpr uint32_t RTC_BASE        = 0x00500000UL;
static constexpr uint32_t RTC_SIZE        = 0x00000800UL;
static constexpr uint32_t CS6_BASE        = 0x00600000UL;
static constexpr uint32_t CS6_SIZE        = 0x00100000UL;
static constexpr uint32_t CS6_BUF_SIZE    = 0x00010000UL;
static constexpr uint32_t KEY_BASE        = 0x00700000UL;
static constexpr uint32_t KEY_SIZE        = 0x00010000UL;
static constexpr uint32_t KEYPAD_REG      = 0x00600500UL;
static constexpr uint32_t PCMCIA_BANK_REG = 0x00600600UL;
static constexpr uint32_t SIM7            = 0x007FF000UL;
static constexpr uint32_t SIM_HI          = 0x00FFF000UL;
static constexpr uint32_t SIM_MASK        = 0x00000FFFUL;

static constexpr uint16_t OFF_PICR        = 0x0A22U;
static constexpr uint16_t OFF_PITR        = 0x0A24U;
static constexpr uint16_t OFF_SCSR        = 0x0C0CU;
static constexpr uint16_t OFF_SCDR        = 0x0C0EU;
static constexpr uint16_t OFF_SPCR0       = 0x0C18U;
static constexpr uint16_t OFF_SPCR1       = 0x0C1AU;

static constexpr uint32_t CANDI_ROM_BASE  = 0x00010000UL;
static constexpr size_t   CANDI_ROM_SIZE  = 0x00010000UL;
static constexpr uint32_t CANDI_RAM_BASE  = 0x00100000UL;
static constexpr size_t   CANDI_RAM_SIZE  = 0x00040000UL;
static constexpr uint32_t CANDI_ENTRY_PC  = 0x00010040UL;
static constexpr uint32_t CANDI_INV_BASE  = 0x00004000UL;
static constexpr size_t   CANDI_INV_SIZE  = 203U;

// ============================================================================
// SED1335 320x240 Display Controller
// ============================================================================
static uint8_t getBuiltinFontRow(uint8_t c, uint8_t row) {
  if (row >= 8U) return 0U;
  switch (c) {
    case 'A': { static const uint8_t g[8]={0,0x18,0x3c,0x66,0x7e,0x66,0x66,0}; return g[row]; }
    case 'B': { static const uint8_t g[8]={0,0x7c,0x66,0x7c,0x66,0x66,0x7c,0}; return g[row]; }
    case 'C': { static const uint8_t g[8]={0,0x3c,0x66,0x60,0x60,0x66,0x3c,0}; return g[row]; }
    case 'D': { static const uint8_t g[8]={0,0x78,0x6c,0x66,0x66,0x6c,0x78,0}; return g[row]; }
    case 'E': { static const uint8_t g[8]={0,0x7e,0x60,0x7c,0x60,0x60,0x7e,0}; return g[row]; }
    case 'F': { static const uint8_t g[8]={0,0x7e,0x60,0x7c,0x60,0x60,0x60,0}; return g[row]; }
    case 'G': { static const uint8_t g[8]={0,0x3c,0x66,0x60,0x6e,0x66,0x3c,0}; return g[row]; }
    case 'H': { static const uint8_t g[8]={0,0x66,0x66,0x7e,0x66,0x66,0x66,0}; return g[row]; }
    case 'I': { static const uint8_t g[8]={0,0x3c,0x18,0x18,0x18,0x18,0x3c,0}; return g[row]; }
    case 'J': { static const uint8_t g[8]={0,0x1e,0x0c,0x0c,0x0c,0x6c,0x38,0}; return g[row]; }
    case 'K': { static const uint8_t g[8]={0,0x66,0x6c,0x78,0x78,0x6c,0x66,0}; return g[row]; }
    case 'L': { static const uint8_t g[8]={0,0x60,0x60,0x60,0x60,0x60,0x7e,0}; return g[row]; }
    case 'M': { static const uint8_t g[8]={0,0x63,0x77,0x7f,0x6b,0x63,0x63,0}; return g[row]; }
    case 'N': { static const uint8_t g[8]={0,0x66,0x76,0x7e,0x6e,0x66,0x66,0}; return g[row]; }
    case 'O': { static const uint8_t g[8]={0,0x3c,0x66,0x66,0x66,0x66,0x3c,0}; return g[row]; }
    case 'P': { static const uint8_t g[8]={0,0x7c,0x66,0x66,0x7c,0x60,0x60,0}; return g[row]; }
    case 'Q': { static const uint8_t g[8]={0,0x3c,0x66,0x66,0x66,0x6c,0x36,0}; return g[row]; }
    case 'R': { static const uint8_t g[8]={0,0x7c,0x66,0x66,0x7c,0x6c,0x66,0}; return g[row]; }
    case 'S': { static const uint8_t g[8]={0,0x3c,0x66,0x30,0x0c,0x66,0x3c,0}; return g[row]; }
    case 'T': { static const uint8_t g[8]={0,0x7e,0x18,0x18,0x18,0x18,0x18,0}; return g[row]; }
    case 'U': { static const uint8_t g[8]={0,0x66,0x66,0x66,0x66,0x66,0x3c,0}; return g[row]; }
    case 'V': { static const uint8_t g[8]={0,0x66,0x66,0x66,0x66,0x3c,0x18,0}; return g[row]; }
    case 'W': { static const uint8_t g[8]={0,0x63,0x63,0x6b,0x7f,0x77,0x63,0}; return g[row]; }
    case 'X': { static const uint8_t g[8]={0,0x66,0x66,0x3c,0x18,0x3c,0x66,0}; return g[row]; }
    case 'Y': { static const uint8_t g[8]={0,0x66,0x66,0x3c,0x18,0x18,0x18,0}; return g[row]; }
    case 'Z': { static const uint8_t g[8]={0,0x7e,0x0c,0x18,0x30,0x60,0x7e,0}; return g[row]; }
    case 'a': { static const uint8_t g[8]={0,0,0x3c,0x06,0x3e,0x66,0x3e,0}; return g[row]; }
    case 'b': { static const uint8_t g[8]={0,0x60,0x60,0x7c,0x66,0x66,0x7c,0}; return g[row]; }
    case 'c': { static const uint8_t g[8]={0,0,0x3c,0x60,0x60,0x60,0x3c,0}; return g[row]; }
    case 'd': { static const uint8_t g[8]={0,0x06,0x06,0x3e,0x66,0x66,0x3e,0}; return g[row]; }
    case 'e': { static const uint8_t g[8]={0,0,0x3c,0x66,0x7e,0x60,0x3c,0}; return g[row]; }
    case 'f': { static const uint8_t g[8]={0,0x1c,0x30,0x7c,0x30,0x30,0x30,0}; return g[row]; }
    case 'g': { static const uint8_t g[8]={0,0,0x3e,0x66,0x66,0x3e,0x06,0x7c}; return g[row]; }
    case 'h': { static const uint8_t g[8]={0,0x60,0x60,0x7c,0x66,0x66,0x66,0}; return g[row]; }
    case 'i': { static const uint8_t g[8]={0,0x18,0,0x38,0x18,0x18,0x3c,0}; return g[row]; }
    case 'j': { static const uint8_t g[8]={0,0x0c,0,0x0c,0x0c,0x0c,0x4c,0x38}; return g[row]; }
    case 'k': { static const uint8_t g[8]={0,0x60,0x60,0x66,0x6c,0x78,0x66,0}; return g[row]; }
    case 'l': { static const uint8_t g[8]={0,0x38,0x18,0x18,0x18,0x18,0x3c,0}; return g[row]; }
    case 'm': { static const uint8_t g[8]={0,0,0x66,0x7f,0x7f,0x6b,0x63,0}; return g[row]; }
    case 'n': { static const uint8_t g[8]={0,0,0x7c,0x66,0x66,0x66,0x66,0}; return g[row]; }
    case 'o': { static const uint8_t g[8]={0,0,0x3c,0x66,0x66,0x66,0x3c,0}; return g[row]; }
    case 'p': { static const uint8_t g[8]={0,0,0x7c,0x66,0x66,0x7c,0x60,0x60}; return g[row]; }
    case 'q': { static const uint8_t g[8]={0,0,0x3e,0x66,0x66,0x3e,0x06,0x06}; return g[row]; }
    case 'r': { static const uint8_t g[8]={0,0,0x3c,0x66,0x60,0x60,0x60,0}; return g[row]; }
    case 's': { static const uint8_t g[8]={0,0,0x3e,0x60,0x3c,0x06,0x7c,0}; return g[row]; }
    case 't': { static const uint8_t g[8]={0,0x18,0x7c,0x18,0x18,0x18,0x0c,0}; return g[row]; }
    case 'u': { static const uint8_t g[8]={0,0,0x66,0x66,0x66,0x66,0x3e,0}; return g[row]; }
    case 'v': { static const uint8_t g[8]={0,0,0x66,0x66,0x66,0x3c,0x18,0}; return g[row]; }
    case 'w': { static const uint8_t g[8]={0,0,0x63,0x6b,0x7f,0x3e,0x1c,0}; return g[row]; }
    case 'x': { static const uint8_t g[8]={0,0,0x66,0x3c,0x18,0x3c,0x66,0}; return g[row]; }
    case 'y': { static const uint8_t g[8]={0,0,0x66,0x66,0x66,0x3e,0x06,0x7c}; return g[row]; }
    case 'z': { static const uint8_t g[8]={0,0,0x7e,0x0c,0x18,0x30,0x7e,0}; return g[row]; }
    case '0': { static const uint8_t g[8]={0,0x3c,0x66,0x6e,0x76,0x66,0x3c,0}; return g[row]; }
    case '1': { static const uint8_t g[8]={0,0x18,0x38,0x18,0x18,0x18,0x7e,0}; return g[row]; }
    case '2': { static const uint8_t g[8]={0,0x3c,0x66,0x0c,0x18,0x30,0x7e,0}; return g[row]; }
    case '3': { static const uint8_t g[8]={0,0x7e,0x0c,0x18,0x0c,0x66,0x3c,0}; return g[row]; }
    case '4': { static const uint8_t g[8]={0,0x0c,0x1c,0x3c,0x6c,0x7e,0x0c,0}; return g[row]; }
    case '5': { static const uint8_t g[8]={0,0x7e,0x60,0x7c,0x06,0x66,0x3c,0}; return g[row]; }
    case '6': { static const uint8_t g[8]={0,0x3c,0x60,0x7c,0x66,0x66,0x3c,0}; return g[row]; }
    case '7': { static const uint8_t g[8]={0,0x7e,0x06,0x0c,0x18,0x30,0x30,0}; return g[row]; }
    case '8': { static const uint8_t g[8]={0,0x3c,0x66,0x3c,0x66,0x66,0x3c,0}; return g[row]; }
    case '9': { static const uint8_t g[8]={0,0x3c,0x66,0x3e,0x06,0x0c,0x38,0}; return g[row]; }
    case '.': { static const uint8_t g[8]={0,0,0,0,0,0,0x18,0}; return g[row]; }
    case ':': { static const uint8_t g[8]={0,0,0x18,0,0x18,0,0,0}; return g[row]; }
    case '-': { static const uint8_t g[8]={0,0,0,0x7e,0,0,0,0}; return g[row]; }
    case '_': { static const uint8_t g[8]={0,0,0,0,0,0,0x7e,0}; return g[row]; }
    case '/': { static const uint8_t g[8]={0,0x06,0x0c,0x18,0x30,0x60,0,0}; return g[row]; }
    case '[': { static const uint8_t g[8]={0,0x1c,0x10,0x10,0x10,0x10,0x1c,0}; return g[row]; }
    case ']': { static const uint8_t g[8]={0,0x38,0x08,0x08,0x08,0x08,0x38,0}; return g[row]; }
    case '(': { static const uint8_t g[8]={0,0x0c,0x18,0x18,0x18,0x0c,0,0}; return g[row]; }
    case ')': { static const uint8_t g[8]={0,0x30,0x18,0x18,0x18,0x30,0,0}; return g[row]; }
    case '>': { static const uint8_t g[8]={0,0x60,0x30,0x18,0x30,0x60,0,0}; return g[row]; }
    case '<': { static const uint8_t g[8]={0,0x06,0x0c,0x18,0x0c,0x06,0,0}; return g[row]; }
    case '!': { static const uint8_t g[8]={0,0x18,0x18,0x18,0x18,0,0x18,0}; return g[row]; }
    case '?': { static const uint8_t g[8]={0,0x3c,0x66,0x0c,0x18,0,0x18,0}; return g[row]; }
    case '+': { static const uint8_t g[8]={0,0x18,0x18,0x7e,0x18,0x18,0,0}; return g[row]; }
    case '=': { static const uint8_t g[8]={0,0,0x7e,0,0x7e,0,0,0}; return g[row]; }
    case '*': { static const uint8_t g[8]={0,0,0x28,0x10,0x28,0,0,0}; return g[row]; }
    case '%': { static const uint8_t g[8]={0,0x62,0x64,0x08,0x10,0x26,0x46,0}; return g[row]; }
    case '#': { static const uint8_t g[8]={0,0x24,0x7e,0x24,0x7e,0x24,0,0}; return g[row]; }
    case '$': { static const uint8_t g[8]={0,0x18,0x3e,0x60,0x3c,0x06,0x7c,0x18}; return g[row]; }
    default:  return 0U;
  }
}

struct Sed1335 {
  std::array<uint8_t, 65536> vram{};
  uint32_t cursor       = 0U;
  uint8_t  cmd          = 0U;
  uint8_t  params[16]{};
  uint8_t  param_len    = 0U;
  uint8_t  params_left  = 0U;
  uint8_t  status       = 0x00U;
  uint32_t data_wr      = 0U;
  uint32_t sad1         = 0x0000U;
  uint32_t sad2         = 0x1000U;
  uint32_t ap           = 40U;
  uint8_t  fx           = 8U;
  uint8_t  fy           = 8U;
  uint8_t  system_set   = 0x30U;
  uint16_t cgram_addr   = 0U;
  uint8_t  overlay_mode = 0U;
  uint8_t  cursor_dir   = 0U;
  bool     display_on   = true;
  uint8_t  display_mode = 0x14U;
  uint8_t  read_phase   = 0U;
  std::atomic<bool> dirty{true};

  void reset() {
    vram.fill(0U);
    cursor = 0U; cmd = 0U; param_len = 0U; params_left = 0U; status = 0U;
    data_wr = 0U; sad1 = 0U; sad2 = 0x1000U; ap = 40U; fx = 8U; fy = 8U;
    system_set = 0x30U; cgram_addr = 0U; overlay_mode = 0U; cursor_dir = 0U;
    display_on = true; display_mode = 0x14U; read_phase = 0U;
    dirty.store(true);
  }

  void advanceCursor() {
    int32_t delta = 1;
    switch (cursor_dir) {
      case 0:  delta =  1; break;
      case 1:  delta = -1; break;
      case 2:  delta = -static_cast<int32_t>(ap); break;
      default: delta =  static_cast<int32_t>(ap); break;
    }
    cursor = static_cast<uint32_t>(static_cast<int32_t>(cursor) + delta) & 0xFFFFU;
  }

  void writeCmd(uint8_t v) {
    if (cmd == 0x44U && param_len > 0U && params_left > 0U) {
      if (param_len >= 2U) sad1 = static_cast<uint32_t>(params[0]) | (static_cast<uint32_t>(params[1]) << 8U);
      if (param_len == 3U) sad2 = sad1;
      else if (param_len >= 5U) sad2 = static_cast<uint32_t>(params[3]) | (static_cast<uint32_t>(params[4]) << 8U);
      dirty.store(true);
    }
    if (v >= 0x4CU && v <= 0x4FU) cursor_dir = v & 3U;
    if (v == 0x58U) { display_on = false; dirty.store(true); }
    if (v == 0x59U) { display_on = true;  dirty.store(true); }
    cmd        = v;
    param_len  = 0U;
    read_phase = 0U;
    switch (v) {
      case 0x40U: params_left = 8U; break;
      case 0x44U: params_left = 6U; break;
      case 0x46U: params_left = 2U; break;
      case 0x58U: case 0x59U: case 0x5AU: case 0x5BU: params_left = 1U; break;
      case 0x5CU: case 0x5DU: params_left = 2U; break;
      default:    params_left = 0U; break;
    }
  }

  uint8_t readData() {
    if (cmd == 0x47U) {
      if (read_phase == 0U) { read_phase = 1U; return static_cast<uint8_t>(cursor & 0xFFU); }
      read_phase = 0U;
      return static_cast<uint8_t>((cursor >> 8U) & 0xFFU);
    }
    if (cmd == 0x43U) {
      const uint8_t val = vram[cursor & 0xFFFFU];
      advanceCursor();
      return val;
    }
    return 0x00U;
  }

  void writeData(uint8_t v) {
    ++data_wr;
    if (params_left > 0U) {
      if (param_len < sizeof(params)) params[param_len++] = v;
      --params_left;
      if (cmd == 0x40U && param_len == 8U) {
        system_set = params[0];
        fx = (params[1] & 0x07U) + 1U;
        fy = (params[2] & 0x1FU) + 1U;
        ap = static_cast<uint32_t>(params[6]) | (static_cast<uint32_t>(params[7]) << 8U);
        if (ap == 0U) ap = 40U;
        dirty.store(true);
      } else if (cmd == 0x44U) {
        if (param_len == 2U) { sad1 = static_cast<uint32_t>(params[0]) | (static_cast<uint32_t>(params[1]) << 8U); dirty.store(true); }
        if (param_len == 5U) { sad2 = static_cast<uint32_t>(params[3]) | (static_cast<uint32_t>(params[4]) << 8U); dirty.store(true); }
      } else if (cmd == 0x5BU) {
        overlay_mode = params[0]; dirty.store(true);
      } else if (cmd == 0x5CU && param_len == 2U) {
        cgram_addr = static_cast<uint16_t>(params[0]) | (static_cast<uint16_t>(params[1]) << 8U); dirty.store(true);
      } else if (cmd == 0x59U && param_len >= 1U) {
        display_mode = params[0]; dirty.store(true);
      } else if (cmd == 0x46U && param_len == 2U) {
        cursor = static_cast<uint32_t>(params[0]) | (static_cast<uint32_t>(params[1]) << 8U);
      }
      return;
    }
    if (cmd != 0x42U) return;
    vram[cursor & 0xFFFFU] = v;
    advanceCursor();
    dirty.store(true);
  }

  void renderMono320x240(uint8_t outMono[240 * 40]) const {
    std::memset(outMono, 0, 240U * 40U);
    if (!display_on || data_wr == 0U) return;

    const uint32_t effAp  = (ap > 0U) ? ap : 40U;
    const uint8_t  effFx  = (fx >= 1U && fx <= 8U) ? fx : 8U;
    const uint8_t  effFy  = (fy >= 1U) ? fy : 8U;
    const bool     l1_on  = (display_mode & 0x0CU) != 0U;
    const bool     l1_gfx = (overlay_mode & 0x04U) != 0U;
    const bool     l2_on  = ((display_mode & 0x30U) != 0U) && (sad2 != sad1);
    const bool     use_cg = (system_set & 1U) != 0U;
    const uint32_t cg_str = (effFy <= 8U) ? 8U : 16U;
    const uint8_t  comb   = (l1_on && l2_on) ? (overlay_mode & 3U) : 0U;

    for (int y = 0; y < 240; ++y) {
      uint8_t *dstRow       = outMono + y * 40;
      const uint32_t l1Base = l1_gfx ? (sad1 + static_cast<uint32_t>(y) * effAp)
                                     : (sad1 + static_cast<uint32_t>(y / effFy) * effAp);
      const uint32_t l2Base = sad2 + static_cast<uint32_t>(y) * effAp;
      const uint8_t  glyphY = static_cast<uint8_t>(y % effFy);

      for (int col = 0; col < 40; ++col) {
        if (effFx == 8U) {
          uint8_t b1 = 0U;
          if (l1_on) {
            if (l1_gfx) {
              b1 = vram[(l1Base + col) & 0xFFFFU];
            } else {
              const uint8_t ch = vram[(l1Base + col) & 0xFFFFU];
              if (use_cg && glyphY < cg_str) {
                b1 = vram[(cgram_addr + static_cast<uint32_t>(ch) * cg_str + glyphY) & 0xFFFFU];
              } else if (glyphY < 8U) {
                b1 = getBuiltinFontRow(ch, glyphY);
              }
            }
          }
          const uint8_t b2 = l2_on ? vram[(l2Base + col) & 0xFFFFU] : 0U;
          if (!l1_on || !l2_on) dstRow[col] = b1 | b2;
          else if (comb == 1U)  dstRow[col] = b1 ^ b2;
          else if (comb == 2U)  dstRow[col] = b1 & b2;
          else                  dstRow[col] = b1 | b2;
        } else {
          uint8_t outB = 0U;
          for (int bit = 0; bit < 8; ++bit) {
            const int x = col * 8 + bit;
            bool p1 = false;
            if (l1_on) {
              if (l1_gfx) {
                p1 = ((vram[(l1Base + (x >> 3)) & 0xFFFFU] & (0x80U >> (x & 7))) != 0U);
              } else {
                const uint8_t ch = vram[(l1Base + (x / effFx)) & 0xFFFFU];
                const uint8_t b  = static_cast<uint8_t>(7U - (x % effFx));
                if (use_cg && glyphY < cg_str) {
                  p1 = ((vram[(cgram_addr + static_cast<uint32_t>(ch) * cg_str + glyphY) & 0xFFFFU] >> b) & 1U) != 0U;
                } else if (glyphY < 8U) {
                  p1 = ((getBuiltinFontRow(ch, glyphY) >> b) & 1U) != 0U;
                }
              }
            }
            const bool p2 = l2_on ? (((vram[(l2Base + (x >> 3)) & 0xFFFFU] & (0x80U >> (x & 7))) != 0U)) : false;
            bool px = false;
            if (!l1_on || !l2_on) px = p1 || p2;
            else if (comb == 1U)  px = p1 ^ p2;
            else if (comb == 2U)  px = p1 && p2;
            else                  px = p1 || p2;
            if (px) outB |= static_cast<uint8_t>(0x80U >> bit);
          }
          dstRow[col] = outB;
        }
      }
    }
  }
};

// ============================================================================
// Tech 2 16550 UART + CANdi SCI + 3x SJA1000 Peripheral Model
// ============================================================================
static constexpr uint16_t BREAK_MARKER = 0x100U;

struct Uart16550 {
  uint8_t             regs[8]{};
  uint8_t             divisor[2]{};
  uint8_t             tx[1024]{};
  size_t              txLen    = 0U;
  std::deque<uint16_t> rx;
  bool                txIrq    = false;
  bool                lineAck  = false;
  bool                activity = false;

  void reset() {
    std::memset(regs, 0, sizeof(regs));
    std::memset(divisor, 0, sizeof(divisor));
    txLen = 0U; rx.clear(); txIrq = false; lineAck = false; activity = false;
  }

  uint8_t interruptId() const {
    const uint8_t ier = regs[1];
    if ((ier & 4U) != 0U && !rx.empty() && rx.front() == BREAK_MARKER && !lineAck) return 6U;
    if ((ier & 1U) != 0U && !rx.empty()) return 4U;
    if ((ier & 2U) != 0U && txIrq) return 2U;
    return 1U;
  }

  bool irq() const { return (interruptId() & 1U) == 0U; }

  uint8_t read(uint32_t address) {
    const size_t idx = static_cast<size_t>((address >> 1U) & 7U);
    if ((regs[3] & 0x80U) != 0U && idx < 2U) return divisor[idx];
    switch (idx) {
      case 0: {
        lineAck = false;
        if (rx.empty()) return 0U;
        const uint16_t ev = rx.front();
        rx.pop_front();
        if (ev != BREAK_MARKER && txLen == 0U && (rx.empty() || rx.front() == BREAK_MARKER)) activity = true;
        return (ev != BREAK_MARKER) ? static_cast<uint8_t>(ev & 0xFFU) : 0U;
      }
      case 2: {
        const uint8_t id = interruptId();
        if (id == 2U) txIrq = false;
        return id;
      }
      case 5: {
        const uint8_t line = (!rx.empty() && rx.front() == BREAK_MARKER && !lineAck) ? 0x18U : 0U;
        lineAck = true;
        return static_cast<uint8_t>(0x60U | (rx.empty() ? 0U : 1U) | line);
      }
      default: return regs[idx];
    }
  }

  bool write(uint32_t address, uint8_t value, std::vector<uint8_t> &outFrame) {
    outFrame.clear();
    const size_t idx = static_cast<size_t>((address >> 1U) & 7U);
    if ((regs[3] & 0x80U) != 0U && idx < 2U) { divisor[idx] = value; return false; }
    bool hasFrame = false;
    switch (idx) {
      case 0:
        if ((regs[3] & 0x3FU) == 0x3FU && value == 0U) {
          activity = true;
          outFrame.assign(tx, tx + txLen);
          txLen    = 0U;
          hasFrame = true;
        } else if ((regs[4] & 0x10U) != 0U) {
          rx.push_back(value);
        } else if (txLen < sizeof(tx)) {
          if (txLen == 0U) activity = false;
          tx[txLen++] = value;
        }
        txIrq = true;
        break;
      case 1:
        if ((value & 2U) != 0U && (regs[1] & 2U) == 0U) txIrq = true;
        regs[1] = value;
        break;
      case 2:
        rx.clear(); txLen = 0U; lineAck = false; activity = true;
        break;
      case 3:
        if ((value & 0x40U) != 0U && (regs[3] & 0x40U) == 0U) {
          activity = true;
          outFrame.assign(tx, tx + txLen);
          txLen    = 0U;
          hasFrame = true;
        }
        regs[3] = value;
        break;
      default:
        regs[idx] = value;
        break;
    }
    return hasFrame;
  }
};

struct CandiSci {
  std::deque<uint16_t> input;
  std::deque<uint16_t> events;
  uint16_t status      = 0x0180U;
  uint8_t  rxByte      = 0U;
  uint64_t nextRxCyc   = 0ULL;
  uint64_t txDoneCyc   = 0ULL;
  bool     txBusy      = false;
  bool     pendingBrk  = false;
  uint8_t  pendingData = 0U;

  void reset() {
    input.clear(); events.clear();
    status = 0x0180U; rxByte = 0U; nextRxCyc = 0ULL; txDoneCyc = 0ULL;
    txBusy = false; pendingBrk = false; pendingData = 0U;
  }

  bool queueFrame(const uint8_t *data, size_t len) {
    for (size_t i = 0U; i < len; ++i) input.push_back(data[i]);
    input.push_back(BREAK_MARKER);
    return true;
  }

  uint16_t readStatus() { return status; }
  uint8_t  readData() {
    status &= static_cast<uint16_t>(~0x005FU);
    return rxByte;
  }
  void sendBreak() { pendingBrk = true; }

  bool writeData(uint8_t val, uint64_t nowCyc, uint64_t charCyc) {
    pendingData = val;
    txBusy      = true;
    status     &= static_cast<uint16_t>(~0x0180U);
    txDoneCyc   = nowCyc + std::max<uint64_t>(32ULL, charCyc);
    return true;
  }

  void advance(uint64_t nowCyc, uint16_t sccr1, uint64_t charCyc) {
    if (txBusy && nowCyc >= txDoneCyc) {
      txBusy  = false;
      status |= 0x0180U;
      events.push_back(pendingData);
      if (pendingBrk) {
        pendingBrk = false;
        events.push_back(BREAK_MARKER);
      }
    }
    if ((sccr1 & 4U) != 0U && !input.empty() && (status & 0x0040U) == 0U && nowCyc >= nextRxCyc) {
      const uint16_t ev = input.front();
      input.pop_front();
      if (ev == BREAK_MARKER) {
        rxByte  = 0U;
        status |= 0x0042U;
      } else {
        rxByte  = static_cast<uint8_t>(ev & 0xFFU);
        status |= 0x0040U;
      }
      nextRxCyc = nowCyc + std::max<uint64_t>(32ULL, charCyc);
    }
  }

  bool interrupt(uint16_t sccr1) const {
    if ((sccr1 & 0x0020U) != 0U && (status & 0x0040U) != 0U) return true;
    if ((sccr1 & 0x0080U) != 0U && (status & 0x0100U) != 0U) return true;
    if ((sccr1 & 0x0040U) != 0U && (status & 0x0080U) != 0U) return true;
    return false;
  }
};

struct CandiPeripherals {
  uint8_t  regs[0x700]{};
  uint16_t gptCounter       = 0U;
  uint16_t gptPrescaler     = 0U;
  uint64_t gptOverflowEpoch = 0ULL;
  uint64_t gptOverflowReadEpoch = 0ULL;
  bool     gptOverflowReadValid = false;
  bool     gptCprWritten    = false;
  uint64_t nowCyc           = 0ULL;
  bool     pitHasDeadline   = false;
  bool     pitPending       = false;
  uint64_t pitDeadline      = 0ULL;
  CandiSci serial{};

  void reset() {
    std::memset(regs, 0, sizeof(regs));
    gptCounter = 0U; gptPrescaler = 0U; gptOverflowEpoch = 0ULL;
    gptOverflowReadEpoch = 0ULL; gptOverflowReadValid = false; gptCprWritten = false;
    nowCyc = 0ULL; pitHasDeadline = false; pitPending = false; pitDeadline = 0ULL;
    serial.reset();
    regs[0x148U] = 0U; regs[0x149U] = 5U; regs[0x14AU] = 0x78U; regs[0x14BU] = 0x70U;
  }

  uint16_t word(uint32_t off) const {
    return static_cast<uint16_t>((static_cast<uint16_t>(regs[off]) << 8U) | regs[off + 1U]);
  }

  uint64_t charCycles() const {
    const uint16_t br = word(0x308U) & 0x1FFFU;
    return (br > 0U) ? (static_cast<uint64_t>(br) * 320ULL) : 512ULL;
  }

  bool externalIrqEnabled(uint8_t lvl) const {
    if (lvl == 4U) return (regs[0x11FU] & 0x10U) != 0U;
    if (lvl == 3U) return (regs[0x11FU] & 0x08U) != 0U;
    if (lvl == 2U) return (regs[0x11FU] & 0x04U) != 0U;
    return false;
  }

  bool wakeControlSelected() const {
    return (regs[0x316U] == 0U) && ((regs[0x315U] & 3U) == 2U) && ((regs[0x317U] & 3U) == 3U);
  }

  void advance(uint64_t now) {
    const uint64_t elapsed = (now >= nowCyc) ? (now - nowCyc) : 0ULL;
    if ((word(0U) & 0x9000U) == 0U) {
      const uint8_t cpr = regs[0x21U] & 7U;
      if (cpr < 7U) {
        const uint64_t divisor = 4ULL << cpr;
        const uint64_t ticks   = ((gptPrescaler % divisor) + elapsed) / divisor;
        const uint64_t total   = gptCounter + ticks;
        if ((total >> 16U) != 0ULL) {
          regs[0x23U] |= 0x80U;
          gptOverflowEpoch += (total >> 16U);
        }
        gptCounter = static_cast<uint16_t>(total);
      }
      gptPrescaler = static_cast<uint16_t>((gptPrescaler + elapsed) & 511U);
    }
    nowCyc = now;
    if ((word(0x300U) & 0x8000U) == 0U && (word(0x308U) & 0x1FFFU) != 0U) {
      serial.advance(now, word(0x30AU), charCycles());
    }
    const uint16_t pitr = word(0x124U);
    if ((pitr & 255U) == 0U) {
      pitHasDeadline = false; pitPending = false;
    } else {
      const uint64_t period = static_cast<uint64_t>(pitr & 255U) * 2048ULL * ((pitr & 0x100U) ? 512ULL : 1ULL);
      if (!pitHasDeadline) { pitHasDeadline = true; pitDeadline = now + period; }
      else if (now >= pitDeadline) { pitPending = true; pitDeadline = now + period; }
    }
  }

  bool interrupt(uint8_t &outLevel, uint32_t &outVec) const {
    outLevel = 0U; outVec = 0xFFFFFFFFUL;
    const uint8_t sciLvl = regs[0x304U] & 7U;
    if (sciLvl != 0U && (word(0x300U) & 0x8000U) == 0U && serial.interrupt(word(0x30AU))) {
      outLevel = sciLvl;
      outVec   = static_cast<uint32_t>(regs[0x305U] & 0xFEU);
    }
    const uint16_t picr = word(0x122U);
    const uint8_t pitLvl = static_cast<uint8_t>((picr >> 8U) & 7U);
    if (pitPending && pitLvl > outLevel) {
      outLevel = pitLvl;
      outVec   = static_cast<uint32_t>(picr & 255U);
    }
    const uint16_t icr = word(4U);
    const uint8_t gptLvl = static_cast<uint8_t>((icr >> 8U) & 7U);
    if ((regs[0x23U] & regs[0x21U] & 0x80U) != 0U &&
        (word(0U) & 0x8000U) == 0U && (word(0U) & 15U) != 0U && gptLvl > outLevel) {
      outLevel = gptLvl;
      outVec   = static_cast<uint32_t>((icr & 0xF0U) | (((icr >> 12U) == 9U) ? 0U : 9U));
    }
    return outLevel != 0U;
  }

  uint32_t acknowledge(uint8_t level) {
    uint8_t prio = 0U; uint32_t vec = 0xFFFFFFFFUL;
    if (interrupt(prio, vec) && prio == level) {
      if (pitPending && (word(0x122U) & 0x7FFU) == ((static_cast<uint16_t>(level) << 8U) | static_cast<uint16_t>(vec))) {
        pitPending = false;
      }
      return vec;
    }
    return 0xFFFFFFFFUL;
  }

  bool transmit(uint8_t val) {
    return ((word(0x30AU) & 8U) != 0U) &&
           ((word(0x308U) & 0x1FFFU) != 0U) &&
           serial.writeData(val, nowCyc, charCycles());
  }

  static bool isCfgReg(uint32_t a) {
    return (a >= 0xFFF900UL && a <= 0xFFF901UL) || (a >= 0xFFF904UL && a <= 0xFFF906UL) ||
           (a >= 0xFFF91EUL && a <= 0xFFF921UL) || (a >= 0xFFFA00UL && a <= 0xFFFA01UL) ||
           (a >= 0xFFFA14UL && a <= 0xFFFA17UL) || (a >= 0xFFFA1CUL && a <= 0xFFFA1FUL) ||
           (a >= 0xFFFA22UL && a <= 0xFFFA25UL) || (a >= 0xFFFA44UL && a <= 0xFFFA73UL) ||
           (a >= 0xFFFC00UL && a <= 0xFFFC01UL) || (a >= 0xFFFC04UL && a <= 0xFFFC05UL) ||
           (a >= 0xFFFC08UL && a <= 0xFFFC0BUL) || (a >= 0xFFFC16UL && a <= 0xFFFC17UL);
  }

  uint8_t read8(uint32_t addr) {
    if (isCfgReg(addr)) return regs[addr - 0xFFF900UL];
    switch (addr) {
      case 0xFFF90AUL: return static_cast<uint8_t>(gptCounter >> 8U);
      case 0xFFF90BUL: return static_cast<uint8_t>(gptCounter);
      case 0xFFF92CUL: return static_cast<uint8_t>(gptPrescaler >> 8U);
      case 0xFFF92DUL: return static_cast<uint8_t>(gptPrescaler);
      case 0xFFFC0CUL: return static_cast<uint8_t>(serial.readStatus() >> 8U);
      case 0xFFFC0DUL: return static_cast<uint8_t>(serial.readStatus());
      case 0xFFFC0EUL: return 0U;
      case 0xFFFC0FUL: return serial.readData();
      case 0xFFFC15UL: return (regs[0x316U] == 0U) ? (regs[0x315U] & regs[0x317U]) : 0U;
      case 0xFFF907UL: return (regs[0x1EU] == 0U) ? (regs[7U] & regs[6U]) : 0U;
      case 0xFFFA19UL:
      case 0xFFFA1BUL: return (regs[0x11FU] == 0U) ? (regs[0x119U] & regs[0x11DU]) : 0U;
      case 0xFFF922UL: return regs[0x22U];
      case 0xFFF923UL:
        gptOverflowReadValid = (regs[0x23U] & 0x80U) != 0U;
        gptOverflowReadEpoch = gptOverflowEpoch;
        return regs[0x23U];
      default: return 0U;
    }
  }

  void write8(uint32_t addr, uint8_t value) {
    if (addr == 0xFFFC0BUL && (value & 1U) != 0U && (regs[0x30BU] & 1U) == 0U) serial.sendBreak();
    if (addr == 0xFFFC05UL) regs[0x305U] = value | 1U;
    else if (addr == 0xFFF921UL) {
      const uint8_t cpr = gptCprWritten ? (regs[0x21U] & 7U) : (value & 7U);
      gptCprWritten = true;
      regs[0x21U] = (value & 0xF8U) | cpr;
    } else if (isCfgReg(addr) || addr == 0xFFF907UL || addr == 0xFFFC15UL) {
      regs[addr - 0xFFF900UL] = value;
    } else if (addr == 0xFFFA19UL || addr == 0xFFFA1BUL) {
      regs[0x119U] = value;
    } else if (addr == 0xFFF923UL) {
      if ((value & 0x80U) == 0U && gptOverflowReadValid && gptOverflowReadEpoch == gptOverflowEpoch) {
        regs[0x23U] &= static_cast<uint8_t>(~0x80U);
        gptOverflowReadValid = false;
      }
      regs[0x23U] &= static_cast<uint8_t>(value | 0x80U);
    } else if (addr == 0xFFF922UL) {
      regs[0x22U] &= value;
    }
  }
};

struct CandiCanTxReq {
  uint8_t  controller = 0U; // 0=P-Bus, 1=Mid, 2=I-Bus
  uint32_t ticket     = 0U;
  uint16_t canId      = 0U;
  uint8_t  dlc        = 0U;
  bool     hvWake     = false;
  uint8_t  data[8]{};
};

struct Sja1000 {
  uint8_t  regs[32]{};
  uint8_t  filter[8]{};
  uint8_t  ram[80]{};
  uint8_t  txBuf[13]{};
  uint8_t  rxLens[32]{};
  uint8_t  rxData[32][16]{};
  uint8_t  rxHead     = 0U;
  uint8_t  rxCount    = 0U;
  uint8_t  rxBytes    = 0U;
  uint32_t nextTicket = 1U;
  bool     hasPending = false;
  bool     dispatched = false;
  bool     hvWakeCap  = false;
  uint32_t pendTicket = 0U;
  uint16_t pendId     = 0U;
  uint8_t  pendDlc    = 0U;
  uint8_t  pendData[8]{};

  void reset() {
    std::memset(this, 0, sizeof(*this));
    regs[0] = 1U; regs[2] = 0x3CU; regs[13] = 96U; regs[31] = 5U;
    nextTicket = 1U;
  }

  bool pelican() const { return (regs[31] & 0x80U) != 0U; }
  bool inReset() const { return (regs[0] & 1U) != 0U; }

  uint8_t read(uint8_t off) {
    if (off == 0U) return regs[0] | (pelican() ? 0U : 0xE0U);
    if (!pelican()) {
      if (off == 1U) return 0xFFU;
      if (off >= 6U && off <= 8U && !inReset()) return 0xFFU;
      if ((off >= 2U && off <= 8U) || off == 31U) return regs[off];
      return 0U;
    }
    if (off == 9U) return 0U;
    if (off == 3U) {
      const uint8_t flags = regs[3] | ((rxCount > 0U && (regs[4] & 1U) != 0U) ? 1U : 0U);
      regs[3] = 0U;
      return flags;
    }
    if (off == 29U) return rxCount;
    if (off == 1U || off == 5U || off == 10U || off == 11U || off == 12U || off >= 112U) return 0U;
    if (off == 2U || off == 4U || (off >= 6U && off <= 8U) || (off >= 13U && off <= 15U) || off == 30U || off == 31U) return regs[off];
    if (off >= 16U && off <= 23U && inReset()) return filter[off - 16U];
    if (off >= 24U && off <= 28U && inReset()) return 0U;
    if (off >= 16U && off <= 28U) {
      if (rxCount == 0U) return 0U;
      const uint8_t i = static_cast<uint8_t>(off - 16U);
      return (i < rxLens[rxHead]) ? rxData[rxHead][i] : 0U;
    }
    if (off >= 32U && off <= 111U) return ram[off - 32U];
    return 0U;
  }

  void write(uint8_t off, uint8_t val, bool wakeSelected) {
    switch (off) {
      case 0: {
        const bool wasReset = inReset();
        regs[0] = val & 0x1FU;
        if (inReset()) { hasPending = dispatched = false; rxHead = rxCount = rxBytes = 0U; regs[3] = 0U; regs[2] = 0x3CU; }
        else if (wasReset) { regs[2] = 0x0CU; }
        break;
      }
      case 31: if (inReset()) regs[31] = val & static_cast<uint8_t>(~0x10U); break;
      case 1:
        if ((val & 1U) != 0U && pelican() && !inReset() && (regs[0] & 0x16U) == 0U && !hasPending) {
          const bool ext = (txBuf[0] & 0x80U) != 0U;
          const bool rtr = (txBuf[0] & 0x40U) != 0U;
          const uint8_t dlc = std::min<uint8_t>(8U, txBuf[0] & 15U);
          if (!ext && !rtr) {
            pendId     = static_cast<uint16_t>((static_cast<uint16_t>(txBuf[1]) << 3U) | (txBuf[2] >> 5U));
            pendDlc    = dlc;
            std::memset(pendData, 0, sizeof(pendData));
            if (dlc > 0U) std::memcpy(pendData, &txBuf[3], dlc);
            pendTicket = nextTicket++;
            hvWakeCap  = wakeSelected;
            hasPending = true;
            dispatched = false;
            regs[2]    = static_cast<uint8_t>((regs[2] & ~0x0CU) | 0x20U);
          }
        }
        if ((val & 2U) != 0U && hasPending) {
          hasPending = dispatched = false;
          regs[2] = static_cast<uint8_t>((regs[2] & ~0x28U) | 4U);
          regs[3] |= regs[4] & 2U;
        }
        if ((val & 4U) != 0U && rxCount > 0U) {
          const uint8_t fl = rxLens[rxHead];
          rxHead  = static_cast<uint8_t>((rxHead + 1U) & 31U);
          --rxCount;
          rxBytes = (rxBytes >= fl) ? static_cast<uint8_t>(rxBytes - fl) : 0U;
          regs[30] = (regs[30] + fl) & 63U;
          if (rxCount == 0U) regs[2] &= static_cast<uint8_t>(~1U);
        }
        if ((val & 8U) != 0U) regs[2] &= static_cast<uint8_t>(~2U);
        break;
      case 4: if (pelican() || inReset()) regs[4] = val; break;
      case 5: case 6: case 7: case 8: if (inReset()) regs[off] = val; break;
      case 13: case 14: case 15: if (pelican() && inReset()) regs[off] = val; break;
      case 30: if (pelican() && inReset()) regs[30] = val & 63U; break;
      default:
        if (off >= 16U && off <= 23U && pelican() && inReset()) filter[off - 16U] = val;
        else if (off >= 16U && off <= 28U && pelican() && !inReset() && !hasPending) {
          txBuf[off - 16U] = val; ram[64 + off - 16U] = val;
        } else if (off >= 32U && off <= 111U && pelican() && inReset()) ram[off - 32U] = val;
        break;
    }
  }

  bool takeTransmission(uint8_t chip, CandiCanTxReq &out) {
    if (!hasPending || dispatched) return false;
    dispatched = true;
    out.controller = chip; out.ticket = pendTicket; out.canId = pendId;
    out.dlc = pendDlc; out.hvWake = hvWakeCap;
    std::memcpy(out.data, pendData, 8U);
    return true;
  }

  void complete(uint32_t ticket, bool txOk = true) {
    if (!dispatched || !hasPending || pendTicket != ticket) return;
    hasPending = dispatched = false;
    regs[2]  = txOk ? static_cast<uint8_t>((regs[2] & ~0x20U) | 0x0CU)
                    : static_cast<uint8_t>((regs[2] & ~0x28U) | 0x04U);
    regs[3] |= regs[4] & 2U;
  }

  bool receive(uint16_t id, const uint8_t *data, uint8_t dlc) {
    if (!pelican() || inReset() || (regs[0] & 0x14U) != 0U) return false;
    const uint8_t n = std::min<uint8_t>(8U, dlc);
    const uint8_t encLen = static_cast<uint8_t>(3U + n);
    if (rxCount >= 32U || (rxBytes + encLen) > 64U) return false;
    const uint8_t slot = static_cast<uint8_t>((rxHead + rxCount) & 31U);
    rxLens[slot]    = encLen;
    rxData[slot][0] = n;
    rxData[slot][1] = static_cast<uint8_t>(id >> 3U);
    rxData[slot][2] = static_cast<uint8_t>(id << 5U);
    if (data && n > 0U) std::memcpy(&rxData[slot][3], data, n);
    for (uint8_t i = 0U; i < encLen; ++i) ram[(regs[30] + rxBytes + i) & 63U] = rxData[slot][i];
    rxBytes = static_cast<uint8_t>(rxBytes + encLen);
    ++rxCount;
    regs[2] |= 1U;
    return true;
  }

  bool interrupt() const { return (regs[3] != 0U) || (rxCount > 0U && (regs[4] & 1U) != 0U); }
};

// ============================================================================
// Global VM Instance State (Bound to Musashi C Callbacks)
// ============================================================================
struct Gunk68kVm {
  std::vector<uint8_t> t2_flash;
  std::vector<uint8_t> t2_ram;
  std::vector<uint8_t> t2_eram;
  std::vector<uint8_t> t2_cs6;
  std::vector<uint8_t> t2_iram;
  std::array<uint8_t, 0x1000> t2_sim{};
  std::array<uint8_t, RTC_SIZE> t2_rtc{};
  std::array<uint8_t, 256> t2_attr_mem{};

  std::vector<uint8_t> candi_rom;
  std::vector<uint8_t> candi_ram;
  std::array<uint8_t, CANDI_INV_SIZE> candi_inv{};
  bool candi_loaded = false;
  bool candi_active = false;

  std::vector<uint8_t> ctx_t2;
  std::vector<uint8_t> ctx_candi;
  uint8_t active_cpu = 0U;

  uint32_t pcmcia_bank = 0U;
  bool     pit_pending = false;
  Sed1335  sed{};
  Uart16550 t2_uart{};
  CandiPeripherals candi_periph{};
  Sja1000  candi_can[3]{};

  uint8_t  switch_rows[16]{};
  uint16_t switch_cols[8]{};
  bool     switch_cfg = false;

  // Keypad Queue
  std::mutex          key_mtx;
  std::deque<uint8_t> key_q;
  bool                key_active     = false;
  uint8_t             key_reg_val    = 0U;
  uint8_t             key_hold_count = 0U;
  bool                key_irq        = false;

  // Copy-on-Write PCMCIA Card & In-Process Virtual TIS
  gunk_vtis::GunkTech2CowCard      cow_card;
  gunk_vtis::GunkVirtualTisEngine  vtis;

  // CAN Queue <-> GunkDong Hardware Session
  std::mutex                   can_mtx;
  std::deque<CandiCanTxReq>    can_tx_q;
  std::deque<GunkRawCanFrame>  can_rx_q;
  std::atomic<bool>            bus_poll_paused{false};

  // Live P / I / K Dual-Color TX / RX Activity Timestamps (QPC ms)
  std::atomic<double> last_tx_ms[3]{{0.0}, {0.0}, {0.0}}; // 0=P, 1=I, 2=K
  std::atomic<double> last_rx_ms[3]{{0.0}, {0.0}, {0.0}};

  // Passive ISO-TP $1A 0x90 Live VIN Sniffer for Zero-Click Auto-SAS
  uint8_t  vin_reasm[24]{};
  uint8_t  vin_reasm_len = 0U;
  bool     vin_in_ff     = false;
  std::atomic<bool> auto_sas_fired{false};

  bool eprom_loaded = false;
  bool card_loaded  = false;
  std::atomic<bool> running{false};
  std::atomic<bool> stop_thread{false};
  std::atomic<uint32_t> dbg_pc{0U};

  void allocate() {
    t2_flash.assign(FLASH_SIZE, 0xFFU);
    t2_ram.assign(RAM_SIZE, 0x00U);
    t2_eram.assign(ERAM_SIZE, 0x00U);
    t2_cs6.assign(CS6_BUF_SIZE, 0x00U);
    t2_iram.assign(KEY_SIZE, 0x00U);
    candi_rom.assign(CANDI_ROM_SIZE, 0x00U);
    candi_ram.assign(CANDI_RAM_SIZE, 0x00U);
    m68k_init();
    const unsigned int csz = m68k_context_size();
    ctx_t2.assign(csz, 0U);
    ctx_candi.assign(csz, 0U);
    resetPeripherals();
  }

  void resetPeripherals() {
    t2_sim.fill(0U);
    t2_rtc.fill(0U);
    t2_attr_mem.fill(0xFFU);
    t2_sim[OFF_SPCR0 + 1U] = 0x04U;
    t2_sim[OFF_SPCR1]      = 0x04U;
    t2_sim[OFF_SPCR1 + 1U] = 0x04U;
    t2_attr_mem[0x00] = 0x18U; t2_attr_mem[0x02] = 0x06U;
    t2_attr_mem[0x04] = 'S';   t2_attr_mem[0x06] = 0x7EU;
    t2_attr_mem[0x08] = 'R';   t2_attr_mem[0x0A] = 0x7EU;
    t2_attr_mem[0x1C] = 0x1DU; t2_attr_mem[0x1E] = 0x02U;
    t2_attr_mem[0x20] = 0x00U; t2_attr_mem[0x22] = 0x00U;
    t2_attr_mem[0x24] = 0xFFU;
    t2_rtc[0x10] = 0x10U;
    pcmcia_bank  = 0U;
    pit_pending  = false;
    sed.reset();
    t2_uart.reset();
    candi_periph.reset();
    for (auto &c : candi_can) c.reset();
    std::memset(switch_rows, 0, sizeof(switch_rows));
    std::memset(switch_cols, 0, sizeof(switch_cols));
    switch_cfg = false;
  }

  void pushKey(uint8_t code5) {
    code5 &= 0x1FU;
    const uint8_t downB = static_cast<uint8_t>((code5 << 3U) | 0x04U);
    const uint8_t upB   = static_cast<uint8_t>(code5 << 3U);
    std::lock_guard<std::mutex> lk(key_mtx);
    key_q.push_back(downB);
    key_q.push_back(upB);
    if (!key_active) latchNextKeyLocked();
  }

  void latchNextKeyLocked() {
    if (!key_q.empty()) {
      key_reg_val    = key_q.front();
      key_q.pop_front();
      key_active     = true;
      key_hold_count = 6U;
      key_irq        = true;
    } else {
      key_active     = false;
      key_reg_val    = 0U;
      key_hold_count = 0U;
      key_irq        = false;
    }
  }

  uint8_t readKeypad() {
    std::lock_guard<std::mutex> lk(key_mtx);
    const uint8_t out = key_reg_val;
    if (key_active && key_hold_count > 0U) {
      if (--key_hold_count == 0U) {
        key_irq = false;
        latchNextKeyLocked();
      }
    }
    return out;
  }

  bool decodeCandiFromCard() {
    candi_loaded = false;
    if (!cow_card.isOpen() || cow_card.sizeBytes() < (0x000F0000UL + 65544UL)) return false;
    std::vector<uint8_t> raw(65544U);
    if (!cow_card.readBytes(0x000F0000UL, raw.data(), raw.size())) return false;

    auto rdBe32 = [](const uint8_t *p) -> uint32_t {
      return (static_cast<uint32_t>(p[0]) << 24U) | (static_cast<uint32_t>(p[1]) << 16U) |
             (static_cast<uint32_t>(p[2]) << 8U) | p[3];
    };
    auto rdLe32 = [](const uint8_t *p) -> uint32_t {
      return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8U) |
             (static_cast<uint32_t>(p[2]) << 16U) | (static_cast<uint32_t>(p[3]) << 24U);
    };

    static constexpr uint8_t kBusSubRomSig[17] = {
        0x43U, 0x41U, 0x4EU, 0x64U, 0x69U, 0x20U, 0x41U, 0x70U, 0x70U,
        0x6CU, 0x69U, 0x63U, 0x61U, 0x74U, 0x69U, 0x6FU, 0x6EU};
    const uint8_t *stored = raw.data() + 8U;
    if (rdBe32(&stored[4]) != CANDI_ENTRY_PC || std::memcmp(&stored[0x48], kBusSubRomSig, 17U) != 0) {
      return false;
    }
    std::fill(candi_rom.begin(), candi_rom.end(), 0U);
    std::memcpy(candi_rom.data(), &raw[8], 512U);
    size_t pos = 520U, prevEnd = 512U;
    bool done = false;
    while (pos + 8U <= raw.size()) {
      const uint32_t addr = rdLe32(&raw[pos]);
      const uint32_t len  = rdLe32(&raw[pos + 4U]);
      if ((addr == 0UL && len == 0UL) || (addr == 0xFFFFFFFFUL && len == 0xFFFFFFFFUL)) { done = true; break; }
      if (addr < CANDI_ROM_BASE || len == 0UL || len > 512UL) return false;
      const size_t off = static_cast<size_t>(addr - CANDI_ROM_BASE);
      if (off < prevEnd || (off + len) > CANDI_ROM_SIZE || (pos + 8U + len) > raw.size()) return false;
      std::memcpy(&candi_rom[off], &raw[pos + 8U], len);
      prevEnd = off + len;
      pos    += 8U + len;
    }
    if (!done) return false;

    candi_inv.fill(0U);
    candi_inv[0] = 0xA5U;
    candi_inv[2] = 40U;
    uint8_t *rec = &candi_inv[43];
    rec[0] = 1U;
    std::memcpy(&rec[1], &candi_rom[0x48], 17U);
    rec[21] = 0x40U; rec[22] = 1U; rec[25] = candi_rom[8];
    static constexpr uint8_t kDigits[14] = {
      0x18U,0x19U,0x0CU,0x0DU,0x0FU,0x10U,0x12U,0x13U,0x30U,0x31U,0x33U,0x34U,0x36U,0x37U
    };
    for (size_t i = 0U; i < 14U; ++i) rec[26U + i] = candi_rom[kDigits[i]];
    candi_loaded = true;
    return true;
  }
} g_vm;

static bool candiCanIrq(uint8_t &outLvl, uint32_t &outVec) {
  static constexpr uint8_t  kLvls[3] = { 4U, 3U, 2U };
  static constexpr uint32_t kVecs[3] = { 28U, 27U, 26U };
  outLvl = 0U; outVec = 0xFFFFFFFFUL;
  for (uint8_t c = 0U; c < 3U; ++c) {
    if (g_vm.candi_can[c].interrupt() && g_vm.candi_periph.externalIrqEnabled(kLvls[c])) {
      if (kLvls[c] > outLvl) { outLvl = kLvls[c]; outVec = kVecs[c]; }
    }
  }
  return outLvl != 0U;
}

static int computeT2Irq() {
  int maxLvl = 0;
  if (g_vm.pit_pending) {
    const uint16_t picr = static_cast<uint16_t>((static_cast<uint16_t>(g_vm.t2_sim[OFF_PICR]) << 8U) |
                                                 g_vm.t2_sim[OFF_PICR + 1U]);
    maxLvl = std::max(maxLvl, static_cast<int>((picr >> 8U) & 7U));
  }
  if (g_vm.t2_uart.irq()) maxLvl = std::max(maxLvl, 5);
  if (g_vm.key_irq && maxLvl < 1) maxLvl = 1;
  return maxLvl;
}

static int computeCandiIrq() {
  uint8_t lvl = 0U, canLvl = 0U;
  uint32_t vec = 0U, canVec = 0U;
  g_vm.candi_periph.interrupt(lvl, vec);
  if (candiCanIrq(canLvl, canVec) && canLvl > lvl) lvl = canLvl;
  return static_cast<int>(lvl);
}

static bool isLcdAddr(uint32_t a, bool &isCmd) {
  if (a >= 0x00700000UL && a < 0x00700800UL) { isCmd = (a & 2U) != 0U; return true; }
  if (a >= 0x00400800UL && a < 0x00401800UL) return false;
  if (a >= 0x00400000UL && a < 0x00400800UL) { isCmd = (a & 1U) != 0U; return true; }
  return false;
}

static bool isSimAddr(uint32_t a, uint16_t &off) {
  if ((a >= SIM7 && a < SIM7 + 0x1000UL) || a >= SIM_HI) {
    off = static_cast<uint16_t>(a & SIM_MASK);
    return true;
  }
  return false;
}

} // namespace

// ============================================================================
// Musashi C Memory & Interrupt Callbacks
// ============================================================================
extern "C" {

int gunk68k_int_ack(int int_level) {
  if (g_vm.active_cpu == 1U) {
    uint8_t canLvl = 0U; uint32_t canVec = 0xFFFFFFFFUL;
    if (candiCanIrq(canLvl, canVec) && static_cast<int>(canLvl) == int_level) return static_cast<int>(canVec);
    const uint32_t vec = g_vm.candi_periph.acknowledge(static_cast<uint8_t>(int_level));
    return (vec != 0xFFFFFFFFUL) ? static_cast<int>(vec) : M68K_INT_ACK_SPURIOUS;
  }
  if (int_level == 5 && g_vm.t2_uart.irq()) return 0x1D;
  const uint16_t picr = static_cast<uint16_t>((static_cast<uint16_t>(g_vm.t2_sim[OFF_PICR]) << 8U) |
                                               g_vm.t2_sim[OFF_PICR + 1U]);
  if (g_vm.pit_pending && int_level == static_cast<int>((picr >> 8U) & 7U)) {
    g_vm.pit_pending = false;
    return static_cast<int>(picr & 0xFFU);
  }
  if (int_level == 1 && g_vm.key_irq) return M68K_INT_ACK_AUTOVECTOR;
  return M68K_INT_ACK_SPURIOUS;
}

unsigned int m68k_read_memory_8(unsigned int address) {
  const uint32_t a = address & A24;
  if (g_vm.active_cpu == 1U) {
    if (a >= 0x200000UL && a < 0x203000UL) {
      const uint32_t off = a - 0x200000UL;
      if ((off & 0xFFFUL) < 128UL) return g_vm.candi_can[off >> 12U].read(static_cast<uint8_t>(off & 0x7FUL));
    }
    if (a >= 0xFFF900UL && a <= 0xFFFFFFUL) return g_vm.candi_periph.read8(a);
    if (a >= CANDI_INV_BASE && a < CANDI_INV_BASE + CANDI_INV_SIZE) return g_vm.candi_inv[a - CANDI_INV_BASE];
    if (a >= CANDI_ROM_BASE && a < CANDI_ROM_BASE + CANDI_ROM_SIZE) return g_vm.candi_rom[a - CANDI_ROM_BASE];
    if (a >= CANDI_RAM_BASE && a < CANDI_RAM_BASE + CANDI_RAM_SIZE) return g_vm.candi_ram[a - CANDI_RAM_BASE];
    return 0U;
  }

  if (a >= RAM_BASE && a < RAM_BASE + RAM_SIZE) return g_vm.t2_ram[a - RAM_BASE];
  if (a < FLASH_SIZE) return g_vm.t2_flash[a];
  if (a >= CARD_BASE && a < CARD_BASE + CARD_WIN) {
    const uint32_t winOff = a - CARD_BASE;
    if ((g_vm.pcmcia_bank & 3U) == 0U) return g_vm.t2_attr_mem[winOff & 0xFFU];
    const uint32_t cardOff = (((g_vm.pcmcia_bank >> 2U) & 0x1FU) * BANK_SIZE) + winOff;
    return g_vm.cow_card.isOpen() ? g_vm.cow_card.readPcmciaWindowByte(cardOff) : 0xFFU;
  }
  if (a >= ERAM_BASE && a < ERAM_BASE + ERAM_SIZE) return g_vm.t2_eram[a - ERAM_BASE];
  if (a >= 0x00400800UL && a < 0x00400810UL) return g_vm.t2_uart.read(a);
  if (a >= 0x00401000UL && a < 0x00401800UL) return 0xFFU;
  bool isCmd = false;
  if (isLcdAddr(a, isCmd)) {
    if (g_vm.sed.cmd == 0x47U || g_vm.sed.cmd == 0x43U) return g_vm.sed.readData();
    return isCmd ? g_vm.sed.status : g_vm.sed.readData();
  }
  if (a >= 0x007C0000UL && a < 0x007FF000UL) {
    return g_vm.cow_card.isOpen() ? g_vm.cow_card.read8(a) : 0xFFU;
  }
  if (a >= KEY_BASE && a < KEY_BASE + KEY_SIZE) return g_vm.t2_iram[a - KEY_BASE];
  if (a == KEYPAD_REG) return g_vm.readKeypad();
  if (a >= CS6_BASE && a < CS6_BASE + CS6_SIZE) return g_vm.t2_cs6[(a - CS6_BASE) & (CS6_BUF_SIZE - 1U)];
  if (a >= RTC_BASE && a < RTC_BASE + RTC_SIZE) {
    uint8_t v = g_vm.t2_rtc[a - RTC_BASE];
    if ((a - RTC_BASE) == 0x0AU) v |= 0x20U;
    return v;
  }
  uint16_t simOff = 0U;
  if (isSimAddr(a, simOff)) {
    // MC68332 QSM SCI (0x7FFC0C..0x7FFC0F): hooked directly to In-Process Virtual TIS Engine!
    if (simOff == OFF_SCSR) return 0xC1U;
    if (simOff == OFF_SCSR + 1U) {
      const uint8_t rdrf = g_vm.vtis.hasSerialRxForTech2() ? 0x40U : 0x00U;
      return static_cast<uint8_t>((g_vm.t2_sim[OFF_SCSR + 1U] & 0x3FU) | 0x80U | rdrf);
    }
    if (simOff == OFF_SCDR + 1U) {
      uint8_t rxB = 0U;
      return g_vm.vtis.popSerialRxForTech2(rxB) ? rxB : 0U;
    }
    return g_vm.t2_sim[simOff];
  }
  return 0xFFU;
}

unsigned int m68k_read_memory_16(unsigned int address) {
  return (m68k_read_memory_8(address) << 8U) | m68k_read_memory_8(address + 1U);
}

unsigned int m68k_read_memory_32(unsigned int address) {
  return (m68k_read_memory_16(address) << 16U) | m68k_read_memory_16(address + 2U);
}

void m68k_write_memory_8(unsigned int address, unsigned int value) {
  const uint32_t a = address & A24;
  const uint8_t  v = static_cast<uint8_t>(value);

  if (g_vm.active_cpu == 1U) {
    if (a >= 0x200000UL && a < 0x203000UL) {
      const uint32_t off = a - 0x200000UL;
      if ((off & 0xFFFUL) < 128UL) {
        const uint8_t chip = static_cast<uint8_t>(off >> 12U);
        g_vm.candi_can[chip].write(static_cast<uint8_t>(off & 0x7FUL), v,
                                   (chip == 2U) ? g_vm.candi_periph.wakeControlSelected() : false);
      }
      return;
    }
    if (a == 0xFFFC0FUL) { g_vm.candi_periph.transmit(v); return; }
    if (a >= CANDI_RAM_BASE && a < CANDI_RAM_BASE + CANDI_RAM_SIZE) { g_vm.candi_ram[a - CANDI_RAM_BASE] = v; return; }
    if (a >= 0xFFF900UL && a <= 0xFFFFFFUL) { g_vm.candi_periph.write8(a, v); return; }
    return;
  }

  if (a >= RAM_BASE && a < RAM_BASE + RAM_SIZE) { g_vm.t2_ram[a - RAM_BASE] = v; return; }
  if (a >= ERAM_BASE && a < ERAM_BASE + ERAM_SIZE) { g_vm.t2_eram[a - ERAM_BASE] = v; return; }
  if (a >= 0x00400800UL && a < 0x00400810UL) {
    std::vector<uint8_t> frame;
    if (g_vm.t2_uart.write(a, v, frame) && g_vm.candi_loaded) {
      g_vm.candi_periph.serial.queueFrame(frame.data(), frame.size());
      g_vm.candi_active = true;
    }
    return;
  }
  if (a >= 0x00401000UL && a < 0x00401800UL) {
    g_vm.switch_cfg = true;
    const size_t row = (a >> 1U) & 15U;
    const size_t col = (a >> 5U) & 7U;
    if ((v & 3U) == 3U) {
      std::memset(g_vm.switch_rows, 0, sizeof(g_vm.switch_rows));
      std::memset(g_vm.switch_cols, 0, sizeof(g_vm.switch_cols));
    } else if ((v & 1U) != 0U) {
      g_vm.switch_rows[row] |= static_cast<uint8_t>(1U << col);
      g_vm.switch_cols[col] |= static_cast<uint16_t>(1U << row);
    } else {
      g_vm.switch_rows[row] &= static_cast<uint8_t>(~(1U << col));
      g_vm.switch_cols[col] &= static_cast<uint16_t>(~(1U << row));
    }
    return;
  }
  bool isCmd = false;
  if (isLcdAddr(a, isCmd)) {
    if (isCmd) g_vm.sed.writeCmd(v);
    else       g_vm.sed.writeData(v);
    return;
  }
  if (a >= CARD_BASE && a < CARD_BASE + CARD_WIN) {
    if ((g_vm.pcmcia_bank & 3U) != 0U && g_vm.cow_card.isOpen()) {
      const uint32_t cardOff = (((g_vm.pcmcia_bank >> 2U) & 0x1FU) * BANK_SIZE) + (a - CARD_BASE);
      g_vm.cow_card.writeCfiFlashByte(cardOff, v);
    }
    return;
  }
  if (a >= KEY_BASE && a < KEY_BASE + KEY_SIZE) { g_vm.t2_iram[a - KEY_BASE] = v; return; }
  if (a >= RTC_BASE && a < RTC_BASE + RTC_SIZE) { g_vm.t2_rtc[a - RTC_BASE]  = v; return; }
  if (a >= CS6_BASE && a < CS6_BASE + CS6_SIZE) {
    g_vm.t2_cs6[(a - CS6_BASE) & (CS6_BUF_SIZE - 1U)] = v;
    if (a == PCMCIA_BANK_REG) g_vm.pcmcia_bank = v;
    return;
  }
  uint16_t simOff = 0U;
  if (isSimAddr(a, simOff)) {
    if (simOff == OFF_SCDR + 1U) {
      g_vm.vtis.feedTech2SerialTxByte(v);
      return;
    }
    g_vm.t2_sim[simOff] = v;
  }
}

void m68k_write_memory_16(unsigned int address, unsigned int value) {
  const uint32_t a = address & A24;
  if (g_vm.active_cpu == 0U && a >= CARD_BASE && a <= CARD_BASE + CARD_WIN - 2U &&
      (a & 1U) == 0U && (g_vm.pcmcia_bank & 3U) != 0U && g_vm.cow_card.isOpen()) {
    const uint32_t cardOff = (((g_vm.pcmcia_bank >> 2U) & 0x1FU) * BANK_SIZE) + (a - CARD_BASE);
    g_vm.cow_card.writeCfiFlashWord(cardOff, static_cast<uint16_t>(value & 0xFFFFU));
    return;
  }
  m68k_write_memory_8(address, (value >> 8U) & 0xFFU);
  m68k_write_memory_8(address + 1U, value & 0xFFU);
}

void m68k_write_memory_32(unsigned int address, unsigned int value) {
  m68k_write_memory_16(address, (value >> 16U) & 0xFFFFU);
  m68k_write_memory_16(address + 2U, value & 0xFFFFU);
}

} // extern "C"

namespace {

// ============================================================================
// CLI --selftest --offline (68EC020 Execution, Memory Map, .COW Overlay & VTIS)
// ============================================================================
int runCliOfflineSelfTest() {
  if (AttachConsole(ATTACH_PARENT_PROCESS)) {
    FILE *fp = nullptr;
    freopen_s(&fp, "CONOUT$", "w", stdout);
    freopen_s(&fp, "CONOUT$", "w", stderr);
  }
  HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
  auto logLine = [&](const char *s) {
    if (hOut && hOut != INVALID_HANDLE_VALUE && GetFileType(hOut) != FILE_TYPE_UNKNOWN) {
      DWORD wr = 0;
      WriteFile(hOut, s, static_cast<DWORD>(std::strlen(s)), &wr, nullptr);
    } else {
      std::fputs(s, stdout);
      std::fflush(stdout);
    }
  };

  int passes = 0, failures = 0;
  auto assertGate = [&](bool ok, const char *name) {
    char line[256];
    std::snprintf(line, sizeof(line), "[%s] %s\n", ok ? "PASS" : "FAIL", name);
    logLine(line);
    if (ok) ++passes; else ++failures;
  };

  logLine("======================================================================\n");
  logLine(" Gunk68K v3.0.0 - Offline 68EC020/CPU32, .COW Overlay & Virtual TIS Test\n");
  logLine("======================================================================\n");

  g_vm.allocate();
  m68k_set_int_ack_callback(gunk68k_int_ack);

  // 1. Synthetic 32 MB (33,554,432 B) read-only PCMCIA card + SHA-256 baseline
  std::vector<uint8_t> roCard(gunk_vtis::kTech2CardExactBytes, 0xFFU);
  // Put signature bytes in Bank 3 (0x00300010) and header @ 0x00000000
  const char *kHdrSig = "GUNK68K_SYNTHETIC_32MB_PCMCIA_CARD";
  std::memcpy(roCard.data(), kHdrSig, std::strlen(kHdrSig));
  roCard[0x00300010UL] = 0xCA;
  roCard[0x00300011UL] = 0xFE;
  roCard[0x00300012UL] = 0xBA;
  roCard[0x00300013UL] = 0xBE;

  char shaBefore[65]{};
  gunk_vtis::sha256Hex(roCard.data(), roCard.size(), shaBefore);
  assertGate(g_vm.cow_card.openMemoryReadOnly(roCard.data(), static_cast<uint32_t>(roCard.size())),
             "1. Attach 32 MB (33,554,432 B) PCMCIA image to Copy-on-Write (.cow) overlay");

  // 2. Assemble clean-room 68EC020 machine-code test ROM in t2_flash:
  //    - Reset SSP = 0x00108000, Reset PC = 0x00000400
  //    - Writes 0x12345678 to RAM 0x00100100
  //    - Selects PCMCIA Bank 3 ((3 << 2) | 1 = 0x0D -> 0x00600600) and reads 0xCAFEBABE @ 0x00200010 into D1
  //    - Writes SED1335 command 0x42 (MWRITE) @ 0x00400001 and 'G','K' @ 0x00400000
  //    - Reads KEYPAD_REG @ 0x00600500 into D2
  //    - Sends VTIS_CMD_PING (0x05 ENQ) to QSM SCI SCDR @ 0x007FFC0F and reads ACK (0x06) into D3
  //    - Executes STOP #0x2700
  auto wrBe32 = [](uint8_t *p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v >> 24U); p[1] = static_cast<uint8_t>(v >> 16U);
    p[2] = static_cast<uint8_t>(v >> 8U);  p[3] = static_cast<uint8_t>(v);
  };
  wrBe32(&g_vm.t2_flash[0], 0x00108000UL);
  wrBe32(&g_vm.t2_flash[4], 0x00000400UL);

  const uint8_t kTestProg[] = {
    // MOVE.L #$12345678, ($00100100).L
    0x23, 0xFC, 0x12, 0x34, 0x56, 0x78, 0x00, 0x10, 0x01, 0x00,
    // MOVE.B #$0D, ($00600600).L  (Select PCMCIA bank 3)
    0x13, 0xFC, 0x00, 0x0D, 0x00, 0x60, 0x06, 0x00,
    // MOVE.L ($00200010).L, D1
    0x22, 0x39, 0x00, 0x20, 0x00, 0x10,
    // MOVE.B #$42, ($00400001).L  (SED1335 MWRITE cmd)
    0x13, 0xFC, 0x00, 0x42, 0x00, 0x40, 0x00, 0x01,
    // MOVE.B #'G', ($00400000).L
    0x13, 0xFC, 0x00, 0x47, 0x00, 0x40, 0x00, 0x00,
    // MOVE.B #'K', ($00400000).L
    0x13, 0xFC, 0x00, 0x4B, 0x00, 0x40, 0x00, 0x00,
    // MOVE.B ($00600500).L, D2    (Read Tech 2 keypad register)
    0x14, 0x39, 0x00, 0x60, 0x05, 0x00,
    // MOVE.B #$05, ($007FFC0F).L  (QSM SCI ENQ -> Virtual TIS)
    0x13, 0xFC, 0x00, 0x05, 0x00, 0x7F, 0xFC, 0x0F,
    // MOVE.B ($007FFC0F).L, D3    (QSM SCI ACK <- Virtual TIS)
    0x16, 0x39, 0x00, 0x7F, 0xFC, 0x0F,
    // STOP #$2700
    0x4E, 0x72, 0x27, 0x00
  };
  std::memcpy(&g_vm.t2_flash[0x400], kTestProg, sizeof(kTestProg));

  g_vm.pushKey(0x10U); // ENTER key -> ((0x10 << 3) | 4) = 0x84
  g_vm.active_cpu = 0U;
  m68k_set_cpu_type(M68K_CPU_TYPE_68EC020);
  m68k_pulse_reset();
  m68k_execute(2000);

  const uint32_t ramVal = (static_cast<uint32_t>(g_vm.t2_ram[0x100]) << 24U) |
                          (static_cast<uint32_t>(g_vm.t2_ram[0x101]) << 16U) |
                          (static_cast<uint32_t>(g_vm.t2_ram[0x102]) << 8U)  |
                          g_vm.t2_ram[0x103];
  const uint32_t regD1  = m68k_get_reg(nullptr, M68K_REG_D1);
  const uint32_t regD2  = m68k_get_reg(nullptr, M68K_REG_D2) & 0xFFU;
  const uint32_t regD3  = m68k_get_reg(nullptr, M68K_REG_D3) & 0xFFU;

  assertGate(ramVal == 0x12345678UL && regD1 == 0xCAFEBABEUL &&
             g_vm.sed.vram[0] == 'G' && g_vm.sed.vram[1] == 'K' &&
             regD2 == 0x84U && regD3 == 0x06U,
             "2. 68EC020 CPU execution, RAM, Banked PCMCIA, SED1335 VRAM, Keypad & QSM SCI");

  // 3. Virtual TIS Framing + Zero-Click Auto-SAS on .COW overlay + Source SHA-256 immutability
  g_vm.vtis.attachCowCard(&g_vm.cow_card);
  g_vm.vtis.setKeySolver([](uint16_t algo, uint16_t seed, uint16_t &outKey) -> bool {
    outKey = static_cast<uint16_t>(((seed ^ algo) + 0x5A3CU) | 1U);
    return true;
  });

  const auto pingReq = gunk_vtis::GunkVirtualTisEngine::buildFramedPacket(gunk_vtis::VTIS_CMD_PING, nullptr, 0U);
  g_vm.vtis.feedTech2SerialTxBuf(pingReq.data(), pingReq.size());
  std::vector<uint8_t> pingWire;
  g_vm.vtis.drainSerialRxForTech2(pingWire);
  uint8_t rspCmd = 0U;
  std::vector<uint8_t> rspPay;
  const bool pingOk = gunk_vtis::GunkVirtualTisEngine::parseFramedPacket(pingWire, rspCmd, rspPay) &&
                      rspCmd == gunk_vtis::VTIS_RSP_PING;

  gunk_vtis::SasGrantSummary sasSum{};
  const bool sasOk = g_vm.vtis.onLiveVehicleVinObserved("YS3FH49Y661012345", true, &sasSum) &&
                     sasSum.granted && sasSum.free_shots_left == 16U &&
                     g_vm.cow_card.read8(gunk_vtis::kTech2SsaOffset) == 0xB1U &&
                     g_vm.cow_card.read8(gunk_vtis::kTech2SsaOffset + 1U) == 0x00U;

  char shaAfter[65]{};
  gunk_vtis::sha256Hex(roCard.data(), roCard.size(), shaAfter);
  const bool shaUntouched = (std::strcmp(shaBefore, shaAfter) == 0) && (roCard[gunk_vtis::kTech2SsaOffset] == 0xFFU);

  (void)g_vm.cow_card.resetCowOverlay(nullptr);
  const bool resetRestored = (g_vm.cow_card.read8(gunk_vtis::kTech2SsaOffset) == 0xFFU) &&
                             (g_vm.cow_card.dirtyPageCount() == 0U);

  assertGate(pingOk && sasOk && shaUntouched && resetRestored,
             "3. Virtual TIS Framing, Auto-SAS Grant & 32 MB Source SHA-256 Zero-Mutation");

  // 4. Standalone Programmer Cross-Flash Shield Verification
  gunk_vtis::LiveEcuSpsInfo ok2006{};
  ok2006.online = true; ok2006.model_year = 2006U; ok2006.hw_pn = 12803038UL; ok2006.sw_pn = 12771440UL;
  std::strcpy(ok2006.vin, "YS3FH49Y661012345");

  gunk_vtis::LiveEcuSpsInfo bad2004{};
  bad2004.online = true; bad2004.model_year = 2004U; bad2004.hw_pn = 12802314UL; bad2004.sw_pn = 12805099UL;
  std::strcpy(bad2004.vin, "YS3FH49Y841012345");

  gunk_vtis::LiveEcuSpsInfo bad2010{};
  bad2010.online = true; bad2010.model_year = 2010U; bad2010.hw_pn = 12803038UL; bad2010.sw_pn = 12821667UL;
  std::strcpy(bad2010.vin, "YS3FH49Y1A1012345");

  const auto v2006 = gunk_vtis::evaluateCimCrossFlashShield(ok2006);
  const auto v2004 = gunk_vtis::evaluateCimCrossFlashShield(bad2004);
  const auto v2010 = gunk_vtis::evaluateCimCrossFlashShield(bad2010);
  assertGate(v2006.allowed && !v2004.allowed && !v2010.allowed,
             "4. Standalone Programmer Cross-Flash Shield (2006 ALLOWED; 2004 & 2010 12821667 BLOCKED)");

  char summary[256];
  std::snprintf(summary, sizeof(summary),
                "======================================================================\n"
                " RESULT: %d passed, %d failed\n"
                "======================================================================\n",
                passes, failures);
  logLine(summary);
  return (failures == 0) ? 0 : 1;
}

// ============================================================================
// Desktop Gunk68K Application State & Hardware Transport Bridge
// ============================================================================
struct HitBtn {
  Gdiplus::RectF        rc;
  std::wstring          label;
  bool                  accent = false;
  std::function<void()> onClick;
};

struct AppUiState {
  HWND                     hwnd           = nullptr;
  HICON                    hIconBig       = nullptr;
  HICON                    hIconSmall     = nullptr;
  float                    scale          = 1.0f;
  float                    mouseX         = -1000.0f;
  float                    mouseY         = -1000.0f;
  int                      paletteIdx     = 0;
  std::wstring             reqPort;
  bool                     wantBleMode    = false;
  bool                     bleLinkActive  = false;
  std::wstring             activeLinkName = L"OFFLINE";
  gd_studio::DongleSession session;
  std::mutex               seed_mtx;
  std::deque<GdBlkxJobSeedEvt> seed_evts;

  std::wstring             workBinPath;
  std::wstring             workCowPath;
  std::wstring             epromPath;
  std::wstring             statusBanner   = L"Ready \u2014 Import 32 MB PCMCIA card image (protected .COW working copy) or connect GunkDong.";
  std::wstring             overlayToast;
  double                   overlayUntilMs = 0.0;

  std::atomic<bool>        spsBusy{false};
  std::thread              spsWorker;
  std::thread              emuThread;
  std::vector<HitBtn>      hits;
} g_ui;

void setToast(const std::wstring &msg, double durMs = 4500.0) {
  g_ui.statusBanner   = msg;
  g_ui.overlayToast   = msg;
  g_ui.overlayUntilMs = gd_studio::qpcNowMs() + durMs;
  if (g_ui.hwnd) InvalidateRect(g_ui.hwnd, nullptr, FALSE);
}

bool solveKeyFromLocalVault(uint16_t algoId, uint16_t seed, uint16_t &outKey) {
  (void)gd_studio::sec_local::ensureLocalVaultReady(true, nullptr);
  const std::wstring suiteVault = gunk_vtis::getWindowsGunkSuiteVaultDir(false);
  if (!suiteVault.empty()) {
    (void)gd_studio::sec_local::ingestLocalSourcePath(suiteVault, nullptr);
  }
  return gd_studio::sec_local::computeSeedKey16Internal(seed, algoId, outKey, nullptr) &&
         (seed == 0U || outKey != 0U);
}

void sniffLiveVinFrameForAutoSas(const GunkRawCanFrame &f) {
  if (g_vm.auto_sas_fired.load()) return;
  if ((f.can_id & 0x7FFUL) != 0x645UL && (f.can_id & 0x7FFUL) != 0x7E8UL) return;
  if (f.dlc < 8U) return;
  if ((f.data[0] & 0xF0U) == 0x10U && f.data[1] >= 19U && f.data[2] == 0x5AU && f.data[3] == 0x90U) {
    std::memcpy(g_vm.vin_reasm, &f.data[4], 4U);
    g_vm.vin_reasm_len = 4U;
    g_vm.vin_in_ff     = true;
  } else if (g_vm.vin_in_ff && (f.data[0] & 0xF0U) == 0x20U) {
    const uint8_t take = std::min<uint8_t>(7U, static_cast<uint8_t>(17U - g_vm.vin_reasm_len));
    std::memcpy(g_vm.vin_reasm + g_vm.vin_reasm_len, &f.data[1], take);
    g_vm.vin_reasm_len = static_cast<uint8_t>(g_vm.vin_reasm_len + take);
    if (g_vm.vin_reasm_len >= 17U) {
      g_vm.vin_in_ff = false;
      char vin17[18]{};
      std::memcpy(vin17, g_vm.vin_reasm, 17U);
      gunk_vtis::SasGrantSummary sum{};
      if (g_vm.vtis.onLiveVehicleVinObserved(vin17, true, &sum) && sum.granted) {
        g_vm.auto_sas_fired.store(true);
        setToast(L"Security Access Granted Automatically (VIN " + gunk_vtis::utf8ToWideStr(vin17) + L")");
      }
    }
  }
}

void connectGunkDongHardware() {
  g_ui.session.setRawCanCallback([](const GunkRawCanFrame &f) {
    const uint8_t idx = (f.bus == 0U) ? 0U : 1U;
    g_vm.last_rx_ms[idx].store(gd_studio::qpcNowMs());
    sniffLiveVinFrameForAutoSas(f);
    if (!g_vm.bus_poll_paused.load()) {
      std::lock_guard<std::mutex> lk(g_vm.can_mtx);
      if (g_vm.can_rx_q.size() < 256U) g_vm.can_rx_q.push_back(f);
    }
  });

  g_ui.session.setAsyncEventCallback([](uint8_t cmd, uint8_t, const uint8_t *pay, uint16_t len) {
    if (cmd == GD_EVT_KLINE_RX) {
      g_vm.last_rx_ms[2].store(gd_studio::qpcNowMs());
    } else if (cmd == GD_EVT_BLKX_JOB_SEED && pay && len >= sizeof(GdBlkxJobSeedEvt)) {
      GdBlkxJobSeedEvt ev{};
      std::memcpy(&ev, pay, sizeof(ev));
      std::lock_guard<std::mutex> lk(g_ui.seed_mtx);
      g_ui.seed_evts.push_back(ev);
    }
  });

  auto armC6Buses = [](const std::wstring &linkTag, bool onBle) {
    g_ui.bleLinkActive  = onBle;
    g_ui.activeLinkName = linkTag;
    (void)g_ui.session.configureCanBus(0U, 500000UL, true, false, true);
    (void)g_ui.session.setSwcanMode(1U, false, 5U, 150U, 0x100U);
    (void)g_ui.session.configureCanBus(1U, 33333UL, true, false, true);
    setToast(L"Connected to GunkDong (" + g_ui.activeLinkName + L") \u2022 P-Bus 500k + SW-CAN 33.3k + K-Line Ready");
  };

  if (g_ui.wantBleMode) {
    uint64_t btAddr = 0ULL;
    if (!g_ui.reqPort.empty() && _wcsicmp(g_ui.reqPort.c_str(), L"AUTO") != 0) {
      std::wstring mac = g_ui.reqPort;
      if (_wcsnicmp(mac.c_str(), L"BLE:", 4) == 0) mac = mac.substr(4U);
      (void)gd_studio::winrt_ble::parseBleMacAddressW(mac, btAddr);
    }
    std::wstring bleErr;
    if (g_ui.session.connectBle(btAddr, &bleErr)) {
      wchar_t bTag[64];
      swprintf(bTag, 64, L"BLE (%d dBm)", (int)g_ui.session.liveBleRssiDbm());
      armC6Buses(bTag, true);
      return;
    }
    g_ui.bleLinkActive  = false;
    g_ui.activeLinkName = L"BLE OFFLINE";
    setToast(L"Bluetooth LE: " + (bleErr.empty() ? L"No GunkDong advertisement nearby." : bleErr));
    return;
  }

  const auto ports = gd_studio::enumerateComPorts();
  std::wstring chosenPort;
  if (!g_ui.reqPort.empty() && _wcsicmp(g_ui.reqPort.c_str(), L"AUTO") != 0) {
    chosenPort = g_ui.reqPort;
  } else {
    for (const auto &pe : ports) {
      if (pe.is_vid_303a) {
        chosenPort = pe.port;
        break;
      }
    }
  }

  if (!chosenPort.empty() && g_ui.session.connect(chosenPort)) {
    armC6Buses(L"USB " + chosenPort, false);
  } else if (g_ui.reqPort.empty()) {
    // Automatic wireless WinRT BLE discovery fallback when no USB-C cable is plugged in!
    std::wstring bleErr;
    if (g_ui.session.connectBle(0ULL, &bleErr)) {
      wchar_t bTag[64];
      swprintf(bTag, 64, L"BLE (%d dBm)", (int)g_ui.session.liveBleRssiDbm());
      armC6Buses(bTag, true);
    }
  }
}

bool loadEpromAndWorkingCard(const std::wstring &optImportSrcCard) {
  g_ui.workBinPath = gunk_vtis::getWindowsWorkingTech2BinPath(true);
  g_ui.workCowPath = gunk_vtis::getWindowsWorkingTech2CowPath(true);

  if (!optImportSrcCard.empty()) {
    std::string err;
    if (!gunk_vtis::ensureWorkingTech2CloneFile(
            gunk_vtis::wideToUtf8Str(optImportSrcCard).c_str(),
            gunk_vtis::wideToUtf8Str(g_ui.workBinPath).c_str(),
            gunk_vtis::wideToUtf8Str(g_ui.workCowPath).c_str(),
            true, &err)) {
      setToast(L"32 MB Card Import Error: " + gunk_vtis::utf8ToWideStr(err));
      return false;
    }
  }

  std::string openErr;
  if (g_vm.cow_card.openWorkingFile(
          gunk_vtis::wideToUtf8Str(g_ui.workBinPath).c_str(),
          gunk_vtis::wideToUtf8Str(g_ui.workCowPath).c_str(),
          &openErr)) {
    g_vm.card_loaded = true;
    (void)g_vm.decodeCandiFromCard();
  }

  // Locate 256 KB eprom.bin
  std::vector<std::wstring> epromCands;
  if (!g_ui.epromPath.empty()) epromCands.push_back(g_ui.epromPath);
  epromCands.push_back(gunk_vtis::getWindowsWorkingTech2Dir(false) + L"\\eprom.bin");
  if (!optImportSrcCard.empty()) {
    const size_t sl = optImportSrcCard.find_last_of(L"\\/");
    if (sl != std::wstring::npos) epromCands.push_back(optImportSrcCard.substr(0U, sl + 1U) + L"eprom.bin");
  }
  for (const auto &ep : epromCands) {
    HANDLE hf = CreateFileW(ep.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
      const DWORD sz = GetFileSize(hf, nullptr);
      DWORD rd = 0;
      if (sz == FLASH_SIZE && ReadFile(hf, g_vm.t2_flash.data(), FLASH_SIZE, &rd, nullptr) && rd == FLASH_SIZE) {
        g_vm.eprom_loaded = true;
        g_ui.epromPath    = ep;
        CloseHandle(hf);
        break;
      }
      CloseHandle(hf);
    }
  }

  g_vm.vtis.attachCowCard(&g_vm.cow_card);
  g_vm.vtis.setKeySolver(solveKeyFromLocalVault);

  if (g_vm.eprom_loaded && g_vm.card_loaded) {
    g_vm.resetPeripherals();
    if (g_vm.candi_loaded) {
      g_vm.active_cpu = 1U;
      std::fill(g_vm.ctx_candi.begin(), g_vm.ctx_candi.end(), 0U);
      m68k_set_context(g_vm.ctx_candi.data());
      m68k_init();
      m68k_set_int_ack_callback(gunk68k_int_ack);
      m68k_set_cpu_type(M68K_CPU_TYPE_68EC020);
      m68k_pulse_reset();
      m68k_set_reg(M68K_REG_SP, 0x0013FFFCUL);
      m68k_set_reg(M68K_REG_PC, CANDI_ENTRY_PC);
      m68k_set_reg(M68K_REG_SR, 0x2700U);
      m68k_get_context(g_vm.ctx_candi.data());
    }
    g_vm.active_cpu = 0U;
    std::fill(g_vm.ctx_t2.begin(), g_vm.ctx_t2.end(), 0U);
    m68k_set_context(g_vm.ctx_t2.data());
    m68k_init();
    m68k_set_int_ack_callback(gunk68k_int_ack);
    m68k_set_cpu_type(M68K_CPU_TYPE_68EC020);
    m68k_pulse_reset();
    m68k_get_context(g_vm.ctx_t2.data());
    g_vm.running.store(true);
    setToast(L"Booting 68EC020 Card Emulator on protected working clone gunk_tech2_work.bin (.COW overlay active)");
    return true;
  }
  return false;
}

void emulationWorkerLoop() {
  uint64_t candiCycles = 0ULL;
  uint32_t pitAccum    = 0U;

  while (!g_vm.stop_thread.load()) {
    if (!g_vm.running.load() || !g_vm.eprom_loaded || !g_vm.card_loaded) {
      std::this_thread::sleep_for(std::chrono::milliseconds(15));
      continue;
    }

    // 1. Execute Main Tech 2 MC68332 slice
    g_vm.active_cpu = 0U;
    m68k_set_context(g_vm.ctx_t2.data());
    if (g_vm.candi_loaded) g_vm.t2_sim[0x0FF2U] |= 0x80U;
    m68k_set_irq(computeT2Irq());
    const int ran = m68k_execute(8192);
    const uint32_t step = (ran > 0) ? static_cast<uint32_t>(ran) : 1024U;
    g_vm.dbg_pc.store(m68k_get_reg(nullptr, M68K_REG_PC));

    const uint16_t pitr = static_cast<uint16_t>((static_cast<uint16_t>(g_vm.t2_sim[OFF_PITR]) << 8U) |
                                                 g_vm.t2_sim[OFF_PITR + 1U]);
    if (pitr > 0U) {
      pitAccum += step;
      if (pitAccum >= 60000UL) { pitAccum -= 60000UL; g_vm.pit_pending = true; }
    }
    m68k_get_context(g_vm.ctx_t2.data());

    // 2. Execute CANdi MC68331 slice & bridge SJA1000 <-> GunkDong COBS
    if (g_vm.candi_loaded) {
      {
        std::lock_guard<std::mutex> lk(g_vm.can_mtx);
        while (!g_vm.can_rx_q.empty()) {
          const GunkRawCanFrame rf = g_vm.can_rx_q.front();
          g_vm.can_rx_q.pop_front();
          const uint8_t chip = (rf.bus == 0U) ? 0U : 2U;
          g_vm.candi_can[chip].receive(static_cast<uint16_t>(rf.can_id & 0x7FFUL), rf.data, rf.dlc);
        }
        for (uint8_t c = 0U; c < 3U; ++c) {
          CandiCanTxReq tx{};
          if (g_vm.candi_can[c].takeTransmission(c, tx)) {
            if (c == 1U) {
              g_vm.candi_can[1].complete(tx.ticket, true);
            } else {
              g_vm.can_tx_q.push_back(tx);
            }
          }
        }
      }

      while (true) {
        CandiCanTxReq tx{};
        {
          std::lock_guard<std::mutex> lk(g_vm.can_mtx);
          if (g_vm.can_tx_q.empty()) break;
          tx = g_vm.can_tx_q.front();
          g_vm.can_tx_q.pop_front();
        }
        bool ok = true;
        if (!g_vm.bus_poll_paused.load() && g_ui.session.isConnected()) {
          const uint8_t bus = (tx.controller == 2U) ? 1U : 0U;
          if (bus == 1U && tx.hvWake) {
            (void)g_ui.session.setSwcanMode(1U, true, 5U, 150U, tx.canId);
          }
          ok = g_ui.session.sendRawCan(bus, tx.canId, tx.data, tx.dlc, false);
          g_vm.last_tx_ms[bus].store(gd_studio::qpcNowMs());
        }
        g_vm.candi_can[tx.controller].complete(tx.ticket, ok);
      }

      g_vm.active_cpu = 1U;
      m68k_set_context(g_vm.ctx_candi.data());
      g_vm.candi_periph.advance(candiCycles);
      m68k_set_irq(computeCandiIrq());
      const int cran = m68k_execute(2048);
      candiCycles += static_cast<uint64_t>((cran > 0) ? cran : 512);
      g_vm.candi_periph.advance(candiCycles);
      m68k_get_context(g_vm.ctx_candi.data());

      while (!g_vm.candi_periph.serial.events.empty()) {
        g_vm.t2_uart.rx.push_back(g_vm.candi_periph.serial.events.front());
        g_vm.candi_periph.serial.events.pop_front();
      }
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

// ============================================================================
// UI Actions: Import 32 MB Card, Copy to Handheld SD, Auto-SAS, Standalone Programmer
// ============================================================================
void actionImportTech2Bin() {
  wchar_t fileBuf[MAX_PATH]{};
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = g_ui.hwnd;
  ofn.lpstrFilter = L"32 MB 68EC020 PCMCIA Card Image (*.bin)\0*.bin\0All Files (*.*)\0*.*\0";
  ofn.lpstrFile   = fileBuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
  ofn.lpstrTitle  = L"Select Master 32 MB PCMCIA Card Image (Read-Only \u2014 Cloned to Protected Working Copy)";
  if (!GetOpenFileNameW(&ofn)) return;

  g_vm.running.store(false);
  if (loadEpromAndWorkingCard(fileBuf)) {
    setToast(L"Cloned master 32 MB card image into protected .COW working workspace (source untouched!).");
  }
}

void actionLoadEpromBin() {
  wchar_t fileBuf[MAX_PATH]{};
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = g_ui.hwnd;
  ofn.lpstrFilter = L"256 KB 68K Boot ROM (eprom.bin)\0*.bin\0All Files (*.*)\0*.*\0";
  ofn.lpstrFile   = fileBuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
  ofn.lpstrTitle  = L"Select 256 KB 68K Boot ROM (eprom.bin)";
  if (!GetOpenFileNameW(&ofn)) return;

  const std::wstring dst = gunk_vtis::getWindowsWorkingTech2Dir(true) + L"\\eprom.bin";
  if (_wcsicmp(fileBuf, dst.c_str()) != 0) CopyFileW(fileBuf, dst.c_str(), FALSE);
  g_ui.epromPath = dst;
  g_vm.running.store(false);
  (void)loadEpromAndWorkingCard(L"");
}

void actionCopyWorkingBinToHandheldSd() {
  if (g_ui.workBinPath.empty() || GetFileAttributesW(g_ui.workBinPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
    setToast(L"Import a 32 MB card image first before copying to Handheld MicroSD.");
    return;
  }
  wchar_t foundDrive[16]{};
  const DWORD mask = GetLogicalDrives();
  for (int d = 0; d < 26; ++d) {
    if ((mask & (1UL << d)) == 0U) continue;
    wchar_t root[8] = { static_cast<wchar_t>(L'A' + d), L':', L'\\', L'\0' };
    if (GetDriveTypeW(root) == DRIVE_REMOVABLE) {
      wcscpy_s(foundDrive, root);
      break;
    }
  }
  if (foundDrive[0] == L'\0') {
    setToast(L"No removable FAT32/exFAT MicroSD card detected on Windows.");
    return;
  }
  const std::wstring dstDir  = std::wstring(foundDrive) + L"tech2";
  CreateDirectoryW(dstDir.c_str(), nullptr);
  const std::wstring dstFile = dstDir + L"\\gunk_tech2_work.bin";
  if (CopyFileW(g_ui.workBinPath.c_str(), dstFile.c_str(), FALSE)) {
    if (!g_ui.epromPath.empty()) {
      CopyFileW(g_ui.epromPath.c_str(), (dstDir + L"\\eprom.bin").c_str(), FALSE);
    }
    setToast(L"Copied protected working clone -> " + dstFile);
  } else {
    setToast(L"Failed copying gunk_tech2_work.bin to " + dstDir);
  }
}

void actionManualAutoSas() {
  if (!g_vm.cow_card.isOpen()) {
    setToast(L"Load a 32 MB working card image first.");
    return;
  }
  gunk_vtis::SasGrantSummary sum{};
  if (gunk_vtis::autoGrantSasOnCowCard(g_vm.cow_card, "YS3FH49Y661000001", solveKeyFromLocalVault, nullptr, sum)) {
    setToast(L"Security Access Granted Offline (POST_AUTH 0xB1 0x00, 16/16 Free Shots in .COW overlay)");
  } else {
    setToast(L"Auto-SAS: " + gunk_vtis::utf8ToWideStr(sum.detail));
  }
}

void actionRunOfflineGunkSps() {
  if (g_ui.spsBusy.load()) return;
  if (!g_ui.session.isConnected()) {
    setToast(L"Connect GunkDong (--port COMx or USB-C) before running Standalone Programmer.");
    return;
  }
  const int choice = gd_studio::ownerdraw_ui::showThemedModalDialog(
      g_ui.hwnd,
      L"Standalone Programmer \u2014 Select Stock vs Custom Upgrade",
      L"Background Calibrator & Standalone Programmer \u2014 Direct Dongle Staged Flash\n\n"
      L"Choose target calibration mode for Steering Lock & Keys (CIM):",
      {
        {IDYES,    L"FACTORY STOCK SOFTWARE",  gd_studio::ownerdraw_ui::OBTN_CYAN},
        {IDNO,     L"CUSTOM UPGRADE SOFTWARE", gd_studio::ownerdraw_ui::OBTN_EMERALD},
        {IDCANCEL, L"CANCEL",                  gd_studio::ownerdraw_ui::OBTN_NEUTRAL},
      },
      g_ui.scale);
  if (choice == IDCANCEL) return;
  const auto mode = (choice == IDYES) ? gunk_vtis::GunkSpsCalMode::FACTORY_STOCK
                                      : gunk_vtis::GunkSpsCalMode::GUNK_ENHANCED;

  if (g_ui.spsWorker.joinable()) g_ui.spsWorker.join();
  g_ui.spsBusy.store(true);
  g_ui.spsWorker = std::thread([mode]() {
    std::vector<std::string> dirs;
    dirs.push_back(gunk_vtis::wideToUtf8Str(gunk_vtis::getWindowsGunkSuiteSpsCacheDir(true)));
    dirs.push_back(gunk_vtis::wideToUtf8Str(gd_studio::local_vault_ui::getLocalPackagesDir(false)));
    if (const char *envDir = std::getenv("GUNK_SPS_DIR")) {
      if (envDir[0]) dirs.push_back(envDir);
    }

    gunk_vtis::ResolvedSpsCalibration cal{};
    if (!gunk_vtis::resolveCim12842079FromDirectories(dirs, mode, nullptr, cal)) {
      setToast(L"Standalone Programmer: " + gunk_vtis::utf8ToWideStr(cal.error));
      g_ui.spsBusy.store(false);
      return;
    }

    auto isotpFn = [](uint8_t bus, uint16_t txId, uint16_t rxId, const uint8_t *txPdu, uint16_t txLen,
                      std::vector<uint8_t> &rxOut, uint8_t *outNrc, uint32_t timeoutMs) -> bool {
      g_vm.last_tx_ms[bus == 0U ? 0 : 1].store(gd_studio::qpcNowMs());
      const bool ok = g_ui.session.transceiveHwIsotp(bus, txId, rxId, txPdu, txLen, rxOut, timeoutMs, true, outNrc);
      if (ok) g_vm.last_rx_ms[bus == 0U ? 0 : 1].store(gd_studio::qpcNowMs());
      return ok;
    };
    auto sleepFn = [](uint32_t ms) { Sleep(ms); };
    auto saveBakFn = [](const uint8_t raw512[512], const char *vin17, std::string &outPath) -> bool {
      const std::wstring dir = gd_studio::sec_local::getLocalBackupsDir(true);
      const std::wstring p   = dir + L"\\CIM_" + gunk_vtis::utf8ToWideStr(vin17[0] ? vin17 : "UNKNOWN") + L"_93LC66A.bin";
      HANDLE hf = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
      if (hf == INVALID_HANDLE_VALUE) return false;
      DWORD wr = 0;
      const bool ok = WriteFile(hf, raw512, 512U, &wr, nullptr) && wr == 512U;
      CloseHandle(hf);
      outPath = gunk_vtis::wideToUtf8Str(p);
      return ok;
    };
    auto blkxFn = [](uint8_t kind, const uint8_t *img, uint32_t len, uint32_t, const uint8_t[32], std::string &outErr) -> bool {
      {
        std::lock_guard<std::mutex> lk(g_ui.seed_mtx);
        g_ui.seed_evts.clear();
      }
      gunk_vtis::HostStageRunStats st{};
      const bool ok = gunk_vtis::runHostBlkxStageJobV2(
          [](uint8_t cmd, const void *pl, uint16_t plen, uint8_t &rspCmd, std::vector<uint8_t> &rsp, uint32_t tms) {
            return g_ui.session.exchangeCustomRpc(cmd, pl, plen, rspCmd, rsp, tms);
          },
          [](GdBlkxJobSeedEvt &ev) -> bool {
            std::lock_guard<std::mutex> lk(g_ui.seed_mtx);
            if (g_ui.seed_evts.empty()) return false;
            ev = g_ui.seed_evts.front();
            g_ui.seed_evts.pop_front();
            return true;
          },
          g_ui.bleLinkActive, kind, img, len, false, 10700U,
          solveKeyFromLocalVault,
          [](uint32_t ms) { Sleep(ms); },
          [](int pct, const char *txt) {
            wchar_t wbuf[128];
            swprintf(wbuf, 128, L"[Background Calibrator %d%%] %hs", pct, txt);
            setToast(wbuf, 8000.0);
          },
          st);
      if (!ok) outErr = st.error;
      return ok;
    };

    const auto keySolverFn = [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
      (void)gd_studio::sec_local::ensureLocalVaultReady(true, nullptr);
      return gd_studio::sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) && (seed == 0U || outKey != 0U);
    };

    const auto res = gunk_vtis::executeOfflineSpsCimProgram(
        isotpFn, sleepFn, saveBakFn, blkxFn,
        [](bool pause) { g_vm.bus_poll_paused.store(pause); },
        []() { (void)gd_studio::sec_local::sweepPostFlashTransientUCodes(g_ui.session, 1500U, nullptr); },
        cal, false, 10700U,
        [](int pct, const char *txt) {
          wchar_t wbuf[128];
          swprintf(wbuf, 128, L"[Background Calibrator %d%%] %hs", pct, txt);
          setToast(wbuf, 8000.0);
        },
        keySolverFn);

    setToast(L"Standalone Programmer: " + gunk_vtis::utf8ToWideStr(res.message), 9000.0);
    g_ui.spsBusy.store(false);
  });
}

// ============================================================================
// Win32 / GDI+ Rendering (320x240 VFD + Keypad + Top-Right USB/BLE & P/I/K HUD)
// ============================================================================
void fillRoundRect(Gdiplus::Graphics &g, const Gdiplus::RectF &rc, float rad,
                   Gdiplus::ARGB fill, Gdiplus::ARGB bdr = 0U, float bdrW = 1.0f) {
  Gdiplus::GraphicsPath p;
  const float d = std::min({rad * 2.0f, rc.Width, rc.Height});
  p.AddArc(rc.X, rc.Y, d, d, 180.0f, 90.0f);
  p.AddArc(rc.X + rc.Width - d, rc.Y, d, d, 270.0f, 90.0f);
  p.AddArc(rc.X + rc.Width - d, rc.Y + rc.Height - d, d, d, 0.0f, 90.0f);
  p.AddArc(rc.X, rc.Y + rc.Height - d, d, d, 90.0f, 90.0f);
  p.CloseFigure();
  if ((fill >> 24U) != 0U) { Gdiplus::SolidBrush br((Gdiplus::Color(fill))); g.FillPath(&br, &p); }
  if ((bdr >> 24U) != 0U)  { Gdiplus::Pen pen((Gdiplus::Color(bdr)), bdrW); g.DrawPath(&pen, &p); }
}

void drawText(Gdiplus::Graphics &g, const std::wstring &txt, Gdiplus::Font *f,
              const Gdiplus::RectF &rc, Gdiplus::ARGB col,
              Gdiplus::StringAlignment ha = Gdiplus::StringAlignmentCenter) {
  Gdiplus::SolidBrush br((Gdiplus::Color(col)));
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(ha);
  fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  g.DrawString(txt.c_str(), -1, f, rc, &fmt, &br);
}

void renderGunk68kWindow(Gdiplus::Graphics &g, int cw, int ch) {
  g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
  g_ui.hits.clear();

  const float s = g_ui.scale;
  Gdiplus::FontFamily fam(L"Segoe UI");
  Gdiplus::Font fTitle(&fam, 19.0f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
  Gdiplus::Font fBtn(&fam, 13.0f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
  Gdiplus::Font fKey(&fam, 14.5f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
  Gdiplus::Font fHud(&fam, 12.5f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

  { Gdiplus::SolidBrush bg((Gdiplus::Color(kColBgMain))); g.FillRectangle(&bg, 0, 0, cw, ch); }
  { Gdiplus::SolidBrush hb((Gdiplus::Color(kColBgHeader))); g.FillRectangle(&hb, 0.0f, 0.0f, (float)cw, 84.0f * s); }

  // Row 1: Blue Square GUNK / 68K Badge + Title + Top-Right USB/BLE Link Pill + Dual-Color Amber TX / Emerald RX P/I/K Squares
  gd_studio::ownerdraw_ui::drawGunk68kBlueTileBadge(g, Gdiplus::RectF(18.0f * s, 7.0f * s, 32.0f * s, 32.0f * s));
  drawText(g, L"GUNK68K  \u2022  68EC020 DIAGNOSTIC CARD EMULATOR & BACKGROUND CALIBRATOR", &fTitle,
           Gdiplus::RectF(58.0f * s, 8.0f * s, 660.0f * s, 30.0f * s), kColTxtPri, Gdiplus::StringAlignmentNear);

  const double nowMs = gd_studio::qpcNowMs();
  float hudRight = static_cast<float>(cw) - 18.0f * s;
  const wchar_t *kBusLabels[3] = { L"P", L"I", L"K" };
  for (int bi = 2; bi >= 0; --bi) {
    const float sq = 26.0f * s;
    hudRight -= sq;
    Gdiplus::RectF rSq(hudRight, 10.0f * s, sq, sq);
    const bool txOn = (nowMs - g_vm.last_tx_ms[bi].load()) <= 180.0;
    const bool rxOn = (nowMs - g_vm.last_rx_ms[bi].load()) <= 180.0;
    if (txOn && rxOn) {
      Gdiplus::SolidBrush bTx((Gdiplus::Color(kColAmberTx)));
      Gdiplus::SolidBrush bRx((Gdiplus::Color(kColEmeraldRx)));
      g.FillRectangle(&bTx, rSq.X, rSq.Y, rSq.Width * 0.5f, rSq.Height);
      g.FillRectangle(&bRx, rSq.X + rSq.Width * 0.5f, rSq.Y, rSq.Width * 0.5f, rSq.Height);
      Gdiplus::Pen pen((Gdiplus::Color(0xFFFFFFFFUL)), 1.2f * s);
      g.DrawRectangle(&pen, rSq.X, rSq.Y, rSq.Width, rSq.Height);
    } else if (txOn) {
      fillRoundRect(g, rSq, 5.0f * s, kColAmberTx, 0xFFFFFFFFUL, 1.1f * s);
    } else if (rxOn) {
      fillRoundRect(g, rSq, 5.0f * s, kColEmeraldRx, 0xFFFFFFFFUL, 1.1f * s);
    } else {
      fillRoundRect(g, rSq, 5.0f * s, kColBgBtn, kColBdrCard, 1.1f * s);
    }
    drawText(g, kBusLabels[bi], &fHud, rSq, (txOn || rxOn) ? 0xFF061014UL : kColTxtSec);
    hudRight -= 6.0f * s;
  }

  const bool isLive = g_ui.session.isConnected();
  const float pillW = 178.0f * s;
  hudRight -= pillW;
  Gdiplus::RectF rLink(hudRight, 10.0f * s, pillW, 26.0f * s);
  const Gdiplus::ARGB linkBg  = isLive ? (g_ui.bleLinkActive ? 0xFF0B2538UL : 0xFF0E2B1EUL) : kColBgBtn;
  const Gdiplus::ARGB linkBdr = isLive ? (g_ui.bleLinkActive ? kColCyanBle : kColEmeraldRx) : kColBdrCard;
  fillRoundRect(g, rLink, 6.0f * s, linkBg, linkBdr, 1.3f * s);
  if (isLive && g_ui.bleLinkActive) {
    gd_studio::ownerdraw_ui::drawBleSignalBars(
        g, Gdiplus::RectF(rLink.X + 8.0f * s, rLink.Y + 6.0f * s, 18.0f * s, 14.0f * s),
        g_ui.session.liveBleSignalBars(), kColCyanBle, kColBdrCard);
    wchar_t btLbl[64];
    swprintf(btLbl, 64, L"BLE %d dBm", (int)g_ui.session.liveBleRssiDbm());
    drawText(g, btLbl, &fHud, Gdiplus::RectF(rLink.X + 30.0f * s, rLink.Y, rLink.Width - 34.0f * s, rLink.Height), kColTxtPri);
  } else {
    drawText(g, isLive ? g_ui.activeLinkName : L"CLICK TO CONNECT USB/BLE", &fHud, rLink, kColTxtPri);
  }
  g_ui.hits.push_back({rLink, L"ConnectToggle", false, []() {
    if (g_ui.session.isConnected()) {
      g_ui.session.disconnect();
      g_ui.bleLinkActive  = false;
      g_ui.activeLinkName = L"OFFLINE";
      setToast(L"Disconnected from GunkDong.");
    } else {
      g_ui.wantBleMode = false;
      g_ui.reqPort.clear();
      connectGunkDongHardware();
    }
  }});

  // Row 2: Action Toolbar
  auto addBtn = [&](float x, float y, float w, float h, const std::wstring &lbl, bool accent, std::function<void()> fn) {
    Gdiplus::RectF rc(x, y, w, h);
    const bool hov = rc.Contains(g_ui.mouseX, g_ui.mouseY);
    Gdiplus::ARGB fill = accent ? (hov ? 0xFF1D4A36UL : 0xFF143526UL)
                                : (hov ? kColBgBtnHov : kColBgBtn);
    fillRoundRect(g, rc, 6.0f * s, fill,
                  accent ? kColEmeraldRx : (hov ? kColCyanBle : kColBdrCard), 1.2f * s);
    drawText(g, lbl, &fBtn, rc, kColTxtPri);
    g_ui.hits.push_back({rc, lbl, accent, std::move(fn)});
  };

  float tx = 18.0f * s;
  const float ty = 44.0f * s, th = 30.0f * s, gap = 8.0f * s;
  addBtn(tx, ty, 138.0f * s, th, L"Import 32 MB Card", true, actionImportTech2Bin); tx += 138.0f * s + gap;
  addBtn(tx, ty, 126.0f * s, th, L"Load eprom.bin", false, actionLoadEpromBin); tx += 126.0f * s + gap;
  addBtn(tx, ty, 108.0f * s, th, L"Reset .COW", false, []() {
    (void)g_vm.cow_card.resetCowOverlay(nullptr);
    setToast(L"Reset Copy-on-Write (.COW) overlay cleanly in <1 ms (master 32 MB card untouched).");
  }); tx += 108.0f * s + gap;
  addBtn(tx, ty, 168.0f * s, th, L"Copy Card to SD", false, actionCopyWorkingBinToHandheldSd); tx += 168.0f * s + gap;
  addBtn(tx, ty, 108.0f * s, th, L"Auto-SAS", true, actionManualAutoSas); tx += 108.0f * s + gap;
  addBtn(tx, ty, 138.0f * s, th, L"Standalone Programmer", true, actionRunOfflineGunkSps); tx += 138.0f * s + gap;
  const std::wstring palLbl = std::wstring(L"VFD: ") + kPalettes[g_ui.paletteIdx].name;
  addBtn(tx, ty, 156.0f * s, th, palLbl, false, []() {
    g_ui.paletteIdx = (g_ui.paletteIdx + 1) % 3;
    InvalidateRect(g_ui.hwnd, nullptr, FALSE);
  });

  // Main Body: Left = Aspect/Integer-Scaled 320x240 VFD Display | Right = Authentic Tech 2 Keypad
  const float bodyY  = 96.0f * s;
  const float bodyH  = static_cast<float>(ch) - bodyY - 38.0f * s;
  const float padW   = 336.0f * s;
  const float vfdMaxW = std::max(320.0f, static_cast<float>(cw) - padW - 54.0f * s);
  const float vfdMaxH = std::max(240.0f, bodyH - 58.0f * s);
  float scaleFactor  = std::min(vfdMaxW / 320.0f, vfdMaxH / 240.0f);
  if (scaleFactor >= 2.0f) scaleFactor = std::floor(scaleFactor); // Crisp integer scaling when >= 2x!
  const float vfdW = 320.0f * scaleFactor;
  const float vfdH = 240.0f * scaleFactor;
  const float vfdX = 18.0f * s + (vfdMaxW - vfdW) * 0.5f;
  const float vfdY = bodyY + 6.0f * s;

  const VfdPalette &pal = kPalettes[g_ui.paletteIdx];
  fillRoundRect(g, Gdiplus::RectF(vfdX - 8.0f * s, vfdY - 8.0f * s, vfdW + 16.0f * s, vfdH + 16.0f * s),
                10.0f * s, kColBgCard, pal.bezel_bdr, 1.8f * s);

  // Blit 320x240 1bpp SED1335 VRAM using nearest-neighbor crisp pixels
  uint8_t mono[240 * 40]{};
  g_vm.sed.renderMono320x240(mono);
  uint32_t rgba[320 * 240];
  const uint32_t fgArgb = 0xFF000000UL | pal.fg_rgb;
  const uint32_t bgArgb = 0xFF000000UL | pal.bg_rgb;
  for (int y = 0; y < 240; ++y) {
    for (int x = 0; x < 320; ++x) {
      const bool on = (mono[y * 40 + (x >> 3)] & (0x80U >> (x & 7))) != 0U;
      rgba[y * 320 + x] = on ? fgArgb : bgArgb;
    }
  }
  Gdiplus::Bitmap vfdBmp(320, 240, 320 * 4, PixelFormat32bppARGB, reinterpret_cast<BYTE *>(rgba));
  const auto prevInterp = g.GetInterpolationMode();
  g.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
  g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
  g.DrawImage(&vfdBmp, Gdiplus::RectF(vfdX, vfdY, vfdW, vfdH));
  g.SetInterpolationMode(prevInterp);

  if (!g_vm.eprom_loaded || !g_vm.card_loaded) {
    drawText(g, L"68K VFD STANDBY \u2014 IMPORT 32 MB CARD IMAGE & 256 KB BOOT ROM", &fTitle,
             Gdiplus::RectF(vfdX, vfdY + vfdH * 0.42f, vfdW, 36.0f * s), 0xFF000000UL | pal.fg_rgb);
  }
  if (!g_ui.overlayToast.empty() && nowMs < g_ui.overlayUntilMs) {
    Gdiplus::RectF rOv(vfdX + 16.0f * s, vfdY + 12.0f * s, vfdW - 32.0f * s, 32.0f * s);
    fillRoundRect(g, rOv, 6.0f * s, 0xE60B151DUL, pal.bezel_bdr, 1.3f * s);
    drawText(g, g_ui.overlayToast, &fBtn, rOv, kColTxtPri);
  }

  // Soft Keys SF1..SF4 directly underneath VFD screen
  const float sfW = (vfdW - 24.0f * s) / 4.0f;
  static constexpr uint8_t kSfCodes[4] = { 0x0AU, 0x06U, 0x07U, 0x08U };
  static const wchar_t *kSfNames[4]    = { L"SF1 [F1]", L"SF2 [F2]", L"SF3 [F3]", L"SF4 [F4]" };
  for (int i = 0; i < 4; ++i) {
    const uint8_t c = kSfCodes[i];
    addBtn(vfdX + i * (sfW + 8.0f * s), vfdY + vfdH + 14.0f * s, sfW, 36.0f * s,
           kSfNames[i], false, [c]() { g_vm.pushKey(c); });
  }

  // Right Panel: Full Tech 2 Physical Keypad (YES/NO, Arrows, ENTER, EXIT, MORE, F0..F9, PWR)
  const float kpX = static_cast<float>(cw) - padW - 18.0f * s;
  fillRoundRect(g, Gdiplus::RectF(kpX, bodyY, padW, bodyH), 10.0f * s, kColBgCard, kColBdrCard, 1.4f * s);

  const float kx = kpX + 16.0f * s;
  const float kw = (padW - 48.0f * s) / 3.0f;
  float ky = bodyY + 14.0f * s;
  const float kh = 40.0f * s, kg = 8.0f * s;

  auto addKey = [&](int col, float y, const wchar_t *lbl, uint8_t code, bool acc = false) {
    Gdiplus::RectF rc(kx + col * (kw + 8.0f * s), y, kw, kh);
    fillRoundRect(g, rc, 7.0f * s, acc ? 0xFF1A3429UL : kColBgBtnHov,
                  acc ? kColEmeraldRx : kColBdrCard, 1.2f * s);
    drawText(g, lbl, &fKey, rc, kColTxtPri);
    g_ui.hits.push_back({rc, lbl, acc, [code]() { g_vm.pushKey(code); }});
  };

  addKey(0, ky, L"YES",  0x0EU); addKey(1, ky, L"\u25B2 UP", 0x09U); addKey(2, ky, L"NO", 0x14U); ky += kh + kg;
  addKey(0, ky, L"\u25C0 LEFT", 0x0BU); addKey(1, ky, L"ENTER", 0x10U, true); addKey(2, ky, L"RIGHT \u25B6", 0x0DU); ky += kh + kg;
  addKey(0, ky, L"EXIT", 0x01U); addKey(1, ky, L"\u25BC DOWN", 0x0CU); addKey(2, ky, L"MORE", 0x19U); ky += kh + kg + 8.0f * s;

  // F0..F9 Keypad Grid
  addKey(0, ky, L"F1 / 1", 0x04U); addKey(1, ky, L"F2 / 2", 0x13U); addKey(2, ky, L"F3 / 3", 0x17U); ky += kh + kg;
  addKey(0, ky, L"F4 / 4", 0x03U); addKey(1, ky, L"F5 / 5", 0x12U); addKey(2, ky, L"F6 / 6", 0x16U); ky += kh + kg;
  addKey(0, ky, L"F7 / 7", 0x02U); addKey(1, ky, L"F8 / 8", 0x11U); addKey(2, ky, L"F9 / 9", 0x15U); ky += kh + kg;
  addKey(0, ky, L"HELP",   0x19U); addKey(1, ky, L"F0 / 0", 0x18U);
  addBtn(kx + 2 * (kw + 8.0f * s), ky, kw, kh, L"PWR RST", false, []() {
    g_vm.running.store(false);
    (void)loadEpromAndWorkingCard(L"");
  });

  // Footer Status Strip
  Gdiplus::SolidBrush fb((Gdiplus::Color(kColBgHeader)));
  g.FillRectangle(&fb, 0.0f, static_cast<float>(ch) - 32.0f * s, static_cast<float>(cw), 32.0f * s);
  drawText(g, g_ui.statusBanner, &fBtn,
           Gdiplus::RectF(18.0f * s, static_cast<float>(ch) - 32.0f * s, static_cast<float>(cw) - 36.0f * s, 32.0f * s),
           kColTxtSec, Gdiplus::StringAlignmentNear);
}

LRESULT CALLBACK Gunk68kWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_CREATE:
      SetTimer(hwnd, 1, 33, nullptr); // ~30 FPS VFD & HUD refresh
      return 0;

    case WM_TIMER:
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;

    case WM_ERASEBKGND:
      return 1;

    case WM_PAINT: {
      PAINTSTRUCT ps{};
      HDC hdc = BeginPaint(hwnd, &ps);
      RECT rc{};
      GetClientRect(hwnd, &rc);
      const int w = std::max<int>(1, rc.right - rc.left);
      const int h = std::max<int>(1, rc.bottom - rc.top);
      Gdiplus::Bitmap back(w, h, PixelFormat32bppARGB);
      {
        Gdiplus::Graphics g(&back);
        renderGunk68kWindow(g, w, h);
      }
      Gdiplus::Graphics gScreen(hdc);
      gScreen.DrawImage(&back, 0, 0);
      EndPaint(hwnd, &ps);
      return 0;
    }

    case WM_MOUSEMOVE:
      g_ui.mouseX = static_cast<float>(GET_X_LPARAM(lp));
      g_ui.mouseY = static_cast<float>(GET_Y_LPARAM(lp));
      return 0;

    case WM_LBUTTONDOWN: {
      const float mx = static_cast<float>(GET_X_LPARAM(lp));
      const float my = static_cast<float>(GET_Y_LPARAM(lp));
      for (const auto &b : g_ui.hits) {
        if (b.rc.Contains(mx, my) && b.onClick) {
          b.onClick();
          InvalidateRect(hwnd, nullptr, FALSE);
          break;
        }
      }
      return 0;
    }

    case WM_KEYDOWN: {
      switch (wp) {
        case VK_RETURN: g_vm.pushKey(0x10U); break;
        case VK_ESCAPE:
        case VK_BACK:   g_vm.pushKey(0x01U); break;
        case VK_UP:     g_vm.pushKey(0x09U); break;
        case VK_DOWN:   g_vm.pushKey(0x0CU); break;
        case VK_LEFT:   g_vm.pushKey(0x0BU); break;
        case VK_RIGHT:  g_vm.pushKey(0x0DU); break;
        case VK_F1:     g_vm.pushKey(0x0AU); break;
        case VK_F2:     g_vm.pushKey(0x06U); break;
        case VK_F3:     g_vm.pushKey(0x07U); break;
        case VK_F4:     g_vm.pushKey(0x08U); break;
        case 'Y':       g_vm.pushKey(0x0EU); break;
        case 'N':       g_vm.pushKey(0x14U); break;
        case 'M':
        case 'H':       g_vm.pushKey(0x19U); break;
        case '0': case VK_NUMPAD0: g_vm.pushKey(0x18U); break;
        case '1': case VK_NUMPAD1: g_vm.pushKey(0x04U); break;
        case '2': case VK_NUMPAD2: g_vm.pushKey(0x13U); break;
        case '3': case VK_NUMPAD3: g_vm.pushKey(0x17U); break;
        case '4': case VK_NUMPAD4: g_vm.pushKey(0x03U); break;
        case '5': case VK_NUMPAD5: g_vm.pushKey(0x12U); break;
        case '6': case VK_NUMPAD6: g_vm.pushKey(0x16U); break;
        case '7': case VK_NUMPAD7: g_vm.pushKey(0x02U); break;
        case '8': case VK_NUMPAD8: g_vm.pushKey(0x11U); break;
        case '9': case VK_NUMPAD9: g_vm.pushKey(0x15U); break;
        default: break;
      }
      return 0;
    }

    case WM_DESTROY:
      KillTimer(hwnd, 1);
      g_vm.running.store(false);
      g_vm.stop_thread.store(true);
      if (g_ui.emuThread.joinable()) g_ui.emuThread.join();
      if (g_ui.spsWorker.joinable()) g_ui.spsWorker.join();
      g_ui.session.disconnect();
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nCmdShow) {
  int argc = 0;
  LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  bool wantSelfTest = false;
  bool wantVerifyWsGate = false;
  std::wstring verifyWsRootArg;
  std::wstring importCardArg;

  if (argv) {
    for (int i = 1; i < argc; ++i) {
      if (_wcsicmp(argv[i], L"--selftest") == 0) {
        wantSelfTest = true;
      } else if (_wcsicmp(argv[i], L"--verify-workspace-gate") == 0) {
        wantVerifyWsGate = true;
        if (i + 1 < argc && argv[i + 1][0] != L'-') verifyWsRootArg = argv[++i];
      } else if (_wcsicmp(argv[i], L"--port") == 0 && (i + 1 < argc)) {
        g_ui.reqPort = argv[++i];
      } else if (_wcsicmp(argv[i], L"--ble") == 0) {
        g_ui.wantBleMode = true;
        if (i + 1 < argc && argv[i + 1][0] != L'-') g_ui.reqPort = argv[++i];
      } else if (_wcsicmp(argv[i], L"--card") == 0 && (i + 1 < argc)) {
        importCardArg = argv[++i];
      } else if (_wcsicmp(argv[i], L"--eprom") == 0 && (i + 1 < argc)) {
        g_ui.epromPath = argv[++i];
      }
    }
    LocalFree(argv);
  }

  if (wantSelfTest) {
    return runCliOfflineSelfTest();
  }
  if (wantVerifyWsGate) {
    const auto rep = gd_studio::workspace_prep::verifyGunk68kWorkspaceReady(verifyWsRootArg);
    HANDLE hStd = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hStd && hStd != INVALID_HANDLE_VALUE) {
      const std::string line = rep.ready
          ? ("[WS_GATE_READY] cals=" + std::to_string(rep.gpack_cal_count) + " gpack_sha=" + rep.gpack_sha256 + "\n")
          : ("[WS_GATE_BLOCKED] " + gd_studio::wideToUtf8(rep.missing_reason) + "\n");
      DWORD wr = 0;
      WriteFile(hStd, line.data(), static_cast<DWORD>(line.size()), &wr, nullptr);
    }
    return rep.ready ? 0 : 3;
  }

  SetProcessDPIAware();
  gd_studio::theme_v246::loadPersistedStudioTheme();
  Gdiplus::GdiplusStartupInput gsi;
  ULONG_PTR gdiToken = 0;
  Gdiplus::GdiplusStartup(&gdiToken, &gsi, nullptr);

  HDC hdcScreen = GetDC(nullptr);
  const int dpi = hdcScreen ? GetDeviceCaps(hdcScreen, LOGPIXELSX) : 96;
  if (hdcScreen) ReleaseDC(nullptr, hdcScreen);
  g_ui.scale = static_cast<float>(dpi) / 96.0f;

  // Mandatory Workspace Prep Gate BEFORE Gunk68K can launch (even if double-clicked in Explorer!)
  if (!gd_studio::workspace_prep::ensureGunk68kWorkspaceOrRunWizard(nullptr, g_ui.scale)) {
    Gdiplus::GdiplusShutdown(gdiToken);
    return 2;
  }

  g_vm.allocate();
  m68k_set_int_ack_callback(gunk68k_int_ack);

  g_ui.hIconBig   = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(IDI_GUNK68K_ICON), IMAGE_ICON,
                                                  GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0));
  g_ui.hIconSmall = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(IDI_GUNK68K_ICON), IMAGE_ICON,
                                                  GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));

  WNDCLASSEXW wc{};
  wc.cbSize        = sizeof(wc);
  wc.style         = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc   = Gunk68kWndProc;
  wc.hInstance     = hInst;
  wc.hCursor       = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
  wc.hIcon         = g_ui.hIconBig ? g_ui.hIconBig : LoadIconW(nullptr, IDI_APPLICATION);
  wc.hIconSm       = g_ui.hIconSmall ? g_ui.hIconSmall : LoadIconW(nullptr, IDI_APPLICATION);
  wc.lpszClassName = L"Gunk68KTech2WorkstationWnd";
  RegisterClassExW(&wc);

  const int winW = static_cast<int>(1120.0f * g_ui.scale);
  const int winH = static_cast<int>(730.0f * g_ui.scale);
  g_ui.hwnd = CreateWindowExW(
      0, wc.lpszClassName,
      L"Gunk68K \u2014 68EC020 Diagnostic Card Emulator v3.0.0",
      WS_OVERLAPPEDWINDOW,
      CW_USEDEFAULT, CW_USEDEFAULT, winW, winH,
      nullptr, nullptr, hInst, nullptr);

  if (g_ui.hIconBig)   SendMessageW(g_ui.hwnd, WM_SETICON, ICON_BIG,   reinterpret_cast<LPARAM>(g_ui.hIconBig));
  if (g_ui.hIconSmall) SendMessageW(g_ui.hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(g_ui.hIconSmall));
  gd_studio::ownerdraw_ui::applyImmersiveDarkWindowChrome(g_ui.hwnd);

  (void)loadEpromAndWorkingCard(importCardArg);
  connectGunkDongHardware();
  g_ui.emuThread = std::thread(emulationWorkerLoop);

  ShowWindow(g_ui.hwnd, nCmdShow);
  UpdateWindow(g_ui.hwnd);

  MSG m;
  while (GetMessageW(&m, nullptr, 0, 0) > 0) {
    TranslateMessage(&m);
    DispatchMessageW(&m);
  }

  if (g_ui.hIconBig)   DestroyIcon(g_ui.hIconBig);
  if (g_ui.hIconSmall) DestroyIcon(g_ui.hIconSmall);
  Gdiplus::GdiplusShutdown(gdiToken);
  return static_cast<int>(m.wParam);
}
