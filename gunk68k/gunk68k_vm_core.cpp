/*
 * Gunk68K(TM) v3.0.0 - Shared MC68332 + Virtual Dual-CAN Co-Processor Runtime Core
 * Embedded Live Inside GunkDongleSuite_9440.exe & Standalone Gunk68K.exe
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "gunk68k_vm_core.h"

#include <commdlg.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>

#include "gunk_workspace_prep.h"
#include "studio_local_vault_ui.h"
#include "studio_ownerdraw_ui.h"
#include "studio_sec_local.h"
#include "studio_theme_v246.h"

extern "C" {
#include "musashi/m68k.h"
}

namespace gunk68k_vm {

namespace {

// ============================================================================
// MC68332 (Main CPU 0) & MC68331 (Bus Co-Processor CPU 1) Hardware Map
// ============================================================================
static constexpr uint32_t A24             = 0x00FFFFFFUL;
static constexpr uint32_t FLASH_SIZE      = 0x00040000UL; // 256 KB Boot Flash
static constexpr uint32_t RAM_BASE        = 0x00100000UL;
static constexpr uint32_t RAM_SIZE        = 0x00100000UL; // 1 MB Main RAM
static constexpr uint32_t CARD_BASE       = 0x00200000UL;
static constexpr uint32_t CARD_WIN        = 0x00100000UL; // 1 MB Banked PCMCIA Window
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

static constexpr uint16_t OFF_PICR  = 0x0A22U;
static constexpr uint16_t OFF_PITR  = 0x0A24U;
static constexpr uint16_t OFF_SCSR  = 0x0C0CU;
static constexpr uint16_t OFF_SCDR  = 0x0C0EU;
static constexpr uint16_t OFF_SPCR0 = 0x0C18U;
static constexpr uint16_t OFF_SPCR1 = 0x0C1AU;
static constexpr uint16_t OFF_SPCR2 = 0x0C1CU;
static constexpr uint16_t OFF_SPCR3 = 0x0C1EU;
static constexpr uint16_t OFF_SPSR  = 0x0C1FU;
static constexpr uint16_t OFF_TICR  = 0x0E08U;
static constexpr uint16_t OFF_CIER  = 0x0E0AU;
static constexpr uint16_t OFF_HSRR0 = 0x0E18U;
static constexpr uint16_t OFF_HSRR1 = 0x0E1AU;
static constexpr uint16_t OFF_CISR  = 0x0E20U;

static constexpr uint32_t CANDI_ROM_BASE = 0x00010000UL;
static constexpr size_t   CANDI_ROM_SIZE = 0x00010000UL; // 64 KB
static constexpr uint32_t CANDI_RAM_BASE = 0x00100000UL;
static constexpr size_t   CANDI_RAM_SIZE = 0x00040000UL; // 256 KB
static constexpr uint32_t CANDI_ENTRY_PC = 0x00010040UL;
static constexpr uint32_t CANDI_INV_BASE = 0x00004000UL;
static constexpr size_t   CANDI_INV_SIZE = 203U;

static constexpr uint16_t BREAK_MARKER = 0x100U;
static constexpr uint32_t VRAM_SIZE    = 65536UL;

struct VfdPaletteDef {
  const wchar_t *name;
  uint32_t       bg_rgb;
  uint32_t       fg_rgb;
  Gdiplus::ARGB  bezel_bdr;
};

static constexpr VfdPaletteDef kVfdPalettes[3] = {
  { L"Classic Green", 0x04140CU, 0x3DFF9CU, 0xFF28B872UL },
  { L"Nordic Blue",   0x041226U, 0xE8F6FFU, 0xFF2F92FFUL },
  { L"Warm Amber",    0x180E02U, 0xFFB838U, 0xFFE09220UL },
};

uint8_t getFontRow8x8(uint8_t c, uint8_t row) {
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
    case '*': { static const uint8_t g[8]={0,0,0x28,0x10,0x28,0,0,0}; return g[row]; }
    case '.': { static const uint8_t g[8]={0,0,0,0,0,0,0x18,0}; return g[row]; }
    case ':': { static const uint8_t g[8]={0,0,0x18,0,0x18,0,0,0}; return g[row]; }
    case '\'':{ static const uint8_t g[8]={0x0c,0x0c,0x18,0,0,0,0,0}; return g[row]; }
    case '[': { static const uint8_t g[8]={0,0x1c,0x10,0x10,0x10,0x10,0x1c,0}; return g[row]; }
    case ']': { static const uint8_t g[8]={0,0x38,0x08,0x08,0x08,0x08,0x38,0}; return g[row]; }
    case '-': { static const uint8_t g[8]={0,0,0,0x7e,0,0,0,0}; return g[row]; }
    case '>': { static const uint8_t g[8]={0,0x60,0x30,0x18,0x30,0x60,0,0}; return g[row]; }
    case '<': { static const uint8_t g[8]={0,0x06,0x0c,0x18,0x0c,0x06,0,0}; return g[row]; }
    case '/': { static const uint8_t g[8]={0,0x06,0x0c,0x18,0x30,0x60,0,0}; return g[row]; }
    case '(': { static const uint8_t g[8]={0,0x0c,0x18,0x18,0x18,0x0c,0,0}; return g[row]; }
    case ')': { static const uint8_t g[8]={0,0x30,0x18,0x18,0x18,0x30,0,0}; return g[row]; }
    case ',': { static const uint8_t g[8]={0,0,0,0,0,0x18,0x18,0x30}; return g[row]; }
    case '!': { static const uint8_t g[8]={0,0x18,0x18,0x18,0x18,0,0x18,0}; return g[row]; }
    case '=': { static const uint8_t g[8]={0,0,0x7e,0,0x7e,0,0,0}; return g[row]; }
    case '_': { static const uint8_t g[8]={0,0,0,0,0,0,0x7e,0}; return g[row]; }
    case '&': { static const uint8_t g[8]={0,0x38,0x6c,0x38,0x76,0xcc,0x7b,0}; return g[row]; }
    case '+': { static const uint8_t g[8]={0,0x18,0x18,0x7e,0x18,0x18,0,0}; return g[row]; }
    case '?': { static const uint8_t g[8]={0,0x3c,0x66,0x0c,0x18,0,0x18,0}; return g[row]; }
    case '%': { static const uint8_t g[8]={0,0x62,0x64,0x08,0x10,0x26,0x46,0}; return g[row]; }
    case '@': { static const uint8_t g[8]={0,0x3c,0x42,0x99,0xa5,0x9e,0x40,0x3c}; return g[row]; }
    case '#': { static const uint8_t g[8]={0,0x24,0x7e,0x24,0x7e,0x24,0,0}; return g[row]; }
    case '$': { static const uint8_t g[8]={0,0x18,0x3e,0x60,0x3c,0x06,0x7c,0x18}; return g[row]; }
    case '"': { static const uint8_t g[8]={0,0x66,0x66,0x44,0,0,0,0}; return g[row]; }
    default:  return 0U;
  }
}

struct Sed1335 {
  std::array<uint8_t, VRAM_SIZE> vram{};
  uint32_t cursor       = 0U;
  uint8_t  cmd          = 0U;
  uint8_t  params[16]{};
  uint8_t  param_len    = 0U;
  uint8_t  params_left  = 0U;
  uint8_t  status       = 0x00U;
  uint32_t data_wr      = 0U;
  uint32_t cmd_wr       = 0U;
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
    cursor = 0U; cmd = 0U;
    std::memset(params, 0, sizeof(params));
    param_len = params_left = status = 0U;
    data_wr = cmd_wr = 0U;
    sad1 = 0x0000U; sad2 = 0x1000U; ap = 40U;
    fx = 8U; fy = 8U; system_set = 0x30U;
    cgram_addr = 0U; overlay_mode = 0U; cursor_dir = 0U;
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

    ++cmd_wr;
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
      uint8_t *dstRow        = outMono + y * 40;
      const uint32_t l1_base = l1_gfx ? (sad1 + static_cast<uint32_t>(y) * effAp)
                                      : (sad1 + static_cast<uint32_t>(y / effFy) * effAp);
      const uint32_t l2_base = sad2 + static_cast<uint32_t>(y) * effAp;
      const uint8_t  glyph_y = static_cast<uint8_t>(y % effFy);

      if (effFx == 8U) {
        for (int col = 0; col < 40; ++col) {
          uint8_t b1 = 0U;
          if (l1_on) {
            if (l1_gfx) {
              b1 = vram[(l1_base + col) & 0xFFFFU];
            } else {
              const uint8_t ch = vram[(l1_base + col) & 0xFFFFU];
              if (use_cg) {
                if (glyph_y < cg_str) b1 = vram[(cgram_addr + static_cast<uint32_t>(ch) * cg_str + glyph_y) & 0xFFFFU];
              } else if (glyph_y < 8U) {
                b1 = getFontRow8x8(ch, glyph_y);
              }
            }
          }
          const uint8_t b2 = l2_on ? vram[(l2_base + col) & 0xFFFFU] : 0U;
          if (!l1_on || !l2_on) dstRow[col] = b1 | b2;
          else if (comb == 1U)  dstRow[col] = b1 ^ b2;
          else if (comb == 2U)  dstRow[col] = b1 & b2;
          else                  dstRow[col] = b1 | b2;
        }
      } else {
        for (int col = 0; col < 40; ++col) {
          uint8_t outByte = 0U;
          for (int bit = 0; bit < 8; ++bit) {
            const int x = col * 8 + bit;
            bool first = false;
            if (l1_on) {
              if (l1_gfx) {
                first = ((vram[(l1_base + (x >> 3)) & 0xFFFFU] & (0x80U >> (x & 7))) != 0U);
              } else {
                const uint8_t ch = vram[(l1_base + (x / effFx)) & 0xFFFFU];
                const uint8_t b  = static_cast<uint8_t>(7U - (x % effFx));
                if (use_cg) {
                  if (glyph_y < cg_str) {
                    first = ((vram[(cgram_addr + static_cast<uint32_t>(ch) * cg_str + glyph_y) & 0xFFFFU] >> b) & 1U) != 0U;
                  }
                } else if (glyph_y < 8U) {
                  first = ((getFontRow8x8(ch, glyph_y) >> b) & 1U) != 0U;
                }
              }
            }
            const bool second = l2_on && ((vram[(l2_base + (x >> 3)) & 0xFFFFU] & (0x80U >> (x & 7))) != 0U);
            bool px = false;
            if (!l1_on || !l2_on) px = first || second;
            else if (comb == 1U)  px = first ^ second;
            else if (comb == 2U)  px = first && second;
            else                  px = first || second;
            if (px) outByte |= static_cast<uint8_t>(0x80U >> bit);
          }
          dstRow[col] = outByte;
        }
      }
    }
  }

  std::string extractTextScreenAscii() const {
    if (!display_on || data_wr == 0U || (overlay_mode & 0x04U) != 0U) return "";
    const uint32_t effAp = (ap > 0U) ? ap : 40U;
    const int rows = (fy >= 8U) ? (240 / static_cast<int>(fy)) : 30;
    std::string out;
    for (int r = 0; r < rows; ++r) {
      const uint32_t base = sad1 + static_cast<uint32_t>(r) * effAp;
      char rowBuf[42]{};
      int lastNonSpace = -1;
      for (int c = 0; c < 40; ++c) {
        const uint8_t ch = vram[(base + static_cast<uint32_t>(c)) & 0xFFFFU];
        const char outCh = (ch >= 0x20U && ch <= 0x7EU) ? static_cast<char>(ch) : ' ';
        rowBuf[c] = outCh;
        if (outCh != ' ') lastNonSpace = c;
      }
      if (lastNonSpace >= 0) {
        rowBuf[lastNonSpace + 1] = '\0';
        out += rowBuf;
        out += '\n';
      }
    }
    return out;
  }

  bool isOnWelcomeSplash() const {
    const std::string txt = extractTextScreenAscii();
    if (txt.empty()) return false;
    const bool hasVer = (txt.find("148.") != std::string::npos) ||
                        (txt.find("Software Version") != std::string::npos) ||
                        (txt.find("Operations") != std::string::npos) ||
                        (txt.find("Version") != std::string::npos);
    const bool hasEnt = (txt.find("ENTER") != std::string::npos) ||
                        (txt.find("Enter") != std::string::npos);
    return hasVer && hasEnt;
  }
};

uint32_t countMonoLitPixels(const uint8_t mono[240 * 40]) {
  uint32_t cnt = 0U;
  for (size_t i = 0U; i < 240U * 40U; ++i) {
    uint8_t b = mono[i];
    while (b != 0U) {
      cnt += (b & 1U);
      b >>= 1U;
    }
  }
  return cnt;
}

template <size_t CAP>
struct RingU16 {
  uint16_t buf[CAP]{};
  size_t   head  = 0U;
  size_t   tail  = 0U;
  size_t   count = 0U;

  void clear() { head = tail = count = 0U; }
  bool empty() const { return count == 0U; }
  bool full() const { return count >= CAP; }
  bool push(uint16_t v) {
    if (count >= CAP) return false;
    buf[tail] = v;
    tail = (tail + 1U) % CAP;
    ++count;
    return true;
  }
  bool pop(uint16_t &out) {
    if (count == 0U) return false;
    out = buf[head];
    head = (head + 1U) % CAP;
    --count;
    return true;
  }
  uint16_t front() const { return (count > 0U) ? buf[head] : 0U; }
};

struct Uart16550 {
  uint8_t       regs[8]{};
  uint8_t       divisor[2]{};
  uint8_t       tx[1024]{};
  size_t        txLen    = 0U;
  RingU16<1024> rx{};
  bool          txIrq    = false;
  bool          lineAck  = false;
  bool          activity = false;
  bool          stopped  = false;

  void reset() {
    std::memset(regs, 0, sizeof(regs));
    std::memset(divisor, 0, sizeof(divisor));
    txLen = 0U;
    rx.clear();
    txIrq = lineAck = activity = stopped = false;
  }

  bool receiveIdle() const {
    return (txLen == 0U) && (rx.empty() || (activity && rx.front() == BREAK_MARKER));
  }

  bool isThrWrite(uint32_t address) const {
    return (((address >> 1U) & 7U) == 0U) && ((regs[3] & 0x80U) == 0U);
  }

  bool needsProcessor(uint32_t address, uint8_t value) const {
    const size_t idx = static_cast<size_t>((address >> 1U) & 7U);
    if ((regs[3] & 0x80U) != 0U && idx < 2U) return false;
    return (idx == 0U && ((regs[4] & 0x10U) == 0U || ((regs[3] & 0x3FU) == 0x3FU && value == 0U))) ||
           (idx == 3U && (value & 0x40U) != 0U && (regs[3] & 0x40U) == 0U);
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
        uint16_t ev = 0U;
        const bool had = rx.pop(ev);
        if (had && ev != BREAK_MARKER && txLen == 0U && (rx.empty() || rx.front() == BREAK_MARKER)) {
          activity = true;
        }
        return (had && ev != BREAK_MARKER) ? static_cast<uint8_t>(ev & 0xFFU) : 0U;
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
      default:
        return regs[idx];
    }
  }

  bool write(uint32_t address, uint8_t value, uint8_t *outFrame, size_t maxOut, size_t &outLen) {
    outLen = 0U;
    const size_t idx = static_cast<size_t>((address >> 1U) & 7U);
    if ((regs[3] & 0x80U) != 0U && idx < 2U) {
      divisor[idx] = value;
      return false;
    }
    bool hasFrame = false;
    switch (idx) {
      case 0:
        if ((regs[3] & 0x3FU) == 0x3FU && value == 0U) {
          activity = true;
          outLen   = (txLen <= maxOut) ? txLen : maxOut;
          if (outLen > 0U) std::memcpy(outFrame, tx, outLen);
          txLen    = 0U;
          hasFrame = true;
        } else if ((regs[4] & 0x10U) != 0U) {
          rx.push(value);
        } else if (txLen < sizeof(tx)) {
          if (txLen == 0U) activity = false;
          tx[txLen++] = value;
        } else {
          stopped = true;
        }
        txIrq = true;
        break;
      case 1:
        if ((value & 2U) != 0U && (regs[1] & 2U) == 0U) txIrq = true;
        regs[1] = value;
        break;
      case 2:
        rx.clear();
        txLen    = 0U;
        lineAck  = false;
        activity = true;
        break;
      case 3:
        if ((value & 0x40U) != 0U && (regs[3] & 0x40U) == 0U) {
          activity = true;
          outLen   = (txLen <= maxOut) ? txLen : maxOut;
          if (outLen > 0U) std::memcpy(outFrame, tx, outLen);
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

struct CandiSerial {
  RingU16<2048> input{};
  uint8_t       rxReg      = 0U;
  uint16_t      flags      = 0U;
  uint16_t      readFlags  = 0U;
  uint64_t      nextRxCyc  = 0ULL;
  bool          txBusy     = false;
  uint8_t       txByte     = 0U;
  uint64_t      txDeadline = 0ULL;
  RingU16<2048> events{};
  bool          pendingBrk = false;

  bool queueFrame(const uint8_t *bytes, size_t len) {
    if (input.count + len + 1U > 2048U) return false;
    for (size_t i = 0; i < len; ++i) input.push(bytes[i]);
    input.push(BREAK_MARKER);
    return true;
  }

  uint16_t status() const { return static_cast<uint16_t>(flags | (txBusy ? 0U : 0x180U)); }
  uint16_t readStatus() { readFlags = flags; return status(); }
  uint8_t  readData() { flags &= static_cast<uint16_t>(~readFlags); readFlags = 0U; return rxReg; }

  bool writeData(uint8_t val, uint64_t nowCyc, uint64_t charCyc) {
    if (txBusy || events.count >= 2047U) return false;
    txBusy     = true;
    txByte     = val;
    txDeadline = nowCyc + charCyc;
    return true;
  }

  void sendBreak() { pendingBrk = true; }

  void advance(uint64_t nowCyc, uint16_t control, uint64_t charCyc) {
    if (txBusy && nowCyc >= txDeadline) {
      txBusy = false;
      events.push(txByte);
    }
    if (pendingBrk && !txBusy && !events.full()) {
      events.push(BREAK_MARKER);
      pendingBrk = false;
    }
    if ((control & 4U) == 0U || nowCyc < nextRxCyc || (flags & 0x40U) != 0U) return;
    uint16_t ev = 0U;
    if (input.pop(ev)) {
      const bool isBrk = (ev == BREAK_MARKER);
      rxReg     = isBrk ? 0U : static_cast<uint8_t>(ev & 0xFFU);
      flags    |= static_cast<uint16_t>(0x40U | (isBrk ? 2U : 0U));
      nextRxCyc = nowCyc + charCyc;
    }
  }

  bool interrupt(uint16_t control) const {
    const uint16_t st = status();
    return (((control & 0x20U) != 0U) && ((st & 0x48U) != 0U)) ||
           (((control & 0x80U) != 0U) && ((st & 0x100U) != 0U)) ||
           (((control & 0x40U) != 0U) && ((st & 0x80U) != 0U));
  }
};

struct CandiPeripherals {
  uint8_t     regs[0x700]{};
  CandiSerial serial{};
  uint64_t    nowCyc               = 0ULL;
  bool        pitHasDeadline       = false;
  uint64_t    pitDeadline          = 0ULL;
  bool        pitPending           = false;
  uint16_t    gptCounter           = 0U;
  uint16_t    gptPrescaler         = 0U;
  bool        gptCprWritten        = false;
  uint64_t    gptOverflowEpoch     = 0ULL;
  bool        gptOverflowReadValid = false;
  uint64_t    gptOverflowReadEpoch = 0ULL;

  void reset() {
    std::memset(regs, 0, sizeof(regs));
    regs[0x305] = 0x0FU;
    regs[0x309] = 4U;
    serial = CandiSerial{};
    nowCyc = 0ULL;
    pitHasDeadline = pitPending = false;
    pitDeadline = 0ULL;
    gptCounter = gptPrescaler = 0U;
    gptCprWritten = false;
    gptOverflowEpoch = 0ULL;
    gptOverflowReadValid = false;
    gptOverflowReadEpoch = 0ULL;
  }

  uint16_t word(size_t off) const {
    return static_cast<uint16_t>((static_cast<uint16_t>(regs[off]) << 8U) | regs[off + 1U]);
  }

  uint64_t charCycles() const {
    const uint16_t br = std::max<uint16_t>(1U, word(0x308U) & 0x1FFFU);
    return 320ULL * br;
  }

  bool externalIrqEnabled(uint8_t level) const {
    return (level >= 2U && level <= 4U) && ((regs[0x11FU] & (1U << level)) != 0U);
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
      pitHasDeadline = false;
      pitPending     = false;
    } else {
      const uint64_t period = static_cast<uint64_t>(pitr & 255U) * 2048ULL * ((pitr & 0x100U) ? 512ULL : 1ULL);
      if (!pitHasDeadline) {
        pitHasDeadline = true;
        pitDeadline    = now + period;
      } else if (now >= pitDeadline) {
        pitPending  = true;
        pitDeadline = now + period;
      }
    }
  }

  bool interrupt(uint8_t &outLevel, uint32_t &outVec) const {
    outLevel = 0U;
    outVec   = 0xFFFFFFFFUL;
    const uint8_t sciLvl = regs[0x304U] & 7U;
    if (sciLvl != 0U && (word(0x300U) & 0x8000U) == 0U && serial.interrupt(word(0x30AU))) {
      outLevel = sciLvl;
      outVec   = static_cast<uint32_t>(regs[0x305U] & 0xFEU);
    }
    const uint16_t picr   = word(0x122U);
    const uint8_t  pitLvl = static_cast<uint8_t>((picr >> 8U) & 7U);
    if (pitPending && pitLvl > outLevel) {
      outLevel = pitLvl;
      outVec   = static_cast<uint32_t>(picr & 255U);
    }
    const uint16_t icr    = word(4U);
    const uint8_t  gptLvl = static_cast<uint8_t>((icr >> 8U) & 7U);
    if ((regs[0x23U] & regs[0x21U] & 0x80U) != 0U &&
        (word(0U) & 0x8000U) == 0U && (word(0U) & 15U) != 0U && gptLvl > outLevel) {
      outLevel = gptLvl;
      outVec   = static_cast<uint32_t>((icr & 0xF0U) | (((icr >> 12U) == 9U) ? 0U : 9U));
    }
    return outLevel != 0U;
  }

  uint32_t acknowledge(uint8_t level) {
    uint8_t prio = 0U;
    uint32_t vec = 0xFFFFFFFFUL;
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
      case 0xFFF90EUL: case 0xFFF90FUL: case 0xFFF910UL:
      case 0xFFF911UL: case 0xFFF912UL: case 0xFFF913UL: return 0U;
      case 0xFFF922UL: return regs[0x22U];
      case 0xFFF923UL:
        gptOverflowReadValid = (regs[0x23U] & 0x80U) != 0U;
        gptOverflowReadEpoch = gptOverflowEpoch;
        return regs[0x23U];
      default: return 0U;
    }
  }

  void write8(uint32_t addr, uint8_t value) {
    if (addr == 0xFFFC0BUL && (value & 1U) != 0U && (regs[0x30BU] & 1U) == 0U) {
      serial.sendBreak();
    }
    if (addr == 0xFFFC05UL) {
      regs[0x305U] = value | 1U;
    } else if (addr == 0xFFF921UL) {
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
  uint8_t  controller = 0U; // 0 = P-Bus 500k, 1 = Mid, 2 = I-Bus 33.3k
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
  uint32_t cancel[16]{};
  uint8_t  cancelCnt  = 0U;

  void reset() {
    std::memset(this, 0, sizeof(*this));
    regs[0] = 1U; regs[2] = 0x3CU; regs[13] = 96U; regs[31] = 5U;
    nextTicket = 1U;
  }

  bool pelican() const { return (regs[31] & 0x80U) != 0U; }
  bool inReset() const { return (regs[0] & 1U) != 0U; }

  void cancelPending() {
    if (hasPending && dispatched) {
      if (cancelCnt < 16U) cancel[cancelCnt++] = pendTicket;
      else {
        std::memmove(&cancel[0], &cancel[1], 15U * sizeof(uint32_t));
        cancel[15] = pendTicket;
      }
    }
    hasPending = dispatched = false;
  }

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
        if (inReset()) {
          cancelPending();
          rxHead = rxCount = rxBytes = 0U;
          regs[3] = 0U;
          regs[2] = 0x3CU;
        } else if (wasReset) {
          regs[2] = 0x0CU;
        }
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
          cancelPending();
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
    for (uint8_t i = 0U; i < cancelCnt; ++i) {
      if (cancel[i] == ticket) {
        if (i + 1U < cancelCnt) std::memmove(&cancel[i], &cancel[i + 1U], (cancelCnt - 1U - i) * sizeof(uint32_t));
        --cancelCnt;
        return;
      }
    }
    if (!dispatched || !hasPending || pendTicket != ticket) return;
    hasPending = dispatched = false;
    regs[2]  = txOk ? static_cast<uint8_t>((regs[2] & ~0x20U) | 0x0CU)
                    : static_cast<uint8_t>((regs[2] & ~0x28U) | 0x04U);
    regs[3] |= regs[4] & 2U;
  }

  bool accepts(uint16_t id, const uint8_t *data, uint8_t dlc, uint8_t btr0, uint8_t btr1) const {
    const uint8_t presc = regs[6] & 0x3FU;
    const bool btrMatch = ((presc == (btr0 & 0x3FU)) && (regs[7] == btr1)) ||
                          ((btr0 == 0xDDU) && (presc == 0x07U) && (regs[7] == 0x36U));
    if (!btrMatch) return false;
    if (!pelican() || inReset() || (regs[0] & 0x14U) != 0U) return false;

    const uint8_t idHi = static_cast<uint8_t>(id >> 3U);
    const uint8_t idLo = static_cast<uint8_t>(id << 5U);
    const uint8_t d0   = (dlc >= 1U && data) ? data[0] : 0U;
    const uint8_t d1   = (dlc >= 2U && data) ? data[1] : 0U;

    if ((regs[0] & 0x08U) != 0U) {
      const uint8_t key[4]   = { idHi, idLo, d0, d1 };
      const uint8_t valid[4] = {
        0xFFU, 0xF0U,
        static_cast<uint8_t>((dlc >= 1U) ? 0xFFU : 0x00U),
        static_cast<uint8_t>((dlc >= 2U) ? 0xFFU : 0x00U)
      };
      for (uint8_t i = 0U; i < 4U; ++i) {
        if (((key[i] ^ filter[i]) & (~filter[i + 4U]) & valid[i]) != 0U) return false;
      }
      return true;
    }

    const uint8_t d0HiMask = (dlc >= 1U) ? 0x0FU : 0x00U;
    const bool f1Match =
        (((idHi ^ filter[0]) & (~filter[4])) == 0U) &&
        (((idLo ^ filter[1]) & (~filter[5]) & 0xF0U) == 0U) &&
        ((((d0 >> 4U) ^ filter[1]) & (~filter[5]) & d0HiMask) == 0U) &&
        ((((d0 & 0x0FU) ^ filter[3]) & (~filter[7]) & d0HiMask) == 0U);
    if (f1Match) return true;
    return (((idHi ^ filter[2]) & (~filter[6])) == 0U) &&
           (((idLo ^ filter[3]) & (~filter[7]) & 0xF0U) == 0U);
  }

  bool shouldDefer(uint16_t id, const uint8_t *data, uint8_t dlc, uint8_t btr0, uint8_t btr1) const {
    if (!accepts(id, data, dlc, btr0, btr1)) return false;
    const uint8_t encLen = static_cast<uint8_t>(3U + std::min<uint8_t>(8U, dlc));
    return rxCount >= 32U || (rxBytes + encLen) > 64U;
  }

  bool receive(uint16_t id, const uint8_t *data, uint8_t dlc, uint8_t btr0, uint8_t btr1) {
    const uint8_t n = std::min<uint8_t>(8U, dlc);
    if (!accepts(id, data, n, btr0, btr1)) return false;
    const uint8_t encLen = static_cast<uint8_t>(3U + n);
    if (rxCount >= 32U || (rxBytes + encLen) > 64U) {
      if ((regs[2] & 2U) == 0U) regs[3] |= regs[4] & 8U;
      regs[2] |= 2U;
      return false;
    }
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

struct TpuCountdown {
  uint64_t wallLastUs     = 0ULL;
  bool     hasWall        = false;
  uint64_t wallRemainder  = 0ULL;
  uint16_t wallDivider    = 0U;

  bool     uartService    = false;
  bool     uartHasRem     = false;
  uint64_t uartRemaining  = 0ULL;
  uint64_t uartHalfPeriod = 0ULL;
  uint64_t uartLastClock  = 0ULL;
  bool     uartIdlePrev   = false;

  void reset() { *this = TpuCountdown{}; }

  void uartHostService(uint8_t value) {
    if (((value >> 2U) & 3U) == 1U) uartService = true;
  }

  static uint16_t simWord(const std::array<uint8_t, 0x1000> &sim, uint16_t off) {
    return static_cast<uint16_t>((static_cast<uint16_t>(sim[off]) << 8U) | sim[off + 1U]);
  }
  static void simPut(std::array<uint8_t, 0x1000> &sim, uint16_t off, uint16_t v) {
    sim[off]      = static_cast<uint8_t>((v >> 8U) & 0xFFU);
    sim[off + 1U] = static_cast<uint8_t>(v & 0xFFU);
  }

  void advanceUart(std::array<uint8_t, 0x1000> &sim, uint64_t nowClock, bool idle) {
    const uint64_t elapsed = (nowClock >= uartLastClock) ? (nowClock - uartLastClock) : 0ULL;
    uartLastClock = nowClock;
    if ((simWord(sim, 0x0E00U) & 0x8000U) != 0U) return;
    if (((simWord(sim, 0x0E10U) >> 4U) & 15U) != 13U || ((simWord(sim, 0x0E1EU) >> 10U) & 3U) == 0U) {
      uartHasRem = false;
      return;
    }
    if (uartService || (idle && !uartIdlePrev)) {
      const uint16_t p0 = simWord(sim, 0x0F50U);
      const uint16_t p1 = simWord(sim, 0x0F52U);
      if ((p1 & 0x8000U) != 0U) {
        const uint64_t half  = std::max<uint64_t>(1ULL, p1 & 0x7FFFU);
        const uint64_t count = std::max<uint64_t>(1ULL, p0);
        uartHalfPeriod = half;
        uartRemaining  = count * 2ULL * half;
      } else {
        uartHalfPeriod = 0ULL;
        const uint64_t interval = (static_cast<uint64_t>(p0) << 16U) | p1;
        uartRemaining  = std::max<uint64_t>(1ULL, interval);
      }
      uartHasRem  = true;
      uartService = false;
      simPut(sim, 0x0F54U, idle ? 1U : 0U);
      simPut(sim, 0x0F56U, p0);
      simPut(sim, 0x0F58U, p1 & 0x8000U);
    } else if (idle && uartHasRem) {
      uartRemaining = (uartRemaining > elapsed) ? (uartRemaining - elapsed) : 0ULL;
      if (uartHalfPeriod != 0ULL) {
        const uint64_t halves = (uartRemaining + uartHalfPeriod - 1ULL) / uartHalfPeriod;
        simPut(sim, 0x0F58U, ((halves & 1ULL) == 0ULL) ? 0x8000U : 0U);
        simPut(sim, 0x0F56U, static_cast<uint16_t>((halves + 1ULL) / 2ULL));
      } else {
        simPut(sim, 0x0F56U, static_cast<uint16_t>(uartRemaining >> 16U));
      }
      if (uartRemaining == 0ULL) {
        uartHasRem = false;
        simPut(sim, 0x0F54U, 1U);
        simPut(sim, 0x0F56U, 0U);
        simPut(sim, 0x0F58U, 0x8000U);
        simPut(sim, OFF_CISR, simWord(sim, OFF_CISR) | 0x20U);
      }
    }
    uartIdlePrev = idle;
  }

  void advanceWall(std::array<uint8_t, 0x1000> &sim, uint64_t nowUs, bool serialInFlight, uint32_t virtualCyclesExecuted) {
    const uint16_t mcr     = simWord(sim, 0x0E00U);
    const uint16_t divider = static_cast<uint16_t>(((mcr & 0x40U) ? 4U : 32U) << ((mcr >> 13U) & 3U));
    if (!hasWall || nowUs < wallLastUs || wallDivider != divider) {
      wallLastUs    = nowUs;
      hasWall       = true;
      wallDivider   = divider;
      wallRemainder = 0ULL;
      return;
    }
    uint64_t dtUs = nowUs - wallLastUs;
    wallLastUs = nowUs;

    if (serialInFlight) {
      const uint64_t virtUs = std::max<uint64_t>(50ULL, (static_cast<uint64_t>(virtualCyclesExecuted) * 1000000ULL) / 16777216ULL);
      if (dtUs > virtUs) dtUs = virtUs;
    } else if (dtUs > 25000ULL) {
      dtUs = 25000ULL;
    }
    if ((mcr & 0x8000U) != 0U || dtUs == 0ULL) return;

    static constexpr uint64_t kSysHz = 16777216ULL;
    static constexpr uint64_t kTcr1  = 0x1062ULL;
    const uint64_t denom   = 1000000ULL * static_cast<uint64_t>(divider) * kTcr1;
    const uint64_t num     = dtUs * kSysHz + wallRemainder;
    const uint64_t elapsed = num / denom;
    wallRemainder          = num % denom;
    if (elapsed == 0ULL) return;

    uint16_t cisrMask = 0U;
    for (uint8_t ch = 0U; ch < 16U; ++ch) {
      const uint16_t cfsr  = static_cast<uint16_t>(0x0E12U - (ch / 4U) * 2U);
      const uint8_t  fn    = (simWord(sim, cfsr) >> ((ch % 4U) * 4U)) & 15U;
      const uint16_t cpr   = (ch < 8U) ? 0x0E1EU : 0x0E1CU;
      const uint16_t hsq   = (ch < 8U) ? 0x0E16U : 0x0E14U;
      const uint8_t  shift = static_cast<uint8_t>((ch % 8U) * 2U);
      const uint8_t  prio  = (simWord(sim, cpr) >> shift) & 3U;
      const uint8_t  seq   = (simWord(sim, hsq) >> shift) & 3U;
      if (fn != 15U || prio == 0U || (seq & 2U) == 0U) continue;

      const uint16_t base = static_cast<uint16_t>(0x0F00U + ch * 16U);
      simPut(sim, base, static_cast<uint16_t>(simWord(sim, base) + elapsed));
      for (uint8_t idx = 1U; idx <= 5U; ++idx) {
        const uint16_t off    = static_cast<uint16_t>(base + idx * 2U);
        const uint16_t before = simWord(sim, off);
        if (before != 0U) {
          const uint16_t after = (elapsed >= before) ? 0U : static_cast<uint16_t>(before - elapsed);
          simPut(sim, off, after);
          if (after == 0U && (seq & 1U) == 0U) {
            cisrMask |= static_cast<uint16_t>(1U << ch);
          }
        }
      }
    }
    if (cisrMask != 0U) {
      simPut(sim, OFF_CISR, simWord(sim, OFF_CISR) | cisrMask);
    }
  }
};

bool solveKeyFromLocalVault(uint16_t algo, uint16_t seed, uint16_t &outKey) {
  (void)gd_studio::sec_local::ensureLocalVaultReady(true, nullptr);
  return gd_studio::sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) &&
         (seed == 0U || outKey != 0U);
}

// ============================================================================
// Global VM Instance State (Bound to Musashi C Callbacks)
// ============================================================================
struct SharedVmState {
  bool                 allocated = false;
  std::vector<uint8_t> t2_flash;
  std::vector<uint8_t> t2_ram;
  std::vector<uint8_t> t2_eram;
  std::vector<uint8_t> t2_cs6;
  std::vector<uint8_t> t2_iram;
  std::vector<uint8_t> card_base_ram; // Preloaded 32 MB working card in x64 RAM (0 disk seek stalls!)
  std::array<uint8_t, 0x1000> t2_sim{};
  std::array<uint8_t, RTC_SIZE> t2_rtc{};
  std::array<uint8_t, 256> t2_attr_mem{};

  std::vector<uint8_t> candi_rom;
  std::vector<uint8_t> candi_ram;
  std::array<uint8_t, CANDI_INV_SIZE> candi_inv{};
  bool     candi_loaded      = false;
  bool     candi_active      = false;
  uint64_t candi_init_cycles = 0ULL;
  double   candi_fast_until_ms = 0.0;
  double   cur_clock_ms        = 0.0;

  std::vector<uint8_t> ctx_t2;
  std::vector<uint8_t> ctx_candi;
  uint8_t  active_cpu         = 0U;
  bool     in_cpu_execute     = false;
  bool     in_idle_long_slice = false;
  int      last_t2_irq        = 0;
  int      last_candi_irq     = 0;

  uint32_t pcmcia_bank            = 0U;
  bool     cfi_status             = false;
  bool     cfi_erase_armed        = false;
  bool     eprom_cfi_status       = false;
  bool     eprom_cfi_erase_armed  = false;
  bool     eprom_cfi_prog_armed   = false;
  bool     eprom_pending_valid    = false;
  uint32_t eprom_pending_addr     = 0U;
  uint8_t  eprom_pending_val      = 0U;
  bool     qspi_pending           = false;
  uint8_t  adc_channel            = 0U;
  bool     presence_announced     = false;
  bool     pit_pending            = false;
  uint32_t pit_cycle_accum        = 0U;
  uint64_t total_cycles           = 0ULL;
  uint64_t t2_insns_approx        = 0ULL;

  Sed1335          sed{};
  Uart16550        t2_uart{};
  TpuCountdown     tpu_countdown{};
  CandiPeripherals candi_periph{};
  Sja1000          candi_can[3]{};

  uint8_t  switch_rows[16]{};
  uint16_t switch_cols[8]{};
  bool     switch_cfg = false;

  // Keypad Queue
  std::mutex          key_mtx;
  std::deque<uint8_t> key_q;
  bool                key_active     = false;
  uint8_t             key_reg_val    = 0U;
  uint8_t             key_hold_count = 0U;
  double              key_latched_ms = 0.0;
  bool                key_irq        = false;

  // Copy-on-Write PCMCIA Card & In-Process Virtual TIS
  gunk_vtis::GunkTech2CowCard     cow_card;
  gunk_vtis::GunkVirtualTisEngine vtis;
  std::wstring                    work_bin_path;
  std::wstring                    cow_path;
  std::wstring                    boot256k_path;

  // External DongleSession (USB-C or WinRT BLE — nullptr = Zero-Dongle Couch-Boot Mode)
  std::atomic<gd_studio::DongleSession *> ext_session{nullptr};
  bool                                    dongle_buses_configured = false;

  std::mutex                  can_mtx;
  std::deque<CandiCanTxReq>   can_tx_q;
  std::deque<GunkRawCanFrame> can_rx_q[3];
  std::atomic<bool>           bus_poll_paused{false};

  std::atomic<uint32_t> u2c_frames{0U};
  std::atomic<uint32_t> c2u_bytes{0U};
  std::atomic<uint32_t> can_tx_cnt{0U};
  std::atomic<uint32_t> can_rx_cnt{0U};

  // Live P / I / K Dual-Color TX / RX Activity Timestamps (QPC ms)
  std::atomic<double> last_tx_ms[3]{{0.0}, {0.0}, {0.0}};
  std::atomic<double> last_rx_ms[3]{{0.0}, {0.0}, {0.0}};

  // Passive ISO-TP $1A 0x90 Live VIN Sniffer -> Zero-Click Auto-SAS
  uint16_t vin_sniff_rx_id = 0U;
  uint8_t  vin_sniff_stage = 0U;
  char     vin_sniff_buf[18]{};
  char     last_auto_sas_vin[18]{};

  bool              eprom_loaded = false;
  bool              card_loaded  = false;
  std::atomic<bool> running{false};
  std::atomic<bool> stop_thread{false};
  std::atomic<bool> worker_paused_ack{true};
  std::mutex        worker_step_mtx;
  std::thread       worker_thread;
  std::atomic<uint32_t> dbg_pc{0U};

  int          palette_idx = 1; // Default: Nordic Blue (matches authentic VFD/LCD contrast)
  std::mutex   ui_mtx;
  std::wstring status_line   = L"Internal Vault Ready \u2014 68EC020 Card Emulator";
  std::wstring overlay_toast;
  double       overlay_until_ms = 0.0;

  uint16_t simWord(uint16_t off) const {
    return TpuCountdown::simWord(t2_sim, off);
  }

  bool cardKeymapActive() const {
    return t2_ram.size() > (0x0CD0U + 0x0EU) && (t2_ram[0x0CD0U + 0x0EU] == 0x01U);
  }

  bool uartbConnected() const {
    return !switch_cfg || switch_cols[6] != 0U || switch_cols[7] != 0U;
  }

  void resetPeripherals() {
    t2_sim.fill(0U);
    t2_rtc.fill(0U);
    t2_attr_mem.fill(0xFFU);
    t2_sim[OFF_SPCR0]      = 0x00U;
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

    pcmcia_bank           = 0U;
    cfi_status            = false;
    cfi_erase_armed       = false;
    eprom_cfi_status      = false;
    eprom_cfi_erase_armed = false;
    eprom_cfi_prog_armed  = false;
    eprom_pending_valid   = false;
    qspi_pending          = false;
    adc_channel           = 0U;
    presence_announced    = false;
    pit_pending           = false;
    pit_cycle_accum       = 0U;
    total_cycles          = 0ULL;
    t2_insns_approx       = 0ULL;
    candi_active          = false;
    candi_fast_until_ms   = 0.0;
    cur_clock_ms          = gd_studio::qpcNowMs();
    in_cpu_execute        = false;
    in_idle_long_slice    = false;
    last_t2_irq           = 0;
    last_candi_irq        = 0;

    sed.reset();
    t2_uart.reset();
    tpu_countdown.reset();
    candi_periph.reset();
    for (auto &c : candi_can) c.reset();
    std::memset(switch_rows, 0, sizeof(switch_rows));
    std::memset(switch_cols, 0, sizeof(switch_cols));
    switch_cfg = false;

    {
      std::lock_guard<std::mutex> lk(key_mtx);
      key_q.clear();
      key_active = false;
      key_reg_val = 0U;
      key_hold_count = 0U;
      key_irq = false;
    }
    {
      std::lock_guard<std::mutex> lk(can_mtx);
      can_tx_q.clear();
      for (auto &rq : can_rx_q) rq.clear();
    }
    u2c_frames.store(0U);
    c2u_bytes.store(0U);
    can_tx_cnt.store(0U);
    can_rx_cnt.store(0U);
  }

  void latchNextKeyLocked(double nowMs) {
    if (!key_q.empty()) {
      key_reg_val    = key_q.front();
      key_q.pop_front();
      key_active     = true;
      key_hold_count = 6U;
      key_latched_ms = nowMs;
      key_irq        = true;
    } else {
      key_active     = false;
      key_reg_val    = 0U;
      key_hold_count = 0U;
      key_irq        = false;
    }
  }

  void pushKeyRaw(uint8_t code5) {
    if (total_cycles < 1500000ULL && eprom_loaded && total_cycles > 0ULL && !sed.isOnWelcomeSplash()) {
      // Ignore stray clicks during very early POST vector init
    }
    code5 &= 0x1FU;
    const uint8_t downB = static_cast<uint8_t>((code5 << 3U) | 0x04U);
    const uint8_t upB   = static_cast<uint8_t>(code5 << 3U);
    const double  nowMs = cur_clock_ms;
    std::lock_guard<std::mutex> lk(key_mtx);
    key_q.push_back(downB);
    key_q.push_back(upB);
    if (!key_active) latchNextKeyLocked(nowMs);
  }

  void updateKeypadTimeout(double nowMs) {
    std::lock_guard<std::mutex> lk(key_mtx);
    if (key_active && (nowMs - key_latched_ms) >= 2500.0) {
      key_irq = false;
      latchNextKeyLocked(nowMs);
    } else if (!key_active && !key_q.empty()) {
      latchNextKeyLocked(nowMs);
    }
  }

  uint8_t readKeypad() {
    std::lock_guard<std::mutex> lk(key_mtx);
    const uint8_t out = key_reg_val;
    if (key_active && key_hold_count > 0U) {
      if (--key_hold_count == 0U) {
        key_irq = false;
        latchNextKeyLocked(cur_clock_ms);
      }
    }
    return out;
  }

  bool decodeCandiBlob64k(const uint8_t *raw, size_t rawLen) {
    if (!raw || rawLen < 65544U) return false;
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
    const uint8_t *stored = raw + 8U;
    if (rdBe32(&stored[4]) != CANDI_ENTRY_PC || std::memcmp(&stored[0x48], kBusSubRomSig, 17U) != 0) {
      return false;
    }
    std::fill(candi_rom.begin(), candi_rom.end(), 0U);
    std::memcpy(candi_rom.data(), &raw[8], 512U);
    size_t pos = 520U, prevEnd = 512U;
    bool done = false;
    while (pos + 8U <= rawLen) {
      const uint32_t addr = rdLe32(&raw[pos]);
      const uint32_t len  = rdLe32(&raw[pos + 4U]);
      if ((addr == 0UL && len == 0UL) || (addr == 0xFFFFFFFFUL && len == 0xFFFFFFFFUL)) { done = true; break; }
      if (addr < CANDI_ROM_BASE || len == 0UL || len > 512UL) return false;
      const size_t off = static_cast<size_t>(addr - CANDI_ROM_BASE);
      if (off < prevEnd || (off + len) > CANDI_ROM_SIZE || (pos + 8U + len) > rawLen) return false;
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

  bool decodeCandiFromCard() {
    candi_loaded = false;
    if (!cow_card.isOpen() || cow_card.sizeBytes() < (0x000F0000UL + 65544UL)) return false;
    std::vector<uint8_t> raw(65544U);
    if (cow_card.readBytes(0x000F0000UL, raw.data(), raw.size()) && decodeCandiBlob64k(raw.data(), raw.size())) {
      return true;
    }
    const uint32_t maxOff = std::min<uint32_t>(cow_card.sizeBytes(), 0x00400000UL);
    for (uint32_t off = 0UL; (off + 65544UL) <= maxOff; off += 0x10000UL) {
      if (off == 0x000F0000UL) continue;
      if (cow_card.readBytes(off, raw.data(), raw.size()) && decodeCandiBlob64k(raw.data(), raw.size())) {
        return true;
      }
    }
    return false;
  }
} g_vm;

uint16_t cableAdcTransfer(uint8_t &ch, uint8_t mux, uint16_t cmd) {
  if (cmd == 0x0180U)      ch = mux & 15U;
  else if (cmd == 0x01C0U) ch = mux >> 4U;
  if (ch == 15U) return 0x0225U;
  if (ch == 13U) return 0x07FEU;
  return 0xFFFFU;
}

void qspiTransfer() {
  g_vm.qspi_pending = true;
  g_vm.t2_sim[OFF_SPSR] &= 0x7FU;

  const uint8_t endqp = g_vm.t2_sim[OFF_SPCR2] & 0x0FU;
  const uint8_t newqp = g_vm.t2_sim[OFF_SPCR2 + 1U] & 0x0FU;
  const bool    loopq = (g_vm.t2_sim[OFF_SPCR3] & 0x04U) != 0U;

  uint8_t qp = newqp;
  for (int guard = 0; guard < 16; ++guard) {
    const uint8_t slot  = qp & 0x0FU;
    const uint8_t cmd   = g_vm.t2_sim[0x0D40U + slot];
    const uint8_t tx_hi = g_vm.t2_sim[0x0D20U + slot * 2U];
    const uint8_t tx_lo = g_vm.t2_sim[0x0D20U + slot * 2U + 1U];

    if (loopq) {
      g_vm.t2_sim[0x0D00U + slot * 2U]      = tx_hi;
      g_vm.t2_sim[0x0D00U + slot * 2U + 1U] = tx_lo;
    } else {
      const uint8_t pcs = cmd & 0x0FU;
      if (pcs == 0x0EU || pcs == 0x0AU) {
        uint8_t rx_val = 0x00U;
        switch (slot) {
          case 5:  rx_val = 0xC0U; break;
          case 6:  rx_val = 0x90U; break;
          case 7:  rx_val = 0x20U; break;
          case 8:  rx_val = 0x48U; break;
          case 9:  rx_val = 0x0CU; break;
          case 11: rx_val = 0xA5U; break;
          default: rx_val = 0x00U; break;
        }
        g_vm.t2_sim[0x0D00U + slot * 2U]      = 0x00U;
        g_vm.t2_sim[0x0D00U + slot * 2U + 1U] = rx_val;
      } else if ((pcs & 0x0EU) == 2U && g_vm.candi_loaded) {
        const uint16_t cmd16 = static_cast<uint16_t>((static_cast<uint16_t>(tx_hi) << 8U) | tx_lo);
        const uint16_t rx16  = cableAdcTransfer(g_vm.adc_channel, g_vm.t2_cs6[0], cmd16);
        g_vm.t2_sim[0x0D00U + slot * 2U]      = static_cast<uint8_t>(rx16 >> 8U);
        g_vm.t2_sim[0x0D00U + slot * 2U + 1U] = static_cast<uint8_t>(rx16 & 0xFFU);
      } else {
        g_vm.t2_sim[0x0D00U + slot * 2U]      = tx_hi;
        g_vm.t2_sim[0x0D00U + slot * 2U + 1U] = tx_lo;
      }
    }
    if (qp == endqp) break;
    qp = (qp + 1U) & 0x0FU;
  }

  g_vm.t2_sim[OFF_SPSR]   = endqp & 0x0FU;
  g_vm.qspi_pending       = true;
  g_vm.t2_sim[OFF_SPCR1] &= 0x7FU;
}

void writeEpromWord(uint32_t addr, uint8_t hi, uint8_t lo) {
  const uint16_t word = static_cast<uint16_t>((static_cast<uint16_t>(hi) << 8U) | lo);
  if (g_vm.eprom_cfi_prog_armed) {
    g_vm.eprom_cfi_prog_armed = false;
    g_vm.eprom_cfi_status     = true;
    if (addr >= 0x8018UL && (addr + 1UL) < FLASH_SIZE) {
      g_vm.t2_flash[addr]      = hi;
      g_vm.t2_flash[addr + 1U] = lo;
    }
    return;
  }
  switch (word) {
    case 0x5050U: g_vm.eprom_cfi_status = false; break;
    case 0x2020U: g_vm.eprom_cfi_erase_armed = true; break;
    case 0xD0D0U:
      if (g_vm.eprom_cfi_erase_armed) {
        g_vm.eprom_cfi_erase_armed = false;
        g_vm.eprom_cfi_status      = true;
        const uint32_t blk = addr & ~0xFFFFUL;
        const uint32_t st  = (blk > 0x8018UL) ? blk : 0x8018UL;
        uint32_t en        = blk + 0x10000UL;
        if (en > FLASH_SIZE) en = FLASH_SIZE;
        if (st < en) std::memset(g_vm.t2_flash.data() + st, 0xFF, en - st);
      }
      break;
    case 0x4040U:
    case 0x1010U: g_vm.eprom_cfi_prog_armed = true; break;
    case 0x7070U: g_vm.eprom_cfi_status     = true; break;
    case 0xFFFFU: g_vm.eprom_cfi_status     = false; break;
    default: break;
  }
}

void writeEpromByte(uint32_t addr, uint8_t val) {
  if (g_vm.eprom_pending_valid) {
    g_vm.eprom_pending_valid = false;
    if ((g_vm.eprom_pending_addr + 1U) == addr && (g_vm.eprom_pending_addr & 1U) == 0U) {
      writeEpromWord(g_vm.eprom_pending_addr, g_vm.eprom_pending_val, val);
      return;
    }
    writeEpromWord(g_vm.eprom_pending_addr & ~1UL, g_vm.eprom_pending_val, g_vm.eprom_pending_val);
  }
  if ((addr & 1U) == 0U) {
    g_vm.eprom_pending_valid = true;
    g_vm.eprom_pending_addr  = addr;
    g_vm.eprom_pending_val   = val;
  } else {
    writeEpromWord(addr & ~1UL, val, val);
  }
}

bool tpuInterrupt(uint8_t &outLevel, uint32_t &outVec) {
  const uint16_t pending = g_vm.simWord(OFF_CIER) & g_vm.simWord(OFF_CISR);
  const uint8_t  level   = static_cast<uint8_t>((g_vm.simWord(OFF_TICR) >> 8U) & 7U);
  if (pending == 0U || level == 0U) return false;
  for (uint8_t ch = 0U; ch < 16U; ++ch) {
    const uint16_t cpr  = (ch < 8U) ? 0x0E1EU : 0x0E1CU;
    const uint8_t  prio = (g_vm.simWord(cpr) >> ((ch % 8U) * 2U)) & 3U;
    if ((pending & (1U << ch)) != 0U && prio != 0U) {
      outLevel = level;
      outVec   = static_cast<uint32_t>((g_vm.simWord(OFF_TICR) & 0xF0U) | ch);
      return true;
    }
  }
  return false;
}

bool candiCanIrq(uint8_t &outLvl, uint32_t &outVec) {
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

int computeT2Irq() {
  int maxLvl = 0;
  if (g_vm.pit_pending) {
    const uint16_t picr = g_vm.simWord(OFF_PICR);
    maxLvl = std::max(maxLvl, static_cast<int>((picr >> 8U) & 7U));
  }
  if (g_vm.candi_loaded) {
    uint8_t tpuLvl = 0U;
    uint32_t tpuVec = 0U;
    if (tpuInterrupt(tpuLvl, tpuVec)) {
      maxLvl = std::max(maxLvl, static_cast<int>(tpuLvl));
    }
  }
  if (g_vm.t2_uart.irq()) maxLvl = std::max(maxLvl, 5);
  if (g_vm.key_irq && maxLvl < 1) maxLvl = 1;
  return maxLvl;
}

void syncT2Irq() {
  const int lvl = computeT2Irq();
  m68k_set_irq(lvl);
  if (g_vm.in_cpu_execute && g_vm.active_cpu == 0U && lvl > g_vm.last_t2_irq && m68k_cycles_remaining() > 0) {
    m68k_end_timeslice();
  }
  g_vm.last_t2_irq = lvl;
}

int computeCandiIrq() {
  uint8_t lvl = 0U, canLvl = 0U;
  uint32_t vec = 0U, canVec = 0U;
  g_vm.candi_periph.interrupt(lvl, vec);
  if (candiCanIrq(canLvl, canVec) && canLvl > lvl) lvl = canLvl;
  return static_cast<int>(lvl);
}

void syncCandiIrq() {
  const int lvl = computeCandiIrq();
  m68k_set_irq(lvl);
  if (g_vm.in_cpu_execute && g_vm.active_cpu == 1U && lvl > g_vm.last_candi_irq && m68k_cycles_remaining() > 0) {
    m68k_end_timeslice();
  }
  g_vm.last_candi_irq = lvl;
}

bool isLcdAddr(uint32_t a, bool &isCmd) {
  if (a >= 0x00700000UL && a < 0x00700800UL) { isCmd = (a & 2U) != 0U; return true; }
  if (a >= 0x00400800UL && a < 0x00401800UL) return false;
  if (a >= 0x00400000UL && a < 0x00400800UL) { isCmd = (a & 1U) != 0U; return true; }
  return false;
}

bool isSimAddr(uint32_t a, uint16_t &off) {
  if ((a >= SIM7 && a < SIM7 + 0x1000UL) || a >= SIM_HI) {
    off = static_cast<uint16_t>(a & SIM_MASK);
    return true;
  }
  return false;
}

void writeSwitchMatrix(uint32_t address, uint8_t value) {
  g_vm.switch_cfg = true;
  const size_t row = (address >> 1U) & 15U;
  const size_t col = (address >> 5U) & 7U;
  if ((value & 3U) == 3U) {
    std::memset(g_vm.switch_rows, 0, sizeof(g_vm.switch_rows));
    std::memset(g_vm.switch_cols, 0, sizeof(g_vm.switch_cols));
  } else if ((value & 1U) != 0U) {
    g_vm.switch_rows[row] |= static_cast<uint8_t>(1U << col);
    g_vm.switch_cols[col] |= static_cast<uint16_t>(1U << row);
  } else {
    g_vm.switch_rows[row] &= static_cast<uint8_t>(~(1U << col));
    g_vm.switch_cols[col] &= static_cast<uint16_t>(~(1U << row));
  }
}

inline bool pbusFrameForDiag(uint16_t id) {
  return id >= 0x500U || id <= 0x10FU || (id >= 0x240U && id <= 0x25FU);
}

} // namespace

// ============================================================================
// Musashi C Memory & Interrupt Callbacks
// ============================================================================
extern "C" {

int gunk68k_int_ack(int int_level) {
  if (g_vm.active_cpu == 1U) {
    uint8_t canLvl = 0U; uint32_t canVec = 0xFFFFFFFFUL;
    if (candiCanIrq(canLvl, canVec) && static_cast<int>(canLvl) == int_level) {
      syncCandiIrq();
      return static_cast<int>(canVec);
    }
    const uint32_t vec = g_vm.candi_periph.acknowledge(static_cast<uint8_t>(int_level));
    syncCandiIrq();
    return (vec != 0xFFFFFFFFUL) ? static_cast<int>(vec) : M68K_INT_ACK_SPURIOUS;
  }

  if (int_level == 5 && g_vm.t2_uart.irq()) {
    syncT2Irq();
    return 0x1D;
  }
  if (g_vm.candi_loaded) {
    uint8_t tpuLvl = 0U;
    uint32_t tpuVec = 0U;
    if (tpuInterrupt(tpuLvl, tpuVec) && static_cast<int>(tpuLvl) == int_level) {
      syncT2Irq();
      return static_cast<int>(tpuVec);
    }
  }
  const uint16_t picr = g_vm.simWord(OFF_PICR);
  if (g_vm.pit_pending && int_level == static_cast<int>((picr >> 8U) & 7U)) {
    g_vm.pit_pending = false;
    syncT2Irq();
    return static_cast<int>(picr & 0xFFU);
  }
  if (int_level == 1 && g_vm.key_irq) {
    syncT2Irq();
    return M68K_INT_ACK_AUTOVECTOR;
  }
  syncT2Irq();
  return M68K_INT_ACK_SPURIOUS;
}

unsigned int m68k_read_memory_8(unsigned int address) {
  const uint32_t a = address & A24;
  if (g_vm.active_cpu == 1U) {
    if (a >= 0x200000UL && a < 0x203000UL) {
      const uint32_t off = a - 0x200000UL;
      if ((off & 0xFFFUL) < 128UL) {
        const uint8_t v = g_vm.candi_can[off >> 12U].read(static_cast<uint8_t>(off & 0x7FUL));
        syncCandiIrq();
        return v;
      }
    }
    if (a >= 0xFFF900UL && a <= 0xFFFFFFUL) {
      const uint8_t v = g_vm.candi_periph.read8(a);
      syncCandiIrq();
      return v;
    }
    if (a >= CANDI_INV_BASE && a < CANDI_INV_BASE + CANDI_INV_SIZE) return g_vm.candi_inv[a - CANDI_INV_BASE];
    if (a >= CANDI_ROM_BASE && a < CANDI_ROM_BASE + CANDI_ROM_SIZE) return g_vm.candi_rom[a - CANDI_ROM_BASE];
    if (a >= CANDI_RAM_BASE && a < CANDI_RAM_BASE + CANDI_RAM_SIZE) return g_vm.candi_ram[a - CANDI_RAM_BASE];
    return 0U;
  }

  if (a >= RAM_BASE && a < RAM_BASE + RAM_SIZE) return g_vm.t2_ram[a - RAM_BASE];
  if (a < FLASH_SIZE) {
    if (g_vm.eprom_cfi_status && (a < 2U || a == 0x8000U || a == 0x8001U)) return 0x80U;
    return g_vm.t2_flash[a];
  }
  if (a >= CARD_BASE && a < CARD_BASE + CARD_WIN) {
    const uint32_t winOff = a - CARD_BASE;
    if ((g_vm.pcmcia_bank & 3U) == 0U) return g_vm.t2_attr_mem[winOff & 0xFFU];
    if (g_vm.cfi_status) return 0x80U;
    const uint32_t cardOff = (((g_vm.pcmcia_bank >> 2U) & 0x1FU) * BANK_SIZE) + winOff;
    return g_vm.cow_card.isOpen() ? g_vm.cow_card.readPcmciaWindowByte(cardOff) : 0xFFU;
  }
  if (a >= ERAM_BASE && a < ERAM_BASE + ERAM_SIZE) return g_vm.t2_eram[a - ERAM_BASE];
  if (a >= 0x00400800UL && a < 0x00400810UL) {
    const uint8_t v = g_vm.t2_uart.read(a);
    syncT2Irq();
    return v;
  }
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
    if (simOff == OFF_SCSR) return 0xC1U;
    if (simOff == OFF_SCSR + 1U) {
      const uint8_t rdrf = g_vm.vtis.hasSerialRxForTech2() ? 0x40U : 0x00U;
      return static_cast<uint8_t>((g_vm.t2_sim[OFF_SCSR + 1U] & 0x3FU) | 0x80U | rdrf);
    }
    if (simOff == OFF_SCDR) return 0x00U;
    if (simOff == OFF_SCDR + 1U) {
      uint8_t rxB = 0U;
      return g_vm.vtis.popSerialRxForTech2(rxB) ? rxB : g_vm.t2_sim[OFF_SCDR + 1U];
    }
    if (simOff == OFF_SPSR) {
      if (g_vm.qspi_pending) {
        g_vm.qspi_pending = false;
        g_vm.t2_sim[OFF_SPSR] |= 0x80U;
      }
      return g_vm.t2_sim[OFF_SPSR];
    }
    if (g_vm.candi_loaded && (g_vm.candi_active || g_vm.cardKeymapActive())) {
      if (simOff == 0x0E00U) return static_cast<uint8_t>(g_vm.t2_sim[0x0E00U] | 0x04U);
      if (simOff == 0x0FF2U) {
        g_vm.t2_sim[0x0FF2U] |= 0x80U;
        return g_vm.t2_sim[0x0FF2U];
      }
    }
    return g_vm.t2_sim[simOff];
  }
  return 0xFFU;
}

unsigned int m68k_read_memory_16(unsigned int address) {
  const uint32_t a = address & A24;
  if (g_vm.active_cpu == 0U && a >= 0x00401000UL && a < 0x00401800UL) return 0x0000U;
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
        syncCandiIrq();
      }
      return;
    }
    if (a == 0xFFFC0FUL) {
      g_vm.candi_periph.transmit(v);
      syncCandiIrq();
      return;
    }
    if (a >= CANDI_RAM_BASE && a < CANDI_RAM_BASE + CANDI_RAM_SIZE) { g_vm.candi_ram[a - CANDI_RAM_BASE] = v; return; }
    if (a >= 0xFFF900UL && a <= 0xFFFFFFUL) {
      g_vm.candi_periph.write8(a, v);
      syncCandiIrq();
      return;
    }
    return;
  }

  if (a >= RAM_BASE && a < RAM_BASE + RAM_SIZE) { g_vm.t2_ram[a - RAM_BASE] = v; return; }
  if (a >= ERAM_BASE && a < ERAM_BASE + ERAM_SIZE) { g_vm.t2_eram[a - ERAM_BASE] = v; return; }
  if (a >= 0x00400800UL && a < 0x00400810UL) {
    if (g_vm.t2_uart.isThrWrite(a) && !g_vm.uartbConnected()) return;
    if (g_vm.candi_loaded && g_vm.uartbConnected() && g_vm.t2_uart.needsProcessor(a, v)) {
      g_vm.candi_fast_until_ms = g_vm.cur_clock_ms + 300.0;
      if (!g_vm.candi_active || g_vm.in_idle_long_slice) {
        g_vm.candi_active = true;
        if (g_vm.in_cpu_execute && m68k_cycles_remaining() > 0) m68k_end_timeslice();
      }
    }
    uint8_t frame[1024];
    size_t frameLen = 0U;
    if (g_vm.t2_uart.write(a, v, frame, sizeof(frame), frameLen) && g_vm.uartbConnected() && g_vm.candi_loaded) {
      if (g_vm.candi_periph.serial.queueFrame(frame, frameLen)) {
        g_vm.u2c_frames.fetch_add(1U);
      }
    }
    syncT2Irq();
    return;
  }
  if (a >= 0x00401000UL && a < 0x00401800UL) {
    writeSwitchMatrix(a, v);
    return;
  }
  bool isCmd = false;
  if (isLcdAddr(a, isCmd)) {
    if (isCmd) g_vm.sed.writeCmd(v);
    else       g_vm.sed.writeData(v);
    return;
  }
  if (a < FLASH_SIZE) {
    if (a < 2U || a >= 0x8000UL) writeEpromByte(a, v);
    return;
  }
  if (a >= CARD_BASE && a < CARD_BASE + CARD_WIN) {
    if ((g_vm.pcmcia_bank & 3U) != 0U && g_vm.cow_card.isOpen()) {
      const uint32_t cardOff = (((g_vm.pcmcia_bank >> 2U) & 0x1FU) * BANK_SIZE) + (a - CARD_BASE);
      if (cardOff >= 0x00F00000UL && cardOff < 0x01000000UL) {
        g_vm.cow_card.writeCfiFlashByte(cardOff, v);
        return;
      }
    }
    if (v == 0x50U)      g_vm.cfi_status = false;
    else if (v == 0x20U) g_vm.cfi_erase_armed = true;
    else if (v == 0xD0U && g_vm.cfi_erase_armed) { g_vm.cfi_erase_armed = false; g_vm.cfi_status = true; }
    else if (v == 0x70U) g_vm.cfi_status = true;
    else if (v == 0xFFU) g_vm.cfi_status = false;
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
    if (simOff == 0x0E20U || simOff == 0x0E21U) g_vm.t2_sim[simOff] &= v;
    else                                         g_vm.t2_sim[simOff]  = v;

    if (simOff == OFF_SCDR + 1U) {
      g_vm.vtis.feedTech2SerialTxByte(v);
    }
    if (g_vm.candi_loaded && (g_vm.candi_active || g_vm.cardKeymapActive())) {
      if (simOff == 0x0FF2U) g_vm.t2_sim[0x0FF2U] |= 0x80U;
      if (simOff == OFF_CIER) {
        if ((g_vm.t2_sim[OFF_CIER] & 0x80U) == 0U) {
          g_vm.presence_announced = false;
        } else if (!g_vm.presence_announced) {
          g_vm.t2_sim[0x0FF2U] |= 0x80U;
          g_vm.t2_sim[OFF_CISR] |= 0x80U;
          g_vm.presence_announced  = true;
          g_vm.candi_fast_until_ms = g_vm.cur_clock_ms + 500.0;
          if (!g_vm.candi_active || g_vm.in_idle_long_slice) {
            g_vm.candi_active = true;
            if (g_vm.in_cpu_execute && m68k_cycles_remaining() > 0) m68k_end_timeslice();
          }
        }
      }
      if (simOff == OFF_HSRR0 && ((v & 3U) == 1U || (v & 0xC0U) != 0U)) {
        g_vm.candi_fast_until_ms = g_vm.cur_clock_ms + 500.0;
        g_vm.presence_announced  = false;
        g_vm.t2_sim[0x0FF2U]     = 0xFFU;
        g_vm.t2_sim[0x0FF3U]     = 0xFFU;
        if ((g_vm.t2_sim[OFF_CIER] & 0x80U) != 0U) {
          g_vm.t2_sim[OFF_CISR]  |= 0x80U;
          g_vm.presence_announced = true;
        }
        if (!g_vm.candi_active || g_vm.in_idle_long_slice) {
          g_vm.candi_active = true;
          if (g_vm.in_cpu_execute && m68k_cycles_remaining() > 0) m68k_end_timeslice();
        }
      }
    }
    if (simOff == OFF_HSRR1 && g_vm.candi_loaded) {
      g_vm.tpu_countdown.uartHostService(v);
      g_vm.candi_fast_until_ms = g_vm.cur_clock_ms + 300.0;
      if (g_vm.in_idle_long_slice && g_vm.in_cpu_execute && m68k_cycles_remaining() > 0) {
        m68k_end_timeslice();
      }
    }
    if (simOff >= OFF_HSRR0 && simOff <= OFF_HSRR1 + 1U) g_vm.t2_sim[simOff] = 0U;
    if (simOff == OFF_SPCR1 && (v & 0x80U) != 0U) qspiTransfer();
    syncT2Irq();
  }
}

void m68k_write_memory_16(unsigned int address, unsigned int value) {
  const uint32_t a = address & A24;
  if (g_vm.active_cpu == 0U && a >= 0x00401000UL && a < 0x00401800UL) {
    if ((a & 1U) == 0U) writeSwitchMatrix(a, static_cast<uint8_t>(value & 0xFFU));
    return;
  }
  if (g_vm.active_cpu == 0U && a >= CARD_BASE && a <= CARD_BASE + CARD_WIN - 2U &&
      (a & 1U) == 0U && (g_vm.pcmcia_bank & 3U) != 0U && g_vm.cow_card.isOpen()) {
    const uint32_t cardOff = (((g_vm.pcmcia_bank >> 2U) & 0x1FU) * BANK_SIZE) + (a - CARD_BASE);
    if (cardOff >= 0x00F00000UL && cardOff <= 0x01000000UL - 2U) {
      g_vm.cow_card.writeCfiFlashWord(cardOff, static_cast<uint16_t>(value & 0xFFFFU));
      return;
    }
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

void setStatusLineSafe(const std::wstring &s) {
  std::lock_guard<std::mutex> lk(g_vm.ui_mtx);
  g_vm.status_line = s;
}

void coldResetCpusLocked() {
  g_vm.resetPeripherals();

  // 1. Cold-init Virtual Dual-CAN Co-Processor CPU 1 (800k MC68331 cycles before MC68332 starts)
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
    m68k_set_reg(M68K_REG_VBR, 0x00000000UL);
    uint64_t initCyc = 0ULL;
    for (int i = 0; i < 200; ++i) {
      g_vm.candi_periph.advance(initCyc);
      m68k_set_irq(computeCandiIrq());
      initCyc += static_cast<uint64_t>(std::max(1, m68k_execute(4000)));
    }
    g_vm.candi_periph.advance(initCyc);
    g_vm.candi_init_cycles = initCyc;
    m68k_get_context(g_vm.ctx_candi.data());
  }

  // 2. Cold-reset Main MC68332 CPU 0
  g_vm.active_cpu = 0U;
  std::fill(g_vm.ctx_t2.begin(), g_vm.ctx_t2.end(), 0U);
  m68k_set_context(g_vm.ctx_t2.data());
  m68k_init();
  m68k_set_int_ack_callback(gunk68k_int_ack);
  m68k_set_cpu_type(M68K_CPU_TYPE_68EC020);
  m68k_pulse_reset();
  g_vm.dbg_pc.store(m68k_get_reg(nullptr, M68K_REG_PC));
  m68k_get_context(g_vm.ctx_t2.data());
}

void pumpCandiSerialSlice(bool candiBusy, uint64_t &candiCycles) {
  if (!g_vm.candi_loaded) return;
  g_vm.active_cpu = 1U;
  m68k_set_context(g_vm.ctx_candi.data());

  uint64_t budget = candiBusy ? 1920ULL : 1280ULL;
  if (g_vm.candi_can[0].rxCount > 0U || g_vm.candi_can[2].rxCount > 0U) {
    budget = 2560ULL;
  }
  while (budget > 0ULL) {
    const int slice = (budget > 640ULL) ? 640 : static_cast<int>(budget);
    g_vm.candi_periph.advance(candiCycles);
    m68k_set_irq(computeCandiIrq());
    g_vm.in_cpu_execute = true;
    const int ran = m68k_execute(slice);
    g_vm.in_cpu_execute = false;
    const uint64_t step = (ran > 0) ? static_cast<uint64_t>(ran) : static_cast<uint64_t>(slice);
    candiCycles += step;
    budget = (budget > step) ? (budget - step) : 0ULL;
  }

  g_vm.candi_periph.advance(candiCycles);
  m68k_get_context(g_vm.ctx_candi.data());

  if (!g_vm.candi_periph.serial.events.empty()) {
    g_vm.candi_fast_until_ms = g_vm.cur_clock_ms + 300.0;
    const bool wasEmpty = g_vm.t2_uart.rx.empty();
    bool pushedByte = false;
    uint16_t ev = 0U;
    while (!g_vm.t2_uart.rx.full() && g_vm.candi_periph.serial.events.pop(ev)) {
      if (ev != BREAK_MARKER) {
        pushedByte = true;
        g_vm.c2u_bytes.fetch_add(1U);
      }
      g_vm.t2_uart.rx.push(ev);
    }
    if (wasEmpty) g_vm.t2_uart.lineAck = false;
    if (pushedByte) g_vm.t2_uart.activity = false;
  }
}

void serviceCandiCanQueues() {
  std::deque<CandiCanTxReq> pendingToHw;
  {
    std::lock_guard<std::mutex> lk(g_vm.can_mtx);
    for (uint8_t c = 0U; c < 3U; c += 2U) {
      const uint8_t btr0 = (c == 0U) ? 0xC1U : 0xDDU;
      uint8_t acceptedCnt = 0U;
      while (!g_vm.can_rx_q[c].empty()) {
        const GunkRawCanFrame &rf = g_vm.can_rx_q[c].front();
        const uint16_t id11 = static_cast<uint16_t>(rf.can_id & 0x7FFUL);
        if (!g_vm.candi_can[c].accepts(id11, rf.data, rf.dlc, btr0, 0x36U)) {
          g_vm.can_rx_q[c].pop_front();
          continue;
        }
        if (acceptedCnt >= 3U) break;
        if (g_vm.candi_can[c].shouldDefer(id11, rf.data, rf.dlc, btr0, 0x36U)) break;
        g_vm.candi_can[c].receive(id11, rf.data, rf.dlc, btr0, 0x36U);
        g_vm.can_rx_q[c].pop_front();
        ++acceptedCnt;
      }
    }

    for (uint8_t c = 0U; c < 3U; ++c) {
      CandiCanTxReq tx{};
      if (g_vm.candi_can[c].takeTransmission(c, tx)) {
        if (c == 1U) {
          g_vm.candi_can[1].complete(tx.ticket, true);
        } else {
          pendingToHw.push_back(tx);
        }
      }
    }
  }

  gd_studio::DongleSession *sess = g_vm.ext_session.load();
  const bool sessLive = (sess != nullptr) && sess->isConnected() && !g_vm.bus_poll_paused.load();
  if (sessLive && !g_vm.dongle_buses_configured) {
    (void)sess->configureCanBus(0U, 500000UL, true, false, true);
    (void)sess->setSwcanMode(1U, false, 5U, 150U, 0x100U);
    (void)sess->configureCanBus(1U, 33333UL, true, false, true);
    g_vm.dongle_buses_configured = true;
  } else if (!sessLive) {
    g_vm.dongle_buses_configured = false;
  }

  while (!pendingToHw.empty()) {
    const CandiCanTxReq tx = pendingToHw.front();
    pendingToHw.pop_front();
    const uint8_t bus = (tx.controller == 2U) ? 1U : 0U;
    g_vm.last_tx_ms[bus].store(gd_studio::qpcNowMs());
    g_vm.can_tx_cnt.fetch_add(1U);

    bool txAckOk = false;
    if (sessLive) {
      GunkHelloInfoRsp hi{};
      GunkDongTelemetryRsp ti{};
      GdLedConfig lc{};
      GdBleConfig bc{};
      GdAutonomousConfig ac{};
      sess->getSnapshot(hi, ti, lc, bc, ac, nullptr);
      if (bus == 1U && tx.hvWake && ti.vbat_mv >= 7500U) {
        (void)sess->setSwcanMode(1U, true, 5U, 150U, tx.canId);
      }
      const bool sent = sess->sendRawCan(bus, tx.canId, tx.data, tx.dlc, false);
      // Off-Car 0V bench vs On-Car 12V OBD: without vehicle CAN bus termination/ACK (<7.5V),
      // return SR.TCS=0 (clean no-bus-ACK timeout) so the 32 MB card OS never stalls and
      // immediately displays its authentic No Communication / I-Bus screen!
      txAckOk = sent && (ti.vbat_mv >= 7500U);
    } else {
      // Zero-Dongle Couch-Boot Mode: Virtual Bus Co-Processor stays active in software and
      // reports clean bus-RX/no-ACK timeout (txOk=false) so the card never asks to attach an interface!
      txAckOk = false;
    }
    g_vm.candi_can[tx.controller].complete(tx.ticket, txAckOk);
  }
}

void stepDualCpuIteration(uint64_t &candiCycles, uint64_t nowWallUs, double nowWallMs) {
  g_vm.cur_clock_ms = nowWallMs;
  if (!g_vm.candi_active) {
    g_vm.active_cpu = 0U;
    m68k_set_context(g_vm.ctx_t2.data());
    syncT2Irq();
    g_vm.in_cpu_execute = true;
    const int executed = m68k_execute(24000);
    g_vm.in_cpu_execute = false;
    const uint32_t execPos = (executed > 0) ? static_cast<uint32_t>(executed) : 1024U;
    g_vm.total_cycles    += execPos;
    g_vm.t2_insns_approx += std::max<uint32_t>(1U, execPos / 8U);
    g_vm.dbg_pc.store(m68k_get_reg(nullptr, M68K_REG_PC));

    const uint16_t pitr = g_vm.simWord(OFF_PITR);
    if (pitr > 0U) {
      g_vm.pit_cycle_accum += execPos;
      if (g_vm.pit_cycle_accum >= 60000UL) {
        g_vm.pit_cycle_accum -= 60000UL;
        g_vm.pit_pending = true;
      }
    } else {
      g_vm.pit_pending     = false;
      g_vm.pit_cycle_accum = 0U;
    }

    syncT2Irq();
    m68k_get_context(g_vm.ctx_t2.data());
    g_vm.updateKeypadTimeout(nowWallMs);

    if (g_vm.candi_loaded && (g_vm.candi_active || g_vm.cardKeymapActive() || g_vm.sed.isOnWelcomeSplash())) {
      g_vm.candi_active = true;
    }
    return;
  }

  const bool candiBusy =
      !g_vm.candi_periph.serial.input.empty() ||
      !g_vm.candi_periph.serial.events.empty() ||
      g_vm.candi_periph.serial.txBusy ||
      g_vm.candi_periph.serial.pendingBrk ||
      (g_vm.t2_uart.txLen > 0U) ||
      !g_vm.t2_uart.rx.empty() ||
      g_vm.candi_can[0].hasPending || (g_vm.candi_can[0].rxCount > 0U) ||
      g_vm.candi_can[2].hasPending || (g_vm.candi_can[2].rxCount > 0U);
  const bool fastLockstep = candiBusy || (nowWallMs < g_vm.candi_fast_until_ms);
  const int  subCount     = fastLockstep ? 8 : 1;
  const int  sliceCycles  = fastLockstep ? 2048 : 16384;

  for (int sub = 0; sub < subCount; ++sub) {
    g_vm.active_cpu = 0U;
    m68k_set_context(g_vm.ctx_t2.data());

    if ((g_vm.t2_sim[OFF_CIER] & 0x80U) == 0U) {
      g_vm.presence_announced = false;
    }
    g_vm.t2_sim[0x0FF2U] |= 0x80U;
    if (!g_vm.presence_announced && (g_vm.t2_sim[OFF_CIER] & 0x80U) != 0U) {
      g_vm.t2_sim[OFF_CISR] |= 0x80U;
      g_vm.presence_announced = true;
    }

    syncT2Irq();
    g_vm.in_cpu_execute     = true;
    g_vm.in_idle_long_slice = !fastLockstep;
    const int executed      = m68k_execute(sliceCycles);
    g_vm.in_idle_long_slice = false;
    g_vm.in_cpu_execute     = false;
    const uint32_t execPos  = (executed > 0) ? static_cast<uint32_t>(executed) : 512U;
    g_vm.total_cycles      += execPos;
    g_vm.t2_insns_approx   += std::max<uint32_t>(1U, execPos / 8U);

    const uint16_t pitr = g_vm.simWord(OFF_PITR);
    if (pitr > 0U) {
      g_vm.pit_cycle_accum += execPos;
      if (g_vm.pit_cycle_accum >= 60000UL) {
        g_vm.pit_cycle_accum -= 60000UL;
        g_vm.pit_pending = true;
      }
    } else {
      g_vm.pit_pending     = false;
      g_vm.pit_cycle_accum = 0U;
    }

    g_vm.tpu_countdown.advanceUart(g_vm.t2_sim, g_vm.t2_insns_approx, g_vm.t2_uart.receiveIdle());
    const bool serialInFlight =
        !g_vm.candi_periph.serial.input.empty() ||
        !g_vm.candi_periph.serial.events.empty() ||
        g_vm.candi_periph.serial.txBusy ||
        (g_vm.t2_uart.txLen > 0U) ||
        !g_vm.t2_uart.rx.empty();
    if (g_vm.cardKeymapActive()) {
      g_vm.tpu_countdown.advanceWall(g_vm.t2_sim, nowWallUs, serialInFlight, execPos);
    }

    if (sub == (subCount - 1)) {
      g_vm.dbg_pc.store(m68k_get_reg(nullptr, M68K_REG_PC));
    }
    m68k_get_context(g_vm.ctx_t2.data());

    serviceCandiCanQueues();
    pumpCandiSerialSlice(fastLockstep || serialInFlight, candiCycles);
  }
  g_vm.updateKeypadTimeout(nowWallMs);
}

void interactiveWorkerLoop() {
  uint64_t candiCycles = g_vm.candi_init_cycles;
  uint64_t lastResetGen = 0ULL;

  while (!g_vm.stop_thread.load()) {
    if (!g_vm.running.load() || !g_vm.eprom_loaded || !g_vm.card_loaded) {
      g_vm.worker_paused_ack.store(true);
      std::this_thread::sleep_for(std::chrono::milliseconds(8));
      candiCycles = g_vm.candi_init_cycles;
      continue;
    }
    g_vm.worker_paused_ack.store(false);
    (void)lastResetGen;

    {
      std::lock_guard<std::mutex> stepLk(g_vm.worker_step_mtx);
      // Target ~16.78 MHz real MC68332 clock (~280k cycles per 16 ms frame; run ~140k per 4 ms tick)
      for (int burst = 0; burst < 6 && g_vm.running.load(); ++burst) {
        const double nowMs   = gd_studio::qpcNowMs();
        const uint64_t nowUs = static_cast<uint64_t>(nowMs * 1000.0);
        stepDualCpuIteration(candiCycles, nowUs, nowMs);
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  g_vm.worker_paused_ack.store(true);
}

void pauseWorkerAndWait() {
  g_vm.running.store(false);
  std::lock_guard<std::mutex> stepLk(g_vm.worker_step_mtx);
  g_vm.worker_paused_ack.store(true);
}

int getPngEncoderClsid(CLSID *pClsid) {
  UINT num = 0, size = 0;
  Gdiplus::GetImageEncodersSize(&num, &size);
  if (size == 0) return -1;
  std::vector<uint8_t> buf(size);
  auto *info = reinterpret_cast<Gdiplus::ImageCodecInfo *>(buf.data());
  Gdiplus::GetImageEncoders(num, size, info);
  for (UINT j = 0; j < num; ++j) {
    if (wcscmp(info[j].MimeType, L"image/png") == 0) {
      *pClsid = info[j].Clsid;
      return static_cast<int>(j);
    }
  }
  return -1;
}

} // namespace

void ensureVmAllocated() {
  if (g_vm.allocated) return;
  g_vm.t2_flash.assign(FLASH_SIZE, 0xFFU);
  g_vm.t2_ram.assign(RAM_SIZE, 0x00U);
  g_vm.t2_eram.assign(ERAM_SIZE, 0x00U);
  g_vm.t2_cs6.assign(CS6_BUF_SIZE, 0x00U);
  g_vm.t2_iram.assign(KEY_SIZE, 0x00U);
  g_vm.candi_rom.assign(CANDI_ROM_SIZE, 0x00U);
  g_vm.candi_ram.assign(CANDI_RAM_SIZE, 0x00U);
  m68k_init();
  m68k_set_int_ack_callback(gunk68k_int_ack);
  const unsigned int csz = m68k_context_size();
  g_vm.ctx_t2.assign(csz, 0U);
  g_vm.ctx_candi.assign(csz, 0U);
  g_vm.resetPeripherals();
  g_vm.allocated = true;
}

bool bootWorkingCardFromVault(std::wstring *outStatusMsg,
                              const std::wstring &overrideCardPath,
                              const std::wstring &overrideBoot256kPath) {
  ensureVmAllocated();
  pauseWorkerAndWait();

  std::wstring banner;
  (void)gd_studio::workspace_prep::runSmartFirstLaunchVaultFlow(nullptr, 1.0f, false, false, &banner, nullptr);
  gd_studio::workspace_prep::ensureGunk68kWorkingFilesFromOriginals();
  const auto ws = gd_studio::workspace_prep::verifyGunk68kWorkspaceReady();

  std::wstring useWorkBin = ws.work_card_path;
  std::wstring useCowPath = ws.cow_path;
  std::wstring useBoot256 = overrideBoot256kPath.empty() ? ws.eprom_path : overrideBoot256kPath;

  if (!overrideCardPath.empty()) {
    std::string cloneErr;
    useWorkBin = gunk_vtis::getWindowsWorkingTech2BinPath(true);
    useCowPath = gunk_vtis::getWindowsWorkingTech2CowPath(true);
    if (!gunk_vtis::ensureWorkingTech2CloneFile(
            gunk_vtis::wideToUtf8Str(overrideCardPath).c_str(),
            gunk_vtis::wideToUtf8Str(useWorkBin).c_str(),
            gunk_vtis::wideToUtf8Str(useCowPath).c_str(),
            true, &cloneErr)) {
      if (outStatusMsg) *outStatusMsg = L"Failed cloning 32 MB card: " + gunk_vtis::utf8ToWideStr(cloneErr);
      return false;
    }
  }

  if (useBoot256.empty() || !gd_studio::workspace_prep::verify256KbBootRomFile(useBoot256)) {
    useBoot256 = gd_studio::workspace_prep::autoFind256KbEpromImage();
  }

  // 1. Load 256 KB MC68332 Boot Flash
  g_vm.eprom_loaded = false;
  if (!useBoot256.empty()) {
    HANDLE hf = CreateFileW(useBoot256.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
      DWORD rd = 0;
      if (GetFileSize(hf, nullptr) == FLASH_SIZE &&
          ReadFile(hf, g_vm.t2_flash.data(), FLASH_SIZE, &rd, nullptr) && rd == FLASH_SIZE) {
        g_vm.eprom_loaded  = true;
        g_vm.boot256k_path = useBoot256;
      }
      CloseHandle(hf);
    }
  }
  if (!g_vm.eprom_loaded) {
    const std::wstring msg = L"256 KB MC68332 Boot Flash not found \u2014 open Settings -> Re-Import / Manage Backup Vault.";
    setStatusLineSafe(msg);
    if (outStatusMsg) *outStatusMsg = msg;
    return false;
  }

  // 2. Preload 32 MB working card into x64 RAM + attach .COW overlay (0 disk seek stalls, 0 source mutation!)
  g_vm.card_loaded = false;
  g_vm.cow_card.close();
  HANDLE hCard = CreateFileW(useWorkBin.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hCard != INVALID_HANDLE_VALUE) {
    LARGE_INTEGER li{};
    if (GetFileSizeEx(hCard, &li) && static_cast<uint64_t>(li.QuadPart) == gunk_vtis::kTech2CardExactBytes) {
      g_vm.card_base_ram.resize(gunk_vtis::kTech2CardExactBytes);
      DWORD rd = 0;
      if (ReadFile(hCard, g_vm.card_base_ram.data(), gunk_vtis::kTech2CardExactBytes, &rd, nullptr) &&
          rd == gunk_vtis::kTech2CardExactBytes) {
        if (g_vm.cow_card.openMemoryReadOnly(g_vm.card_base_ram.data(),
                                             gunk_vtis::kTech2CardExactBytes,
                                             gunk_vtis::wideToUtf8Str(useCowPath).c_str())) {
          (void)g_vm.cow_card.loadCowOverlay(nullptr);
          g_vm.card_loaded   = true;
          g_vm.work_bin_path = useWorkBin;
          g_vm.cow_path      = useCowPath;
        }
      }
    }
    CloseHandle(hCard);
  }

  if (!g_vm.card_loaded) {
    const std::wstring msg = L"32 MB working card image not ready \u2014 open Settings -> Re-Import / Manage Backup Vault.";
    setStatusLineSafe(msg);
    if (outStatusMsg) *outStatusMsg = msg;
    return false;
  }

  g_vm.decodeCandiFromCard();
  g_vm.vtis.attachCowCard(&g_vm.cow_card);
  g_vm.vtis.setKeySolver(solveKeyFromLocalVault);

  coldResetCpusLocked();
  g_vm.running.store(true);

  const std::wstring okMsg = !banner.empty()
      ? banner
      : L"Booted 32 MB Virtual Card (gunk_tech2_work.bin + .COW overlay | Virtual Bus Interface Active)";
  setStatusLineSafe(okMsg);
  postOverlayToast(L"Booting 32 MB Card OS (POST -> Welcome Screen)...", 2800.0);
  if (outStatusMsg) *outStatusMsg = okMsg;
  return true;
}

void startInteractiveWorkerThread() {
  ensureVmAllocated();
  if (g_vm.worker_thread.joinable()) return;
  g_vm.stop_thread.store(false);
  g_vm.worker_thread = std::thread(interactiveWorkerLoop);
}

void stopInteractiveWorkerThread() {
  g_vm.running.store(false);
  g_vm.stop_thread.store(true);
  if (g_vm.worker_thread.joinable()) {
    g_vm.worker_thread.join();
  }
}

bool isVmBootedAndRunning() {
  return g_vm.running.load() && g_vm.eprom_loaded && g_vm.card_loaded;
}

void attachLiveDongleSession(gd_studio::DongleSession *sessionOrNull) {
  gd_studio::DongleSession *prev = g_vm.ext_session.exchange(sessionOrNull);
  g_vm.dongle_buses_configured = false;
  if (prev && prev != sessionOrNull) {
    prev->setRawCanCallback(nullptr);
  }
  if (sessionOrNull) {
    sessionOrNull->setRawCanCallback([](const GunkRawCanFrame &rf) {
      onExternalRawCanFrame(rf);
    });
  }
}

void onExternalRawCanFrame(const GunkRawCanFrame &rf) {
  const uint8_t busIdx = (rf.bus == 0U) ? 0U : 1U;
  g_vm.last_rx_ms[busIdx].store(gd_studio::qpcNowMs());
  const uint8_t chip = (rf.bus == 0U) ? 0U : 2U;
  const uint16_t id11 = static_cast<uint16_t>(rf.can_id & 0x7FFUL);
  if (chip == 0U && !pbusFrameForDiag(id11)) return;

  {
    std::lock_guard<std::mutex> lk(g_vm.can_mtx);
    if (g_vm.can_rx_q[chip].size() < 256U) {
      g_vm.can_rx_q[chip].push_back(rf);
      g_vm.can_rx_cnt.fetch_add(1U);
    }
  }
  g_vm.candi_fast_until_ms = g_vm.cur_clock_ms + 250.0;

  // Passive $1A 0x90 Live VIN Sniffer -> Zero-Click Offline Auto-SAS Grant
  const bool isDiagRsp = (id11 >= 0x640U && id11 <= 0x65FU) || (id11 >= 0x7E8U && id11 <= 0x7EFU);
  if (isDiagRsp && rf.dlc == 8U) {
    if (rf.data[0] == 0x10U && rf.data[1] == 0x13U && rf.data[2] == 0x5AU && rf.data[3] == 0x90U) {
      g_vm.vin_sniff_rx_id = id11;
      g_vm.vin_sniff_stage = 1U;
      std::memcpy(&g_vm.vin_sniff_buf[0], &rf.data[4], 4U);
    } else if (g_vm.vin_sniff_rx_id == id11 && g_vm.vin_sniff_stage == 1U && rf.data[0] == 0x21U) {
      std::memcpy(&g_vm.vin_sniff_buf[4], &rf.data[1], 7U);
      g_vm.vin_sniff_stage = 2U;
    } else if (g_vm.vin_sniff_rx_id == id11 && g_vm.vin_sniff_stage == 2U && rf.data[0] == 0x22U) {
      std::memcpy(&g_vm.vin_sniff_buf[11], &rf.data[1], 6U);
      g_vm.vin_sniff_buf[17] = '\0';
      g_vm.vin_sniff_stage   = 0U;
      if (std::strcmp(g_vm.vin_sniff_buf, g_vm.last_auto_sas_vin) != 0) {
        gunk_vtis::SasGrantSummary sum{};
        if (g_vm.vtis.onLiveVehicleVinObserved(g_vm.vin_sniff_buf, true, &sum) && sum.granted) {
          std::memcpy(g_vm.last_auto_sas_vin, g_vm.vin_sniff_buf, 18U);
          postOverlayToast(L"Security Access Granted Automatically (VIN " +
                               gunk_vtis::utf8ToWideStr(g_vm.last_auto_sas_vin) + L")",
                           4500.0);
        }
      }
    }
  }
}

bool restoreVirtualCardAndReboot(std::wstring *outStatusMsg) {
  pauseWorkerAndWait();
  g_vm.cow_card.close();
  std::wstring msg;
  if (!gd_studio::workspace_prep::restoreWorkingCardFromOriginalVault(&msg)) {
    setStatusLineSafe(msg);
    if (outStatusMsg) *outStatusMsg = msg;
    return false;
  }
  const bool ok = bootWorkingCardFromVault(nullptr);
  if (ok) {
    postOverlayToast(L"Restored Virtual Card From Internal Original Backup & Rebooted", 4000.0);
    setStatusLineSafe(msg);
  }
  if (outStatusMsg) *outStatusMsg = msg;
  return ok;
}

bool resetCowOverlayLive(std::wstring *outStatusMsg) {
  if (!g_vm.cow_card.isOpen()) return false;
  (void)g_vm.cow_card.resetCowOverlay(nullptr);
  const std::wstring msg = L"Reset Copy-on-Write (.COW) sector overlay in <1 ms (original backup untouched).";
  postOverlayToast(msg, 3200.0);
  if (outStatusMsg) *outStatusMsg = msg;
  return true;
}

bool grantOfflineAutoSasNow(std::wstring *outStatusMsg) {
  if (!g_vm.cow_card.isOpen()) {
    if (outStatusMsg) *outStatusMsg = L"32 MB virtual card is not loaded yet.";
    return false;
  }
  const char *vin = g_vm.last_auto_sas_vin[0] ? g_vm.last_auto_sas_vin : "YS3FH49Y661000001";
  gunk_vtis::SasGrantSummary sum{};
  if (gunk_vtis::autoGrantSasOnCowCard(g_vm.cow_card, vin, solveKeyFromLocalVault, nullptr, sum) && sum.granted) {
    const std::wstring msg = L"Security Access Granted Offline (16/16 Free Shots in .COW overlay)";
    postOverlayToast(msg, 4000.0);
    if (outStatusMsg) *outStatusMsg = msg;
    return true;
  }
  const std::wstring err = L"Auto-SAS: " + gunk_vtis::utf8ToWideStr(sum.detail);
  postOverlayToast(err, 4000.0);
  if (outStatusMsg) *outStatusMsg = err;
  return false;
}

bool copyWorkingCardToRemovableSd(std::wstring *outStatusMsg) {
  if (g_vm.work_bin_path.empty() || GetFileAttributesW(g_vm.work_bin_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
    const std::wstring m = L"Working 32 MB card image is not built yet.";
    postOverlayToast(m);
    if (outStatusMsg) *outStatusMsg = m;
    return false;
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
    const std::wstring m = L"No removable FAT32/exFAT MicroSD card detected on Windows.";
    postOverlayToast(m);
    if (outStatusMsg) *outStatusMsg = m;
    return false;
  }
  const std::wstring dstDir  = std::wstring(foundDrive) + L"tech2";
  CreateDirectoryW(dstDir.c_str(), nullptr);
  const std::wstring dstFile = dstDir + L"\\gunk_tech2_work.bin";
  if (CopyFileW(g_vm.work_bin_path.c_str(), dstFile.c_str(), FALSE)) {
    if (!g_vm.boot256k_path.empty()) {
      wchar_t epName[16] = { L'\\', L'e', L'p', L'r', L'o', L'm', L'.', L'b', L'i', L'n', L'\0' };
      (void)CopyFileW(g_vm.boot256k_path.c_str(), (dstDir + epName).c_str(), FALSE);
    }
    const std::wstring m = L"Copied working 32 MB card clone -> " + dstFile;
    postOverlayToast(m, 4500.0);
    if (outStatusMsg) *outStatusMsg = m;
    return true;
  }
  const std::wstring m = L"Failed copying working card to " + dstDir;
  postOverlayToast(m);
  if (outStatusMsg) *outStatusMsg = m;
  return false;
}

void pushKeypadCode(uint8_t codeOrSmartEnt) {
  uint8_t eff = codeOrSmartEnt;
  if (codeOrSmartEnt == KEY_V_SMART_ENT) {
    eff = g_vm.sed.isOnWelcomeSplash() ? 0x0EU : 0x10U;
  }
  g_vm.pushKeyRaw(eff);
}

bool handleWin32KeyDown(WPARAM vk) {
  switch (vk) {
    case VK_RETURN: pushKeypadCode(KEY_V_SMART_ENT); return true;
    case VK_ESCAPE:
    case VK_BACK:   pushKeypadCode(0x01U); return true;
    case VK_UP:     pushKeypadCode(0x09U); return true;
    case VK_DOWN:   pushKeypadCode(0x0CU); return true;
    case VK_LEFT:   pushKeypadCode(0x0BU); return true;
    case VK_RIGHT:  pushKeypadCode(0x0DU); return true;
    case VK_F1:     pushKeypadCode(0x0AU); return true;
    case VK_F2:     pushKeypadCode(0x06U); return true;
    case VK_F3:     pushKeypadCode(0x07U); return true;
    case VK_F4:     pushKeypadCode(0x08U); return true;
    case 'Y':       pushKeypadCode(0x0EU); return true;
    case 'N':       pushKeypadCode(0x14U); return true;
    case 'M':
    case 'H':       pushKeypadCode(0x19U); return true;
    case '0': case VK_NUMPAD0: pushKeypadCode(0x18U); return true;
    case '1': case VK_NUMPAD1: pushKeypadCode(0x04U); return true;
    case '2': case VK_NUMPAD2: pushKeypadCode(0x13U); return true;
    case '3': case VK_NUMPAD3: pushKeypadCode(0x17U); return true;
    case '4': case VK_NUMPAD4: pushKeypadCode(0x03U); return true;
    case '5': case VK_NUMPAD5: pushKeypadCode(0x12U); return true;
    case '6': case VK_NUMPAD6: pushKeypadCode(0x16U); return true;
    case '7': case VK_NUMPAD7: pushKeypadCode(0x02U); return true;
    case '8': case VK_NUMPAD8: pushKeypadCode(0x11U); return true;
    case '9': case VK_NUMPAD9: pushKeypadCode(0x15U); return true;
    default: return false;
  }
}

int getVfdPaletteIndex() { return g_vm.palette_idx; }
void cycleVfdPalette() { g_vm.palette_idx = (g_vm.palette_idx + 1) % 3; }

std::wstring getLiveStatusLine() {
  std::lock_guard<std::mutex> lk(g_vm.ui_mtx);
  return g_vm.status_line;
}

void postOverlayToast(const std::wstring &msg, double durationMs) {
  std::lock_guard<std::mutex> lk(g_vm.ui_mtx);
  g_vm.overlay_toast    = msg;
  g_vm.overlay_until_ms = gd_studio::qpcNowMs() + durationMs;
}

void getBusActivityTimestamps(double outTxMs[3], double outRxMs[3]) {
  for (int i = 0; i < 3; ++i) {
    outTxMs[i] = g_vm.last_tx_ms[i].load();
    outRxMs[i] = g_vm.last_rx_ms[i].load();
  }
}

void renderCurrentVfdMono320x240(uint8_t outMono[240 * 40]) {
  g_vm.sed.renderMono320x240(outMono);
}

bool saveCurrentVfdPng(const std::wstring &pngPath, int paletteIdx) {
  uint8_t mono[240 * 40]{};
  g_vm.sed.renderMono320x240(mono);
  const auto &pal = kVfdPalettes[std::clamp(paletteIdx, 0, 2)];
  uint32_t rgba[320 * 240];
  const uint32_t fgArgb = 0xFF000000UL | pal.fg_rgb;
  const uint32_t bgArgb = 0xFF000000UL | pal.bg_rgb;
  for (int y = 0; y < 240; ++y) {
    for (int x = 0; x < 320; ++x) {
      const bool on = (mono[y * 40 + (x >> 3)] & (0x80U >> (x & 7))) != 0U;
      rgba[y * 320 + x] = on ? fgArgb : bgArgb;
    }
  }
  Gdiplus::Bitmap bmp(320, 240, 320 * 4, PixelFormat32bppARGB, reinterpret_cast<BYTE *>(rgba));
  CLSID pngClsid{};
  if (getPngEncoderClsid(&pngClsid) < 0) return false;
  return bmp.Save(pngPath.c_str(), &pngClsid, nullptr) == Gdiplus::Ok;
}

// ============================================================================
// Shared Interactive VFD + Keypad GDI+ Renderer (Suite Embedded & Standalone)
// ============================================================================
namespace {

void fillRoundRectLocal(Gdiplus::Graphics &g, const Gdiplus::RectF &rc, float rad,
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

void drawTextLocal(Gdiplus::Graphics &g, const std::wstring &txt, Gdiplus::Font *f,
                   const Gdiplus::RectF &rc, Gdiplus::ARGB col,
                   Gdiplus::StringAlignment ha = Gdiplus::StringAlignmentCenter) {
  Gdiplus::SolidBrush br((Gdiplus::Color(col)));
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(ha);
  fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  g.DrawString(txt.c_str(), -1, f, rc, &fmt, &br);
}

} // namespace

void renderInteractivePanel(Gdiplus::Graphics &g,
                            const Gdiplus::RectF &bounds,
                            float dpiScale,
                            float mouseX,
                            float mouseY,
                            bool embeddedInSuite,
                            const std::function<void()> &onReturnToSuiteTabs,
                            const std::function<void()> &onConnectToggleOrNull,
                            std::vector<PanelHitBox> &outHits) {
  outHits.clear();
  const auto &th = gd_studio::theme_v246::g_active;
  const float s  = (dpiScale > 0.5f) ? dpiScale : 1.0f;

  Gdiplus::FontFamily fam(L"Segoe UI");
  Gdiplus::Font fTitle(&fam, 16.5f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
  Gdiplus::Font fBtn(&fam, 12.5f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
  Gdiplus::Font fKey(&fam, 14.0f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
  Gdiplus::Font fHud(&fam, 12.0f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

  {
    Gdiplus::SolidBrush bg((Gdiplus::Color(th.bg_main)));
    g.FillRectangle(&bg, bounds);
  }

  // Top Header Bar inside bounds
  const float hdrH = 78.0f * s;
  {
    Gdiplus::SolidBrush hb((Gdiplus::Color(th.bg_header)));
    g.FillRectangle(&hb, bounds.X, bounds.Y, bounds.Width, hdrH);
  }

  float leftX = bounds.X + 14.0f * s;
  if (embeddedInSuite && onReturnToSuiteTabs) {
    Gdiplus::RectF rBack(leftX, bounds.Y + 7.0f * s, 148.0f * s, 28.0f * s);
    const bool hov = rBack.Contains(mouseX, mouseY);
    fillRoundRectLocal(g, rBack, 6.0f * s, hov ? th.bg_ctrl_hover : th.bg_ctrl, th.cyan, 1.2f * s);
    drawTextLocal(g, L"\u25C0 Back to Suite Tabs", &fBtn, rBack, th.text_primary);
    outHits.push_back({rBack, L"BackToSuite", onReturnToSuiteTabs});
    leftX += 158.0f * s;
  }

  gd_studio::ownerdraw_ui::drawGunk68kBlueTileBadge(
      g, Gdiplus::RectF(leftX, bounds.Y + 6.0f * s, 30.0f * s, 30.0f * s));
  drawTextLocal(g, L"GUNK68K  \u2022  32 MB LIVE CARD EMULATOR (NO READ-CAR LOCK)", &fTitle,
                Gdiplus::RectF(leftX + 38.0f * s, bounds.Y + 6.0f * s, 520.0f * s, 30.0f * s),
                th.text_primary, Gdiplus::StringAlignmentNear);

  // Top-Right Dual-Color Amber TX / Emerald RX P/I/K Squares + Hot-Attach Link Pill
  const double nowMs = gd_studio::qpcNowMs();
  float hudRight = bounds.X + bounds.Width - 14.0f * s;
  const wchar_t *kBusLabels[3] = { L"P", L"I", L"K" };
  for (int bi = 2; bi >= 0; --bi) {
    const float sq = 25.0f * s;
    hudRight -= sq;
    Gdiplus::RectF rSq(hudRight, bounds.Y + 8.0f * s, sq, sq);
    const bool txOn = (nowMs - g_vm.last_tx_ms[bi].load()) <= 180.0;
    const bool rxOn = (nowMs - g_vm.last_rx_ms[bi].load()) <= 180.0;
    if (txOn && rxOn) {
      Gdiplus::SolidBrush bTx((Gdiplus::Color(th.amber)));
      Gdiplus::SolidBrush bRx((Gdiplus::Color(th.emerald)));
      g.FillRectangle(&bTx, rSq.X, rSq.Y, rSq.Width * 0.5f, rSq.Height);
      g.FillRectangle(&bRx, rSq.X + rSq.Width * 0.5f, rSq.Y, rSq.Width * 0.5f, rSq.Height);
      Gdiplus::Pen pen((Gdiplus::Color(0xFFFFFFFFUL)), 1.1f * s);
      g.DrawRectangle(&pen, rSq.X, rSq.Y, rSq.Width, rSq.Height);
    } else if (txOn) {
      fillRoundRectLocal(g, rSq, 5.0f * s, th.amber, 0xFFFFFFFFUL, 1.1f * s);
    } else if (rxOn) {
      fillRoundRectLocal(g, rSq, 5.0f * s, th.emerald, 0xFFFFFFFFUL, 1.1f * s);
    } else {
      fillRoundRectLocal(g, rSq, 5.0f * s, th.bg_ctrl, th.border_card, 1.1f * s);
    }
    drawTextLocal(g, kBusLabels[bi], &fHud, rSq, (txOn || rxOn) ? 0xFF061014UL : th.text_secondary);
    hudRight -= 5.0f * s;
  }

  gd_studio::DongleSession *sess = g_vm.ext_session.load();
  const bool isLive = (sess != nullptr) && sess->isConnected();
  const bool onBle  = isLive && sess->isBleLinkMode();
  const float pillW = 248.0f * s;
  hudRight -= pillW;
  Gdiplus::RectF rLink(hudRight, bounds.Y + 8.0f * s, pillW, 25.0f * s);
  const Gdiplus::ARGB linkBg  = isLive ? (onBle ? th.cyan_bg : th.emerald_bg) : th.amber_bg;
  const Gdiplus::ARGB linkBdr = isLive ? (onBle ? th.cyan    : th.emerald)    : th.amber;
  fillRoundRectLocal(g, rLink, 6.0f * s, linkBg, linkBdr, 1.2f * s);
  if (isLive && onBle) {
    gd_studio::ownerdraw_ui::drawBleSignalBars(
        g, Gdiplus::RectF(rLink.X + 8.0f * s, rLink.Y + 5.0f * s, 18.0f * s, 14.0f * s),
        sess->liveBleSignalBars(), th.cyan, th.border_card);
    wchar_t btLbl[80];
    swprintf(btLbl, 80, L"GunkDong BLE (%d dBm) \u2022 LIVE", static_cast<int>(sess->liveBleRssiDbm()));
    drawTextLocal(g, btLbl, &fHud, Gdiplus::RectF(rLink.X + 30.0f * s, rLink.Y, rLink.Width - 34.0f * s, rLink.Height), th.text_primary);
  } else if (isLive) {
    const std::wstring lp = sess->connectedPort();
    drawTextLocal(g, L"GunkDong USB (" + lp + L") \u2022 LIVE", &fHud, rLink, th.text_primary);
  } else {
    drawTextLocal(g, L"Waiting for GunkDong (BLE / USB)...", &fHud, rLink, th.amber);
  }
  if (onConnectToggleOrNull) {
    outHits.push_back({rLink, L"ConnectToggle", onConnectToggleOrNull});
  }

  // Row 2 Toolbar inside Header
  auto addBtn = [&](float x, float y, float w, float h, const std::wstring &lbl, bool accent, std::function<void()> fn) {
    Gdiplus::RectF rc(x, y, w, h);
    const bool hov = rc.Contains(mouseX, mouseY);
    const Gdiplus::ARGB fill = accent ? (hov ? th.emerald_dark : th.emerald_bg)
                                      : (hov ? th.bg_ctrl_hover : th.bg_ctrl);
    const Gdiplus::ARGB bdr  = accent ? th.emerald : (hov ? th.cyan : th.border_card);
    fillRoundRectLocal(g, rc, 6.0f * s, fill, bdr, 1.15f * s);
    drawTextLocal(g, lbl, &fBtn, rc, th.text_primary);
    outHits.push_back({rc, lbl, std::move(fn)});
  };

  float tx = bounds.X + 14.0f * s;
  const float ty = bounds.Y + 42.0f * s, thBtn = 28.0f * s, gap = 7.0f * s;
  addBtn(tx, ty, 210.0f * s, thBtn, L"Restore From Original Backup", true, []() {
    (void)restoreVirtualCardAndReboot(nullptr);
  });
  tx += 210.0f * s + gap;
  addBtn(tx, ty, 108.0f * s, thBtn, L"Reset .COW", false, []() {
    (void)resetCowOverlayLive(nullptr);
  });
  tx += 108.0f * s + gap;
  addBtn(tx, ty, 108.0f * s, thBtn, L"Auto-SAS", true, []() {
    (void)grantOfflineAutoSasNow(nullptr);
  });
  tx += 108.0f * s + gap;
  addBtn(tx, ty, 148.0f * s, thBtn, L"Copy Card to SD", false, []() {
    (void)copyWorkingCardToRemovableSd(nullptr);
  });
  tx += 148.0f * s + gap;
  const std::wstring palLbl = std::wstring(L"VFD: ") + kVfdPalettes[g_vm.palette_idx].name;
  addBtn(tx, ty, 152.0f * s, thBtn, palLbl, false, []() {
    cycleVfdPalette();
  });

  // Main Body: Left = Crisp Aspect/Integer-Scaled 320x240 VFD | Right = Full Clickable Keypad
  const float bodyY   = bounds.Y + hdrH + 10.0f * s;
  const float footerH = 28.0f * s;
  const float bodyH   = std::max(260.0f * s, bounds.Height - hdrH - footerH - 16.0f * s);
  const float padW    = std::min(334.0f * s, std::max(250.0f * s, bounds.Width * 0.31f));
  const float vfdMaxW = std::max(320.0f, bounds.Width - padW - 44.0f * s);
  const float vfdMaxH = std::max(200.0f, bodyH - 52.0f * s);
  float scaleFactor   = std::min(vfdMaxW / 320.0f, vfdMaxH / 240.0f);
  if (scaleFactor >= 2.0f) scaleFactor = std::floor(scaleFactor);
  const float vfdW = 320.0f * scaleFactor;
  const float vfdH = 240.0f * scaleFactor;
  const float vfdX = bounds.X + 14.0f * s + (vfdMaxW - vfdW) * 0.5f;
  const float vfdY = bodyY + 4.0f * s;

  const auto &vpal = kVfdPalettes[g_vm.palette_idx];
  fillRoundRectLocal(g, Gdiplus::RectF(vfdX - 7.0f * s, vfdY - 7.0f * s, vfdW + 14.0f * s, vfdH + 14.0f * s),
                     9.0f * s, th.bg_card, vpal.bezel_bdr, 1.7f * s);

  uint8_t mono[240 * 40]{};
  g_vm.sed.renderMono320x240(mono);
  uint32_t rgba[320 * 240];
  const uint32_t fgArgb = 0xFF000000UL | vpal.fg_rgb;
  const uint32_t bgArgb = 0xFF000000UL | vpal.bg_rgb;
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
    drawTextLocal(g, L"IMPORT 32 MB CARD & 256 KB BOOT FLASH IN BACKUP VAULT", &fTitle,
                  Gdiplus::RectF(vfdX, vfdY + vfdH * 0.42f, vfdW, 34.0f * s), 0xFF000000UL | vpal.fg_rgb);
  }

  std::wstring toastCopy;
  double toastUntil = 0.0;
  {
    std::lock_guard<std::mutex> lk(g_vm.ui_mtx);
    toastCopy  = g_vm.overlay_toast;
    toastUntil = g_vm.overlay_until_ms;
  }
  if (!toastCopy.empty() && nowMs < toastUntil) {
    Gdiplus::RectF rOv(vfdX + 14.0f * s, vfdY + 10.0f * s, vfdW - 28.0f * s, 30.0f * s);
    fillRoundRectLocal(g, rOv, 6.0f * s, 0xE60B151DUL, vpal.bezel_bdr, 1.2f * s);
    drawTextLocal(g, toastCopy, &fBtn, rOv, th.text_primary);
  }

  // Soft Keys SF1..SF4 directly beneath VFD
  const float sfW = (vfdW - 24.0f * s) / 4.0f;
  static constexpr uint8_t kSfCodes[4] = { 0x0AU, 0x06U, 0x07U, 0x08U };
  static const wchar_t *kSfNames[4]    = { L"SF1 [F1]", L"SF2 [F2]", L"SF3 [F3]", L"SF4 [F4]" };
  for (int i = 0; i < 4; ++i) {
    const uint8_t c = kSfCodes[i];
    addBtn(vfdX + i * (sfW + 8.0f * s), vfdY + vfdH + 11.0f * s, sfW, 33.0f * s,
           kSfNames[i], false, [c]() { pushKeypadCode(c); });
  }

  // Right Keypad Panel
  const float kpX = bounds.X + bounds.Width - padW - 14.0f * s;
  fillRoundRectLocal(g, Gdiplus::RectF(kpX, bodyY, padW, bodyH), 10.0f * s, th.bg_card, th.border_card, 1.3f * s);

  const float kx = kpX + 14.0f * s;
  const float kw = (padW - 44.0f * s) / 3.0f;
  const float kg = 6.0f * s;
  const float kh = std::min(39.0f * s, std::max(26.0f * s, (bodyH - 28.0f * s - 7.0f * kg) / 7.2f));
  float ky = bodyY + 11.0f * s;

  auto addKey = [&](int col, float y, const wchar_t *lbl, uint8_t code, bool acc = false) {
    Gdiplus::RectF rc(kx + col * (kw + 8.0f * s), y, kw, kh);
    const bool hov = rc.Contains(mouseX, mouseY);
    fillRoundRectLocal(g, rc, 7.0f * s,
                       acc ? (hov ? th.emerald_dark : th.emerald_bg) : (hov ? th.bg_ctrl_hover : th.bg_ctrl),
                       acc ? th.emerald : (hov ? th.cyan : th.border_card), 1.2f * s);
    drawTextLocal(g, lbl, &fKey, rc, th.text_primary);
    outHits.push_back({rc, lbl, [code]() { pushKeypadCode(code); }});
  };

  addKey(0, ky, L"YES",       0x0EU); addKey(1, ky, L"\u25B2 UP",   0x09U); addKey(2, ky, L"NO",        0x14U); ky += kh + kg;
  addKey(0, ky, L"\u25C0",    0x0BU); addKey(1, ky, L"ENTER",       KEY_V_SMART_ENT, true); addKey(2, ky, L"\u25B6", 0x0DU); ky += kh + kg;
  addKey(0, ky, L"EXIT",      0x01U); addKey(1, ky, L"\u25BC DOWN", 0x0CU); addKey(2, ky, L"MORE",      0x19U); ky += kh + kg * 1.6f;

  addKey(0, ky, L"F1 / 1", 0x04U); addKey(1, ky, L"F2 / 2", 0x13U); addKey(2, ky, L"F3 / 3", 0x17U); ky += kh + kg;
  addKey(0, ky, L"F4 / 4", 0x03U); addKey(1, ky, L"F5 / 5", 0x12U); addKey(2, ky, L"F6 / 6", 0x16U); ky += kh + kg;
  addKey(0, ky, L"F7 / 7", 0x02U); addKey(1, ky, L"F8 / 8", 0x11U); addKey(2, ky, L"F9 / 9", 0x15U); ky += kh + kg;
  addKey(0, ky, L"HELP",   0x19U); addKey(1, ky, L"F0 / 0", 0x18U);
  addBtn(kx + 2 * (kw + 8.0f * s), ky, kw, kh, L"PWR RST", false, []() {
    (void)bootWorkingCardFromVault(nullptr);
  });

  // Footer Status Strip
  const float footY = bounds.Y + bounds.Height - footerH;
  {
    Gdiplus::SolidBrush fb((Gdiplus::Color(th.bg_header)));
    g.FillRectangle(&fb, bounds.X, footY, bounds.Width, footerH);
  }
  wchar_t statBuf[256];
  swprintf(statBuf, 256, L"%ls   |   PC=0x%06X   |   Bus Co-Proc=%ls   |   CAN TX/RX=%u/%u",
           getLiveStatusLine().c_str(),
           static_cast<unsigned>(g_vm.dbg_pc.load() & 0xFFFFFFUL),
           g_vm.candi_loaded ? L"ACTIVE" : L"STANDBY",
           static_cast<unsigned>(g_vm.can_tx_cnt.load()),
           static_cast<unsigned>(g_vm.can_rx_cnt.load()));
  drawTextLocal(g, statBuf, &fBtn,
                Gdiplus::RectF(bounds.X + 14.0f * s, footY, bounds.Width - 28.0f * s, footerH),
                th.text_secondary, Gdiplus::StringAlignmentNear);
}

// ============================================================================
// Deterministic Headless Real-Card Boot, VFD Proof, Zero-Dongle & Vault Test
// ============================================================================
HeadlessBootProofResult runHeadlessRealCardBootProof(const std::wstring &optWelcomePngPath,
                                                     const std::wstring &optMenuPngPath,
                                                     uint64_t maxBootCycles) {
  HeadlessBootProofResult res{};
  ensureVmAllocated();
  pauseWorkerAndWait();
  attachLiveDongleSession(nullptr); // Explicitly prove Zero-Dongle Virtual Co-Processor!

  std::wstring bootMsg;
  if (!bootWorkingCardFromVault(&bootMsg)) {
    res.error = gunk_vtis::wideToUtf8Str(bootMsg);
    return res;
  }
  // Keep worker thread paused so we drive deterministic cycle-accurate virtual time
  g_vm.running.store(false);

  uint64_t candiCycles = g_vm.candi_init_cycles;
  uint64_t virtUs      = 1000ULL;

  // Phase A: Cold-boot 32 MB card through POST -> Welcome Screen
  while (g_vm.total_cycles < maxBootCycles) {
    const uint64_t cycBefore = g_vm.total_cycles;
    stepDualCpuIteration(candiCycles, virtUs, static_cast<double>(virtUs) / 1000.0);
    const uint64_t dCyc = g_vm.total_cycles - cycBefore;
    virtUs += std::max<uint64_t>(20ULL, (dCyc * 1000000ULL) / 16777216ULL);

    if (!res.post_seen && g_vm.sed.data_wr > 20U) {
      const std::string curTxt = g_vm.sed.extractTextScreenAscii();
      if (curTxt.find("004") != std::string::npos || curTxt.find("MCU") != std::string::npos ||
          curTxt.find("SELF TEST") != std::string::npos || g_vm.sed.data_wr > 120U) {
        res.post_seen = true;
      }
    }
    if (g_vm.sed.isOnWelcomeSplash() && g_vm.cardKeymapActive()) {
      // Run 2M extra cycles so the splash graphics & co-processor handshake settle cleanly
      for (int settle = 0; settle < 120; ++settle) {
        const uint64_t c0 = g_vm.total_cycles;
        stepDualCpuIteration(candiCycles, virtUs, static_cast<double>(virtUs) / 1000.0);
        virtUs += std::max<uint64_t>(20ULL, ((g_vm.total_cycles - c0) * 1000000ULL) / 16777216ULL);
      }
      res.welcome_reached = true;
      break;
    }
  }

  uint8_t monoWelcome[240 * 40]{};
  g_vm.sed.renderMono320x240(monoWelcome);
  res.lit_pixels_welcome   = countMonoLitPixels(monoWelcome);
  res.welcome_screen_ascii = g_vm.sed.extractTextScreenAscii();
  if (!optWelcomePngPath.empty() && res.lit_pixels_welcome > 0U) {
    (void)saveCurrentVfdPng(optWelcomePngPath, 1);
  }

  if (!res.welcome_reached && res.lit_pixels_welcome == 0U) {
    res.error = "32 MB card did not reach a non-blank 320x240 VFD POST/Welcome screen.";
    return res;
  }

  // Phase B: Inject synthetic ENTER keypress -> advance to Main Menu (`F0: Diagnostics`)
  pushKeypadCode(KEY_V_SMART_ENT);
  for (int step = 0; step < 3600; ++step) {
    const uint64_t c0 = g_vm.total_cycles;
    stepDualCpuIteration(candiCycles, virtUs, static_cast<double>(virtUs) / 1000.0);
    virtUs += std::max<uint64_t>(20ULL, ((g_vm.total_cycles - c0) * 1000000ULL) / 16777216ULL);
    const std::string cur = g_vm.sed.extractTextScreenAscii();
    if (!cur.empty() && cur != res.welcome_screen_ascii && !g_vm.sed.isOnWelcomeSplash() &&
        (cur.find("Diagnostics") != std::string::npos || cur.find("F0:") != std::string::npos || step >= 1200)) {
      res.advanced_after_enter = true;
      break;
    }
  }

  uint8_t monoAfter[240 * 40]{};
  g_vm.sed.renderMono320x240(monoAfter);
  res.lit_pixels_after_enter  = countMonoLitPixels(monoAfter);
  res.post_enter_screen_ascii = g_vm.sed.extractTextScreenAscii();
  if (!res.advanced_after_enter && std::memcmp(monoWelcome, monoAfter, sizeof(monoWelcome)) != 0) {
    res.advanced_after_enter = true;
  }
  if (!optMenuPngPath.empty() && res.lit_pixels_after_enter > 0U) {
    (void)saveCurrentVfdPng(optMenuPngPath, 1);
  }

  // Phase C: Navigate into Diagnostics -> MY 2006 -> 9-3 (9440) -> Body / All with ZERO dongle
  // to verify Virtual Bus Co-Processor stays active (never "Attach" interface error) and returns clean no-comm!
  for (int nav = 0; nav < 5; ++nav) {
    pushKeypadCode(KEY_V_SMART_ENT);
    for (int s = 0; s < 2200; ++s) {
      const uint64_t c0 = g_vm.total_cycles;
      stepDualCpuIteration(candiCycles, virtUs, static_cast<double>(virtUs) / 1000.0);
      virtUs += std::max<uint64_t>(20ULL, ((g_vm.total_cycles - c0) * 1000000ULL) / 16777216ULL);
    }
  }
  res.post_comm_screen_ascii = g_vm.sed.extractTextScreenAscii();
  res.candi_handshake_active = g_vm.candi_loaded && (g_vm.u2c_frames.load() > 0U) && (g_vm.c2u_bytes.load() > 0U);
  res.zero_dongle_tx_handled = res.candi_handshake_active &&
                               (res.post_comm_screen_ascii.find("Attach") == std::string::npos);

  // Phase D: Mutate .COW overlay via Auto-SAS, then verify [Restore Virtual Card From Internal Original Backup]
  // cleanly resets .COW mutations purely from vault_originals\card\card32m_original.bin!
  gunk_vtis::SasGrantSummary sasSum{};
  const bool mutated = gunk_vtis::autoGrantSasOnCowCard(
      g_vm.cow_card, "YS3FH49Y661099999", solveKeyFromLocalVault, nullptr, sasSum);
  const bool hadDirtyCow = mutated && (g_vm.cow_card.dirtyPageCount() > 0U);
  g_vm.cow_card.close();

  std::wstring restoreMsg;
  const bool restoredOk = gd_studio::workspace_prep::restoreWorkingCardFromOriginalVault(&restoreMsg);
  bool dirtyCleared = false;
  if (restoredOk) {
    gunk_vtis::GunkTech2CowCard checkCow;
    if (checkCow.openWorkingFile(gunk_vtis::wideToUtf8Str(g_vm.work_bin_path).c_str(),
                                 gunk_vtis::wideToUtf8Str(g_vm.cow_path).c_str(), nullptr)) {
      dirtyCleared = (checkCow.dirtyPageCount() == 0U);
      checkCow.close();
    }
  }
  res.restore_backup_ok = hadDirtyCow && restoredOk && dirtyCleared;

  // Phase E: Verify background standalone programming resolves .gbf payloads purely from vault_originals\!
  gunk_vtis::ResolvedSpsCalibration resolvedCal{};
  std::vector<std::string> emptyExternalDirs;
  res.sps_cal_from_vault_ok = gunk_vtis::resolveCim12842079FromDirectories(
      emptyExternalDirs, gunk_vtis::GunkSpsCalMode::FACTORY_STOCK, nullptr, resolvedCal) &&
      resolvedCal.ready && (resolvedCal.app_crc32 == 0x9EDE969FUL) &&
      (resolvedCal.loader_payload.size() == 867U);

  res.cycles_executed = g_vm.total_cycles;
  res.final_pc        = g_vm.dbg_pc.load();
  res.sed_writes      = g_vm.sed.data_wr;
  res.u2c_frames      = g_vm.u2c_frames.load();
  res.c2u_bytes       = g_vm.c2u_bytes.load();
  res.can_tx_attempts = g_vm.can_tx_cnt.load();
  res.boot_ok         = res.welcome_reached && (res.lit_pixels_welcome > 200U) &&
                        res.advanced_after_enter && res.candi_handshake_active &&
                        res.zero_dongle_tx_handled && res.restore_backup_ok &&
                        res.sps_cal_from_vault_ok;
  return res;
}

// ============================================================================
// CLI --selftest --offline (Clean-Room Synthetic 68EC020 + .COW + VTIS Test)
// ============================================================================
int runSyntheticOfflineSelfTestConsole() {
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

  ensureVmAllocated();
  pauseWorkerAndWait();
  g_vm.resetPeripherals();
  g_vm.t2_flash.assign(FLASH_SIZE, 0xFFU);

  std::vector<uint8_t> roCard(gunk_vtis::kTech2CardExactBytes, 0xFFU);
  const char *kHdrSig = "GUNK68K_SYNTHETIC_32MB_PCMCIA_CARD";
  std::memcpy(roCard.data(), kHdrSig, std::strlen(kHdrSig));
  roCard[0x00300010UL] = 0xCAU;
  roCard[0x00300011UL] = 0xFEU;
  roCard[0x00300012UL] = 0xBAU;
  roCard[0x00300013UL] = 0xBEU;

  char shaBefore[65]{};
  gunk_vtis::sha256Hex(roCard.data(), roCard.size(), shaBefore);
  assertGate(g_vm.cow_card.openMemoryReadOnly(roCard.data(), static_cast<uint32_t>(roCard.size())),
             "1. Attach 32 MB (33,554,432 B) PCMCIA image to Copy-on-Write (.cow) overlay");

  auto wrBe32 = [](uint8_t *p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v >> 24U); p[1] = static_cast<uint8_t>(v >> 16U);
    p[2] = static_cast<uint8_t>(v >> 8U);  p[3] = static_cast<uint8_t>(v);
  };
  wrBe32(&g_vm.t2_flash[0], 0x00108000UL);
  wrBe32(&g_vm.t2_flash[4], 0x00000400UL);

  const uint8_t kTestProg[] = {
    0x23, 0xFC, 0x12, 0x34, 0x56, 0x78, 0x00, 0x10, 0x01, 0x00,
    0x13, 0xFC, 0x00, 0x0D, 0x00, 0x60, 0x06, 0x00,
    0x22, 0x39, 0x00, 0x20, 0x00, 0x10,
    0x13, 0xFC, 0x00, 0x42, 0x00, 0x40, 0x00, 0x01,
    0x13, 0xFC, 0x00, 0x47, 0x00, 0x40, 0x00, 0x00,
    0x13, 0xFC, 0x00, 0x4B, 0x00, 0x40, 0x00, 0x00,
    0x14, 0x39, 0x00, 0x60, 0x05, 0x00,
    0x13, 0xFC, 0x00, 0x05, 0x00, 0x7F, 0xFC, 0x0F,
    0x16, 0x39, 0x00, 0x7F, 0xFC, 0x0F,
    0x4E, 0x72, 0x27, 0x00
  };
  std::memcpy(&g_vm.t2_flash[0x400], kTestProg, sizeof(kTestProg));

  g_vm.pushKeyRaw(0x10U);
  g_vm.active_cpu = 0U;
  m68k_set_context(g_vm.ctx_t2.data());
  m68k_init();
  m68k_set_int_ack_callback(gunk68k_int_ack);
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

} // namespace gunk68k_vm
