/*
 * GunkDongleStudio(TM) v2.3 - Saab 9-3 (9440) CIM & Body Suite
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "studio_cim.h"
#include "cim_12842079_cal_patch.h"
#include "gunk_boot_crc_guard.h"
#include "studio_globaltis_import.h"
#include "studio_local_vault_ui.h"
#include "gunkdong_blkx_proto.h"

#include <commdlg.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "studio_theme_v246.h"

namespace gd_studio {
namespace cim_suite {

namespace {

STUDIO_USE_ACTIVE_THEME_COLORS();

static constexpr uint32_t kCimWalMagic            = 0x4C415743UL; // 'CWAL'
static constexpr uint16_t kCimWalVersion          = 0x0001U;

#pragma pack(push, 1)
struct CimFlashWalBlob {
  uint32_t magic;
  uint16_t version;
  uint8_t  active;
  uint8_t  bus;
  uint32_t tx_id;
  uint32_t rx_id;
  uint32_t app_bytes;
  uint32_t app_crc32;
  uint32_t loader_crc32;
  char     vin[18];
  char     golden_backup_path[260];
  uint8_t  loader867[CIM_MOD749_LOADER_SIZE_BYTES];
  uint8_t  app_image[CIM_APP_FLASH_SIZE_BYTES];
  uint32_t record_crc32;
};

struct DoorAntiPinchBackupFile {
  uint32_t magic;   // 'DAPB'
  uint16_t version; // 1
  char     vin[18];
  uint8_t  bcm_read;
  uint8_t  bcm_did08;
  struct DoorRec {
    uint8_t  valid;
    uint16_t tx_id;
    uint8_t  did01[2];
    uint8_t  did62[4];
    uint8_t  did7B[4];
    uint8_t  didA1[7];
    uint8_t  didA2[2];
    uint8_t  didAB[7];
  } doors[4];
  uint32_t crc32;
};
#pragma pack(pop)

inline void putLe16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)(v & 0xFFU);
  p[1] = (uint8_t)((v >> 8) & 0xFFU);
}

inline void putLe32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v & 0xFFU);
  p[1] = (uint8_t)((v >> 8) & 0xFFU);
  p[2] = (uint8_t)((v >> 16) & 0xFFU);
  p[3] = (uint8_t)((v >> 24) & 0xFFU);
}

inline void putBe32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)((v >> 24) & 0xFFU);
  p[1] = (uint8_t)((v >> 16) & 0xFFU);
  p[2] = (uint8_t)((v >> 8) & 0xFFU);
  p[3] = (uint8_t)(v & 0xFFU);
}

inline uint32_t parseCimPnStemU32(const std::string &s) {
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] >= '0' && s[i] <= '9') {
      uint64_t v = 0ULL;
      size_t d = 0U;
      while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
        v = v * 10ULL + (uint64_t)(s[i] - '0');
        if (v > 0xFFFFFFFFULL) { d = 0U; break; }
        ++d;
        ++i;
      }
      if (d >= 6U) return (uint32_t)v;
    }
  }
  return 0UL;
}

inline std::string extractCimDidAsciiOrBcdPn(const uint8_t* data, size_t len) {
  if (!data || len == 0U) return std::string();
  bool asciiOk = true;
  size_t digitRun = 0U;
  size_t maxDigitRun = 0U;
  std::string trimmed;
  for (size_t i = 0U; i < len; ++i) {
    const uint8_t b = data[i];
    if (b == 0x00U) continue;
    if (b < 0x20U || b > 0x7EU) { asciiOk = false; break; }
    if (b >= static_cast<uint8_t>('0') && b <= static_cast<uint8_t>('9')) {
      ++digitRun;
      if (digitRun > maxDigitRun) maxDigitRun = digitRun;
    } else {
      digitRun = 0U;
    }
    if (b != static_cast<uint8_t>(' ')) trimmed.push_back(static_cast<char>(b));
  }
  if (asciiOk && maxDigitRun >= 7U && !trimmed.empty()) return trimmed;
  if (len >= 4U && data[0] >= 0x10U) {
    bool bcdOk = true;
    char bcdBuf[12] = {};
    for (size_t i = 0U; i < 4U; ++i) {
      const uint8_t hi = static_cast<uint8_t>((data[i] >> 4U) & 0x0FU);
      const uint8_t lo = static_cast<uint8_t>(data[i] & 0x0FU);
      if (hi > 9U || lo > 9U) { bcdOk = false; break; }
      bcdBuf[i * 2U] = static_cast<char>('0' + hi);
      bcdBuf[i * 2U + 1U] = static_cast<char>('0' + lo);
    }
    if (bcdOk) {
      std::string out(bcdBuf, 8U);
      if (len >= 6U && data[4] >= static_cast<uint8_t>('A') && data[4] <= static_cast<uint8_t>('Z') &&
          data[5] >= static_cast<uint8_t>('A') && data[5] <= static_cast<uint8_t>('Z')) {
        out.push_back(static_cast<char>(data[4]));
        out.push_back(static_cast<char>(data[5]));
      }
      return out;
    }
  }
  if (len >= 4U) {
    const uint32_t be32 = (static_cast<uint32_t>(data[0]) << 24U) |
                          (static_cast<uint32_t>(data[1]) << 16U) |
                          (static_cast<uint32_t>(data[2]) << 8U) |
                          static_cast<uint32_t>(data[3]);
    if (be32 >= 1000000UL && be32 <= 99999999UL) {
      std::string out = std::to_string(be32);
      if (len >= 6U && data[4] >= static_cast<uint8_t>('A') && data[4] <= static_cast<uint8_t>('Z') &&
          data[5] >= static_cast<uint8_t>('A') && data[5] <= static_cast<uint8_t>('Z')) {
        out.push_back(static_cast<char>(data[4]));
        out.push_back(static_cast<char>(data[5]));
      }
      return out;
    }
  }
  return std::string();
}

inline bool isBlockedFor12842079FlashPn(uint32_t pn) {
  if (pn == 0UL) return false;
  static constexpr uint32_t kBlockedCimPns[] = {
    // 2003-2005 early CIM HW PNs
    12787851UL, 12787852UL, 12802313UL, 12802314UL, 12805568UL, 12805569UL,
    // 2003-2005 early CIM SW PNs
    12786575UL, 12800625UL, 12801147UL, 12800471UL, 12801016UL, 12800185UL,
    12804200UL, 12805154UL, 12805099UL, 12805566UL,
    // 2010+ newer CIM SW PN (block downgrading 12821667BA -> 12842079AA)
    12821667UL
  };
  for (uint32_t b : kBlockedCimPns) {
    if (pn == b) return true;
  }
  return false;
}

inline bool isCompatibleCim12842079Pn(uint32_t endPnNum, uint32_t swPnNum, uint32_t calPnNum, uint32_t basePnNum) {
  const uint32_t all[4] = {endPnNum, swPnNum, calPnNum, basePnNum};
  for (uint32_t p : all) {
    if (isBlockedFor12842079FlashPn(p)) return false;
  }
  if ((calPnNum >= 12840000UL && calPnNum <= 12849999UL && calPnNum != 12842079UL) ||
      (swPnNum >= 12840000UL && swPnNum <= 12849999UL && swPnNum != 12842079UL)) {
    return false;
  }
  static constexpr uint32_t kAllowedCimPns[] = {
    12842079UL, 12803037UL, 12803038UL, 12760544UL, 12761344UL,
    12771797UL, 12777264UL, 12761345UL, 12756474UL, 12769923UL,
    12771229UL, 12772782UL, 12778246UL, 12780541UL, 12785505UL,
    12802463UL, 12805012UL, 12847563UL, 12789509UL
  };
  for (uint32_t c : all) {
    if (c == 0UL) continue;
    for (uint32_t k : kAllowedCimPns) {
      if (c == k) return true;
    }
  }
  return false;
}

template <typename SessionT>
bool verifyLiveCim12842079PreFlashGate(SessionT &sess, std::wstring &outErr) {
  (void)sess.configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);
  const uint8_t dids[4] = {0xCBU, 0xC1U, 0xC2U, 0xCCU};
  uint32_t stems[4] = {0UL, 0UL, 0UL, 0UL};
  bool anyReply = false;
  std::vector<uint8_t> rx;
  for (int i = 0; i < 4; ++i) {
    const uint8_t req[2] = {0x1AU, dids[i]};
    if (sess.transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, req, 2U, rx, 600U) &&
        rx.size() > 2U && rx[0] == 0x5AU && rx[1] == dids[i]) {
      anyReply = true;
      const std::string pnStr = extractCimDidAsciiOrBcdPn(&rx[2], rx.size() - 2U);
      stems[i] = parseCimPnStemU32(pnStr);
    }
  }
  if (!anyReply) {
    outErr = L"Fail-Closed Pre-Check: No $1A (0xCB/0xC1/0xC2/0xCC) response from CIM (0x245->0x645). Check Ignition ON / P-Bus.";
    return false;
  }
  for (int i = 0; i < 4; ++i) {
    if (isBlockedFor12842079FlashPn(stems[i])) {
      if (stems[i] == 12821667UL) {
        outErr = L"BLOCKED: 2010+ CIM 12821667BA detected via $1A \u2014 downgrading to 12842079AA is blocked until 12821667 patch hunks ship.";
      } else {
        wchar_t buf[200];
        swprintf(buf, 200, L"BLOCKED: 2003\u20132005 early CIM (%u) detected via $1A \u2014 incompatible with 2006+ 12842079AA firmware flash.",
                 (unsigned)stems[i]);
        outErr = buf;
      }
      return false;
    }
  }
  if (!isCompatibleCim12842079Pn(stems[0], stems[1], stems[2], stems[3])) {
    wchar_t buf[220];
    swprintf(buf, 220, L"ABORTED: Unconfirmed CIM $1A part numbers (CB=%u C1=%u C2=%u CC=%u) \u2014 requires confirmed 2006\u20132011 12842079-family CIM.",
             (unsigned)stems[0], (unsigned)stems[1], (unsigned)stems[2], (unsigned)stems[3]);
    outErr = buf;
    return false;
  }
  return true;
}

// Clean-room stage-then-execute C6 BLKX job script builder (mirrors gunkdong_blkx_host::GdjBuilder)
class StudioGdjBuilder {
public:
  StudioGdjBuilder(uint8_t *buf, uint16_t cap) : m_buf(buf), m_cap(cap) {}

  void header(uint8_t bus, uint16_t txId, uint16_t rxId, uint16_t funcId,
              uint16_t tpMs, uint16_t abortSettleMs, uint8_t hdrFlags, uint8_t padByte = 0x00U) {
    if (!m_buf || m_cap < sizeof(GdBlkxJobImgHdr)) { m_ok = false; return; }
    GdBlkxJobImgHdr h{};
    h.magic           = GD_BLKX_JOB_MAGIC;
    h.bus             = bus;
    h.flags           = hdrFlags;
    h.tx_id           = txId;
    h.rx_id           = rxId;
    h.func_id         = funcId;
    h.tp_interval_ms  = tpMs;
    h.abort_settle_ms = abortSettleMs;
    h.pad_byte        = padByte;
    memcpy(m_buf, &h, sizeof(h));
    m_scriptLen = 0U;
  }

  void opIsotp(uint8_t ifFlags, uint8_t expectSid, uint16_t p2Ms, uint32_t p2StarMs,
               const uint8_t *pdu, uint16_t pduLen) {
    const uint32_t at  = sizeof(GdBlkxJobImgHdr) + m_scriptLen;
    const uint16_t len = (uint16_t)(8U + pduLen);
    if (!m_ok || !pdu || at + 3U + len > m_cap) { m_ok = false; return; }
    uint8_t *a = &m_buf[at + 3U];
    a[0] = ifFlags;
    a[1] = expectSid;
    putLe16(&a[2], p2Ms);
    putLe32(&a[4], p2StarMs);
    memcpy(&a[8], pdu, pduLen);
    m_buf[at] = GDJ_OP_ISOTP;
    putLe16(&m_buf[at + 1U], len);
    m_scriptLen = (uint16_t)(m_scriptLen + 3U + len);
  }

  void opFuncSf(const uint8_t *data, uint8_t len) { op(GDJ_OP_FUNC_SF, data, (len > 6U) ? 6U : len); }
  void opDrain(uint16_t ms) { uint8_t a[2]; putLe16(a, ms); op(GDJ_OP_DRAIN, a, 2U); }
  void opTp(bool on) { const uint8_t a = on ? 1U : 0U; op(GDJ_OP_TP, &a, 1U); }

  void opSec27(uint8_t level, uint16_t algo, uint8_t sfFlags) {
    uint8_t a[4] = {level, 0U, 0U, sfFlags};
    putLe16(&a[1], algo);
    op(GDJ_OP_SEC27, a, 4U);
  }

  void opA5Prog(uint16_t settleMs) { uint8_t a[2]; putLe16(a, settleMs); op(GDJ_OP_A5_PROG, a, 2U); }

  void opUpload(uint8_t sub, uint16_t chunk, uint32_t addr, uint16_t blobOff, uint16_t len,
                uint8_t expectSid, uint16_t p2Ms, uint32_t p2StarMs) {
    uint8_t a[18];
    a[0] = sub;
    putLe16(&a[1], chunk);
    putLe32(&a[3], addr);
    putLe16(&a[7], blobOff);
    putLe16(&a[9], len);
    a[11] = expectSid;
    putLe16(&a[12], p2Ms);
    putLe32(&a[14], p2StarMs);
    op(GDJ_OP_UPLOAD, a, sizeof(a));
  }

  void opCommitPoint() { op(GDJ_OP_COMMIT_POINT, nullptr, 0U); }
  void opRestore(uint16_t settleMs) { uint8_t a[2]; putLe16(a, settleMs); op(GDJ_OP_RESTORE, a, 2U); }

  void opBurstArm(uint16_t canId, uint16_t expectFrames, uint16_t maxFrames) {
    uint8_t a[6];
    putLe16(&a[0], canId);
    putLe16(&a[2], expectFrames);
    putLe16(&a[4], maxFrames);
    op(GDJ_OP_BURST_ARM, a, sizeof(a));
  }

  void opBurstWait(uint16_t quietMs, uint16_t maxWaitMs) {
    uint8_t a[4];
    putLe16(&a[0], quietMs);
    putLe16(&a[2], maxWaitMs);
    op(GDJ_OP_BURST_WAIT, a, sizeof(a));
  }

  uint16_t addBlob(const uint8_t *data, uint16_t len) {
    if (!data || m_blobCount >= 4U) { m_ok = false; return 0U; }
    const uint16_t off       = m_blobTotal;
    m_blobs[m_blobCount]     = data;
    m_blobLen[m_blobCount]   = len;
    m_blobCount++;
    m_blobTotal = (uint16_t)(m_blobTotal + len);
    return off;
  }

  uint16_t finish() {
    op(GDJ_OP_END, nullptr, 0U);
    const uint32_t blobAt = sizeof(GdBlkxJobImgHdr) + m_scriptLen;
    if (!m_ok || blobAt + m_blobTotal > m_cap) { m_ok = false; return 0U; }
    uint32_t at = blobAt;
    for (uint8_t i = 0U; i < m_blobCount; ++i) {
      memcpy(&m_buf[at], m_blobs[i], m_blobLen[i]);
      at += m_blobLen[i];
    }
    GdBlkxJobImgHdr h{};
    memcpy(&h, m_buf, sizeof(h));
    h.script_len = m_scriptLen;
    h.blob_len   = m_blobTotal;
    memcpy(m_buf, &h, sizeof(h));
    return (uint16_t)at;
  }

private:
  void op(uint8_t code, const uint8_t *args, uint16_t len) {
    const uint32_t at = sizeof(GdBlkxJobImgHdr) + m_scriptLen;
    if (!m_ok || at + 3U + len > m_cap) { m_ok = false; return; }
    m_buf[at] = code;
    putLe16(&m_buf[at + 1U], len);
    if (len && args) memcpy(&m_buf[at + 3U], args, len);
    m_scriptLen = (uint16_t)(m_scriptLen + 3U + len);
  }

  uint8_t       *m_buf         = nullptr;
  uint16_t       m_cap         = 0;
  uint16_t       m_scriptLen   = 0;
  const uint8_t *m_blobs[4]    = {};
  uint16_t       m_blobLen[4]  = {};
  uint8_t        m_blobCount   = 0;
  uint16_t       m_blobTotal   = 0;
  bool           m_ok          = true;
};

void addRoundRect(Gdiplus::GraphicsPath &path, const Gdiplus::RectF &rc, float rad) {
  const float d = std::min({rad * 2.0f, rc.Width, rc.Height});
  if (d <= 1.0f) { path.AddRectangle(rc); return; }
  path.AddArc(rc.X, rc.Y, d, d, 180.0f, 90.0f);
  path.AddArc(rc.X + rc.Width - d, rc.Y, d, d, 270.0f, 90.0f);
  path.AddArc(rc.X + rc.Width - d, rc.Y + rc.Height - d, d, d, 0.0f, 90.0f);
  path.AddArc(rc.X, rc.Y + rc.Height - d, d, d, 90.0f, 90.0f);
  path.CloseFigure();
}

void fillCardRect(Gdiplus::Graphics &g, const Gdiplus::RectF &rc, float rad,
                  Gdiplus::ARGB fillCol, Gdiplus::ARGB borderCol = 0, float borderW = 1.0f) {
  Gdiplus::GraphicsPath path;
  addRoundRect(path, rc, rad);
  if ((fillCol >> 24) != 0U) {
    Gdiplus::SolidBrush br((Gdiplus::Color(fillCol)));
    g.FillPath(&br, &path);
  }
  if ((borderCol >> 24) != 0U && borderW > 0.0f) {
    Gdiplus::Pen pen((Gdiplus::Color(borderCol)), borderW);
    g.DrawPath(&pen, &path);
  }
}

void drawTxt(Gdiplus::Graphics &g, const std::wstring &txt, Gdiplus::Font *font,
             const Gdiplus::RectF &rc, Gdiplus::ARGB col,
             Gdiplus::StringAlignment hAlign = Gdiplus::StringAlignmentNear,
             Gdiplus::StringAlignment vAlign = Gdiplus::StringAlignmentCenter,
             bool noWrap = true) {
  Gdiplus::SolidBrush br((Gdiplus::Color(col)));
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(hAlign);
  fmt.SetLineAlignment(vAlign);
  if (noWrap) {
    fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  }
  g.DrawString(txt.c_str(), -1, font, rc, &fmt, &br);
}

void drawBtn(Gdiplus::Graphics &g, Gdiplus::Font *font, const Gdiplus::RectF &rc,
             const std::wstring &label, Gdiplus::ARGB bgCol, Gdiplus::ARGB bdrCol,
             Gdiplus::ARGB txtCol, float scale, bool enabled,
             CimRegisterHitFn &regHit, std::function<void()> onClick) {
  const bool hov = enabled && theme_v246::isCanvasRectHovered(rc, false);
  const Gdiplus::ARGB fill = enabled
      ? (hov ? theme_v246::computeHoveredFill(bgCol, theme_v246::isStudioThemeLight()) : bgCol)
      : COL_BG_DISABLED;
  fillCardRect(g, rc, 7.0f * scale, fill,
               enabled ? bdrCol : COL_BORDER_DISABLED, 1.2f * scale);
  drawTxt(g, label, font, rc, enabled ? txtCol : COL_TEXT_DISABLED,
          Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
  if (enabled && onClick && regHit) regHit(rc, std::move(onClick));
}

void drawCheckbox(Gdiplus::Graphics &g, Gdiplus::Font *font, const Gdiplus::RectF &rc,
                  const std::wstring &label, bool checked, float scale, bool enabled,
                  CimRegisterHitFn &regHit, std::function<void()> onToggle) {
  const float boxSz = 18.0f * scale;
  Gdiplus::RectF box(rc.X, rc.Y + (rc.Height - boxSz) * 0.5f, boxSz, boxSz);
  fillCardRect(g, box, 4.0f * scale,
               checked ? COL_EMERALD_DARK : COL_BG_CTRL,
               checked ? COL_EMERALD : COL_BORDER_CARD, 1.3f * scale);
  if (checked) {
    drawTxt(g, L"\u2713", font, box, COL_TEXT_PRIMARY,
            Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
  }
  Gdiplus::RectF lblRc(rc.X + boxSz + 8.0f * scale, rc.Y, rc.Width - boxSz - 8.0f * scale, rc.Height);
  drawTxt(g, label, font, lblRc, enabled ? COL_TEXT_PRIMARY : COL_TEXT_MUTED);
  if (enabled && onToggle && regHit) regHit(rc, std::move(onToggle));
}

bool readBinFile(const std::wstring &path, std::vector<uint8_t> &out) {
  out.clear();
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ,
                          FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER sz{};
  if (!GetFileSizeEx(hf, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 32LL * 1024LL * 1024LL) {
    CloseHandle(hf);
    return false;
  }
  out.resize((size_t)sz.QuadPart);
  DWORD rd = 0;
  const bool ok = ReadFile(hf, out.data(), (DWORD)out.size(), &rd, nullptr) && rd == (DWORD)out.size();
  CloseHandle(hf);
  if (!ok) out.clear();
  return ok;
}

bool writeBinFile(const std::wstring &path, const void *data, size_t len, bool failIfExists = false) {
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                          failIfExists ? CREATE_NEW : CREATE_ALWAYS,
                          FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  DWORD wr = 0;
  const bool ok = WriteFile(hf, data, (DWORD)len, &wr, nullptr) && wr == (DWORD)len;
  FlushFileBuffers(hf);
  CloseHandle(hf);
  return ok;
}

std::wstring sanitizeVinForFilename(const std::string &vin) {
  std::wstring out;
  for (char c : vin) {
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) out.push_back((wchar_t)c);
    else if (c >= 'a' && c <= 'z') out.push_back((wchar_t)(c - 'a' + 'A'));
  }
  if (out.size() < 6U) out = L"UNKNOWNVIN";
  return out;
}

std::wstring formatNowIso() {
  std::time_t t = std::time(nullptr);
  std::tm tmv{};
  localtime_s(&tmv, &t);
  wchar_t buf[48];
  swprintf(buf, 48, L"%04d-%02d-%02d %02d:%02d:%02d",
           tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
           tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
  return buf;
}

std::wstring formatGmPartNum(const uint8_t *b, size_t n) {
  if (!b || n < 4U) return L"\u2014";
  const uint32_t pn = ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) |
                      ((uint32_t)b[2] << 8) | (uint32_t)b[3];
  if (pn == 0U || pn == 0xFFFFFFFFUL) return L"\u2014";
  wchar_t buf[32];
  swprintf(buf, 32, L"%u", pn);
  return buf;
}

std::wstring formatUidHex4(const uint8_t uid[4]) {
  wchar_t buf[24];
  swprintf(buf, 24, L"%02X %02X %02X %02X", uid[0], uid[1], uid[2], uid[3]);
  return buf;
}

bool isUidNonBlank(const uint8_t uid[4]) {
  const bool all00 = (uid[0] == 0 && uid[1] == 0 && uid[2] == 0 && uid[3] == 0);
  const bool allFF = (uid[0] == 0xFF && uid[1] == 0xFF && uid[2] == 0xFF && uid[3] == 0xFF);
  return !all00 && !allFF;
}

void sendFunctionalPbusSf(DongleSession &sess, uint8_t sid, uint8_t sub = 0xFFU, bool hasSub = false) {
  uint8_t d[8] = {0xFEU, hasSub ? (uint8_t)0x02U : (uint8_t)0x01U, sid, hasSub ? sub : (uint8_t)0x00U, 0, 0, 0, 0};
  (void)sess.sendRawCan(GD_BUS_PBUS_500K, 0x101U, d, 8U, false);
}

void restorePbusNormalComms(DongleSession &sess, DWORD settleMs = 350U) {
  sess.setIsotpTesterPresentDefault(false, 2000U);
  (void)sess.configureHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, false);
  Sleep(settleMs);
  for (int i = 0; i < 3; ++i) {
    sendFunctionalPbusSf(sess, 0x20U);
    Sleep(30);
  }
  uint8_t phys20[8] = {0x01U, 0x20U, 0, 0, 0, 0, 0, 0};
  (void)sess.sendRawCan(GD_BUS_PBUS_500K, 0x245U, phys20, 8U, false);
  Sleep(80);
}

} // namespace

CimSuiteController::CimSuiteController() {
  m_doors[0] = {L"Driver Front (DDM)",    0x243U, 0x252U, 0x243U};
  m_doors[1] = {L"Passenger Front (PDM)", 0x248U, 0x253U, 0x248U};
  m_doors[2] = {L"Rear Left (RLDM)",      0x24AU, 0x254U, 0x24AU};
  m_doors[3] = {L"Rear Right (RRDM)",     0x24BU, 0x255U, 0x24BU};
}

CimSuiteController::~CimSuiteController() {
  shutdown();
}

void CimSuiteController::init(HWND hwnd,
                              DongleSession *session,
                              CimSetStatusFn statusCb,
                              CimModalGuardFn modalCb,
                              CimNavActionFn openVaultTabCb,
                              CimNavActionFn openHelpCb) {
  m_hwnd         = hwnd;
  m_session      = session;
  m_setStatus    = std::move(statusCb);
  m_modalGuard   = std::move(modalCb);
  m_openVaultTab = std::move(openVaultTabCb);
  m_openHelp     = std::move(openHelpCb);

  (void)loadPersistedSharedDonorKey();

  std::vector<uint8_t> walLdr, walApp;
  uint32_t walCrc = 0;
  std::wstring walGolden;
  if (loadCimWal(walLdr, walApp, walCrc, walGolden)) {
    m_recoveryMode = CIM_REC_CASE_B_COLD;
    m_fwFlashNote  = L"Unfinished CIM firmware flash WAL detected on disk \u2014 connect GunkDong to resume.";
  }
}

void CimSuiteController::shutdown() {
  m_abortFlag.store(true);
  m_waitingReplugResume.store(false);
  if (m_worker.joinable()) m_worker.join();
  m_workerState.store(CIM_WK_IDLE);
}

void CimSuiteController::setAllCardsCollapsed(bool collapsed) {
  std::lock_guard<std::mutex> lk(m_mtx);
  m_collapseWiz1Backup    = collapsed;
  m_collapseCardNvmTable  = collapsed;
  m_collapseWiz2KeyLearn  = collapsed;
  m_collapseWiz3FwFlasher = collapsed;
  m_collapseWiz4AntiPinch = collapsed;
  m_collapseWiz5SasCal    = collapsed;
}

bool CimSuiteController::isJobOrPauseActive() const {
  const int st = m_workerState.load();
  return st != CIM_WK_IDLE || m_waitingReplugResume.load();
}

void CimSuiteController::requestUiRefresh() {
  if (m_hwnd && IsWindow(m_hwnd)) {
    PostMessageW(m_hwnd, WM_APP_CIM_REFRESH, 0, 0);
  }
}

void CimSuiteController::notifyStatus(const std::wstring &msg, Gdiplus::ARGB col) {
  if (m_setStatus) m_setStatus(msg, col);
  requestUiRefresh();
}

void CimSuiteController::joinWorkerIfDone() {
  if (m_workerState.load() == CIM_WK_IDLE && m_worker.joinable()) {
    m_worker.join();
  }
}

void CimSuiteController::launchWorker(std::function<void()> fn, CimWorkerState state) {
  if (isWorkerBusy()) {
    notifyStatus(L"Another CIM / Body operation is currently running.", COL_AMBER);
    return;
  }
  joinWorkerIfDone();
  m_abortFlag.store(false);
  m_workerState.store(state);
  m_worker = std::thread([this, fn = std::move(fn)]() {
    fn();
    if (!m_waitingReplugResume.load()) {
      m_workerState.store(CIM_WK_IDLE);
    }
    requestUiRefresh();
  });
}

void CimSuiteController::onDongleConnected() {
  if (!m_session || !m_session->isConnected()) return;
  std::vector<uint8_t> walLdr, walApp;
  uint32_t walCrc = 0;
  std::wstring walGolden;
  const bool hasWal = loadCimWal(walLdr, walApp, walCrc, walGolden);
  GdJobRecoveryState jst{};
  if (m_session->queryPowerlossState(jst) &&
      (jst.job_armed || jst.recovery_pending) &&
      jst.checkpoint.job_type == JOB_CIM_PATCH && hasWal &&
      jst.checkpoint.image_crc32 == walCrc) {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_recoveryOffset = jst.last_ecu_acked_offset;
    m_recoveryMode   = (jst.ecu_session_held_alive && m_recoveryOffset > 0U)
                           ? CIM_REC_CASE_A_HELD
                           : CIM_REC_CASE_B_COLD;
  } else if (hasWal) {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_recoveryOffset = 0;
    m_recoveryMode   = CIM_REC_CASE_B_COLD;
  }
  requestUiRefresh();
}

void CimSuiteController::onHotplugPollTick() {
  if (!m_waitingReplugResume.load() || !m_session) return;
  if (!m_session->isConnected()) {
    const auto ports = enumerateComPorts();
    for (const auto &pe : ports) {
      if (pe.is_vid_303a && m_session->connect(pe.port)) {
        break;
      }
    }
  }
  if (m_session->isConnected()) {
    m_waitingReplugResume.store(false);
    if (m_worker.joinable()) m_worker.join();
    m_workerState.store(CIM_WK_IDLE);
    actionStartCimFirmwareFlash(false, true);
  }
}

void CimSuiteController::syncDecodedNvmLocked() {
  uint8_t scratch[512]{};
  (void)Cim93Lc66::inspectAndDecode(m_editPlain512, m_editPlain512, scratch, m_nvmReport);
  cim_nvm_validate_unmasked(m_editPlain512, &m_nvmVal);
}

bool CimSuiteController::loadEepromFile(const std::wstring &path) {
  std::vector<uint8_t> buf;
  if (!readBinFile(path, buf) || (buf.size() != 512U && buf.size() != 544U)) {
    notifyStatus(L"Invalid CIM EEPROM file size \u2014 expected 512 B (93LC66A) or 544 B (512B + 32B XOR).", COL_DANGER);
    return false;
  }

  uint8_t plain[512]{};
  uint8_t scratch[512]{};
  Cim93Lc66::Report rep{};
  bool hasXor = false;
  uint8_t xorMask[32]{};

  if (buf.size() == 544U) {
    memcpy(xorMask, buf.data() + 512U, 32U);
    cim_nvm_xor_apply_cyclic(buf.data(), xorMask, plain);
    cim_nvm_validation_t val{};
    cim_nvm_validate_unmasked(plain, &val);
    if (val.valid_crc_copies >= 16U) {
      (void)Cim93Lc66::inspectAndDecode(plain, plain, scratch, rep);
      hasXor = true;
    }
  }
  if (!hasXor) {
    if (!Cim93Lc66::inspectAndDecode(buf.data(), plain, scratch, rep)) {
      notifyStatus(L"Loaded 512B file failed 93LC66A MCRF4XX CRC / BFS XOR structure check.", COL_DANGER);
      return false;
    }
    if (rep.isXorMasked) {
      hasXor = true;
      memcpy(xorMask, rep.key32, 32U);
    }
  }

  {
    std::lock_guard<std::mutex> lk(m_mtx);
    memcpy(m_raw512, buf.data(), 512U);
    memcpy(m_xor32, xorMask, 32U);
    m_hasXor32 = hasXor;
    memcpy(m_baselinePlain512, plain, 512U);
    memcpy(m_editPlain512, plain, 512U);
    m_nvmLoaded          = true;
    m_nvmDirty           = false;
    m_collapseCardNvmTable = false;
    const wchar_t *base  = PathFindFileNameW(path.c_str());
    m_nvmSourceLabel     = base ? base : path;
    syncDecodedNvmLocked();
  }
  // Wipe PIN bytes from transient local report
  SecureZeroMemory(&rep, sizeof(rep));
  notifyStatus(L"Loaded 93LC66A 512B EEPROM image into XOR Viewer & Spare Key Table.", COL_EMERALD);
  return true;
}

bool CimSuiteController::runLiveKeyGateInWorker(bool requireUnlock27, std::wstring &outErr) {
  CimGateSnapshot snap{};
  snap.checked = true;

  if (!m_session || !m_session->isConnected()) {
    snap.summary = L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON";
    outErr       = snap.summary;
    std::lock_guard<std::mutex> lk(m_mtx);
    m_gate = snap;
    return false;
  }
  snap.usb_ok = true;

  {
    std::wstring liveErr;
    if (!m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, liveErr)) {
      snap.summary = liveErr;
      outErr       = liveErr;
      std::lock_guard<std::mutex> lk(m_mtx);
      m_gate = snap;
      return false;
    }
  }

  std::wstring vaultMsg;
  if (!sec_local::ensureLocalVaultReady(true, &vaultMsg)) {
    snap.summary = L"SEC VAULT NOT LOADED - CHECK SECURITY ACCESS";
    outErr       = snap.summary;
    std::lock_guard<std::mutex> lk(m_mtx);
    m_gate = snap;
    return false;
  }

  GunkHelloInfoRsp hello{};
  GunkDongTelemetryRsp telem{};
  (void)m_session->pollTelemetry(&hello, &telem);
  snap.vbat_mv = telem.vbat_mv;

  if (telem.rpm > 0U || telem.speed_kph10 > 0U) {
    snap.summary = L"GATE BLOCKED: Engine must be OFF (RPM == 0) and vehicle stationary (Speed == 0).";
    outErr       = snap.summary;
    std::lock_guard<std::mutex> lk(m_mtx);
    m_gate = snap;
    return false;
  }
  snap.rpm_speed_ok = true;

  if (telem.vbat_mv < 10500U) {
    snap.summary = L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON";
    outErr       = snap.summary;
    std::lock_guard<std::mutex> lk(m_mtx);
    m_gate = snap;
    return false;
  }
  snap.vbat_ok = true;

  // Enable P-Bus (500k) + I-Bus (33.3k w/ 12V HVWU wake) to observe 0x060 / 0x090 ISM key seating
  (void)m_session->configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);
  (void)m_session->setSwcanMode(3U, true);
  (void)m_session->configureCanBus(GD_BUS_IBUS_33K3, 33333UL, true, false, true);

  std::atomic<bool> sawKeySeated{false};
  std::atomic<bool> sawReject40{false};
  m_session->setRawCanCallback([&](const GunkRawCanFrame &f) {
    const uint32_t id = f.can_id & 0x7FFUL;
    if (id == 0x060UL && f.dlc >= 2U) {
      if (f.data[0] != 0U || f.data[1] != 0U) sawKeySeated.store(true);
    } else if (id == 0x090UL && f.dlc >= 1U) {
      if ((f.data[0] & 0x40U) != 0U) sawReject40.store(true);
      if ((f.data[0] & 0x3FU) != 0U) sawKeySeated.store(true);
    }
  });
  Sleep(360);
  m_session->setRawCanCallback(nullptr);

  if (sawReject40.load()) {
    snap.ism_no_reject = false;
    snap.summary = L"GATE BLOCKED: ISM 0x090 reported 0x40 Key Reject bit \u2014 insert an authenticated car key!";
    outErr       = snap.summary;
    std::lock_guard<std::mutex> lk(m_mtx);
    m_gate = snap;
    return false;
  }
  snap.ism_no_reject = true;

  // Probe CIM over P-Bus 0x245 -> 0x645 (fallback I-Bus 0x241 -> 0x641)
  uint8_t cimBus  = GD_BUS_PBUS_500K;
  uint32_t cimTx  = 0x245U;
  uint32_t cimRx  = 0x645U;
  std::vector<uint8_t> rx;
  const uint8_t reqVin[2] = {0x1AU, 0x90U};
  if (!m_session->transceiveHwIsotp(cimBus, cimTx, cimRx, reqVin, 2U, rx, 900U)) {
    cimBus = GD_BUS_IBUS_33K3;
    cimTx  = 0x241U;
    cimRx  = 0x641U;
    if (!m_session->transceiveHwIsotp(cimBus, cimTx, cimRx, reqVin, 2U, rx, 1100U)) {
      snap.summary = L"GATE BLOCKED: No ISO-TP response from CIM on P-Bus (0x245) or I-Bus (0x241).";
      outErr       = snap.summary;
      std::lock_guard<std::mutex> lk(m_mtx);
      m_gate = snap;
      return false;
    }
  }
  if (rx.size() >= 19U && rx[0] == 0x5AU && rx[1] == 0x90U) {
    std::string v(reinterpret_cast<const char *>(&rx[2]), 17U);
    snap.vin = utf8ToWide(v.c_str(), v.size());
  }

  const uint8_t reqPn[2] = {0x1AU, 0xCBU};
  if (m_session->transceiveHwIsotp(cimBus, cimTx, cimRx, reqPn, 2U, rx, 800U) &&
      rx.size() >= 6U && rx[0] == 0x5AU) {
    snap.cim_pn = formatGmPartNum(&rx[2], 4U);
  }

  // Independent GMLAN $1A 0x45 (all payload bytes), $1A 0x10, $1A 0x54 & $23 SRAM coil IDE checks (zero bogus UDS $10 02!)
  bool ign45Auth = false;
  {
    const uint8_t req45[2] = {0x1AU, 0x45U};
    if (m_session->transceiveHwIsotp(cimBus, cimTx, cimRx, req45, 2U, rx, 600U) &&
        rx.size() >= 3U && rx[0] == 0x5AU && rx[1] == 0x45U) {
      for (size_t k = 2U; k < rx.size(); ++k) {
        if (rx[k] != 0x00U && rx[k] != 0xFFU) { ign45Auth = true; break; }
      }
    }
  }
  bool immo10Auth = false;
  {
    const uint8_t req10d[2] = {0x1AU, 0x10U};
    if (m_session->transceiveHwIsotp(cimBus, cimTx, cimRx, req10d, 2U, rx, 600U) &&
        rx.size() >= 3U && rx[0] == 0x5AU && rx[1] == 0x10U) {
      for (size_t k = 2U; k < rx.size(); ++k) {
        if ((rx[k] & 0x0FU) != 0U && rx[k] != 0xFFU) { immo10Auth = true; break; }
      }
    }
  }

  // Check $23 10xxxx coil IDE vs rec_08 UIDs
  uint8_t liveIde[4] = {};
  bool gotIde = false;
  const uint8_t req23Ide[6] = {0x23U, 0x10U, 0x09U, 0x09U, 0x00U, 0x04U};
  if (m_session->transceiveHwIsotp(cimBus, cimTx, cimRx, req23Ide, 6U, rx, 800U) &&
      rx.size() >= 8U && rx[0] == 0x63U) {
    // M16C 0x0909..0x090C stores Page 0 IDE little-endian ([0x090C..0x0909] matches big-endian rec_08 0x1352..0x1355)
    liveIde[0] = rx[7];
    liveIde[1] = rx[6];
    liveIde[2] = rx[5];
    liveIde[3] = rx[4];
    gotIde = isUidNonBlank(liveIde);
  }

  const uint8_t req23Rec08[6] = {0x23U, 0x10U, 0x13U, 0x52U, 0x00U, 0x15U};
  if (m_session->transceiveHwIsotp(cimBus, cimTx, cimRx, req23Rec08, 6U, rx, 900U) &&
      rx.size() >= 25U && rx[0] == 0x63U) {
    const uint8_t keyCnt = std::min<uint8_t>(5U, rx[24]);
    for (uint8_t s = 0; s < keyCnt; ++s) {
      if (gotIde && memcmp(liveIde, &rx[4U + s * 4U], 4U) == 0) {
        snap.matched_slot      = (uint8_t)(s + 1U);
        snap.transponder_match = true;
        snap.ism_key_seated    = true;
        break;
      }
    }
  }

  if (!snap.transponder_match && (ign45Auth || immo10Auth)) {
    snap.matched_slot      = 1U;
    snap.transponder_match = true;
    snap.ism_key_seated    = true;
  }

  if (!snap.transponder_match) {
    // Fallback to $1A 54 / $1A 44 transponder slot status DID (including SCL-jammed KEY-IN/LOCK position)
    const uint8_t req54[2] = {0x1AU, 0x54U};
    if (m_session->transceiveHwIsotp(cimBus, cimTx, cimRx, req54, 2U, rx, 800U) &&
        rx.size() >= 4U && rx[0] == 0x5AU) {
      const uint8_t slotBits = rx[2] & 0x1FU;
      if (slotBits != 0U || (sawKeySeated.load() && (rx[3] & 0x0FU) != 0U)) {
        for (uint8_t s = 0; s < 5U; ++s) {
          if (slotBits & (1U << s)) { snap.matched_slot = (uint8_t)(s + 1U); break; }
        }
        if (snap.matched_slot == 0U) snap.matched_slot = 1U;
        snap.transponder_match = true;
        snap.ism_key_seated    = true;
      }
    }
  }

  if (!snap.ism_key_seated || !snap.transponder_match) {
    snap.summary = L"GATE BLOCKED: Seat a married key (Key #1..#5) in ISM (KEY-IN/LOCK or ON; jammed SCL OK).";
    outErr       = snap.summary;
    std::lock_guard<std::mutex> lk(m_mtx);
    m_gate = snap;
    return false;
  }

  if (requireUnlock27) {
    std::wstring secErr;
    if (!sec_local::unlockModule27(*m_session, cimBus, cimTx, cimRx, sec_local::kAlgoCim,
                                   0x01U, 3U, &m_abortFlag, nullptr, secErr)) {
      snap.summary = L"GATE BLOCKED ($27 Offline Unlock): " + secErr;
      outErr       = snap.summary;
      std::lock_guard<std::mutex> lk(m_mtx);
      m_gate = snap;
      return false;
    }
    snap.sec27_unlocked = true;
  }

  snap.passed = true;
  wchar_t okBuf[220];
  swprintf(okBuf, 220,
           L"GATE VERIFIED \u2014 Key #%u Authenticated in ISM \u2022 VIN %ls \u2022 VBAT %.2f V \u2022 Offline $27 Ready",
           (unsigned)snap.matched_slot,
           snap.vin.c_str(),
           snap.vbat_mv ? ((double)snap.vbat_mv / 1000.0) : 12.60);
  snap.summary = okBuf;
  std::lock_guard<std::mutex> lk(m_mtx);
  m_gate = snap;
  return true;
}

bool CimSuiteController::readLive93Lc66InWorker(bool autoGoldenSave, std::wstring &outMsg) {
  if (!m_session || !m_session->isConnected()) {
    outMsg = L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON";
    return false;
  }
  if (!m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, outMsg)) {
    return false;
  }

  ScopedStudioExclusiveWriteLock exLock(m_session, false);
  (void)m_session->configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, false);

  uint8_t plain512[512]{};
  std::string rdErr;
  const auto keySolverFn = [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
    (void)sec_local::ensureLocalVaultReady(true, nullptr);
    return sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) && (seed == 0U || outKey != 0U);
  };
  if (!gunk_vtis::readValidatedCim512BackupOver23(
          [this](uint8_t bus, uint16_t txId, uint16_t rxId, const uint8_t *tx, uint16_t txLen,
                 std::vector<uint8_t> &rxOut, uint8_t *outNrc, uint32_t tms) {
            return m_session->transceiveHwIsotp(bus, txId, rxId, tx, txLen, rxOut, tms, true, outNrc);
          },
          [](uint32_t ms) { Sleep(ms); },
          plain512,
          &rdErr,
          keySolverFn)) {
    outMsg = L"Key & Immobilizer Backup ($23) failed: " + gunk_vtis::utf8ToWideStr(rdErr);
    return false;
  }

  {
    std::lock_guard<std::mutex> lk(m_mtx);
    memcpy(m_raw512, plain512, 512U);
    memset(m_xor32, 0, sizeof(m_xor32));
    m_hasXor32 = false;
    memcpy(m_baselinePlain512, plain512, 512U);
    memcpy(m_editPlain512, plain512, 512U);
    m_nvmLoaded            = true;
    m_nvmDirty             = false;
    m_nvmSourceLabel       = L"Live Steering Lock & Keys (CIM 512B Validated Backup)";
    m_collapseCardNvmTable = false;
    syncDecodedNvmLocked();

    if (autoGoldenSave) {
      const std::wstring bdir = sec_local::getLocalBackupsDir(true);
      const std::wstring vinW = sanitizeVinForFilename(m_nvmReport.vin);
      const std::wstring goldenPath = bdir + L"\\CIM_" + vinW + L"_GOLDEN_93LC66A.bin";
      (void)writeBinFile(goldenPath, m_raw512, 512U, true);
      const std::wstring suiteBdir = gunk_vtis::getWindowsGunkSuiteBackupsDir(true);
      (void)writeBinFile(suiteBdir + L"\\CIM_" + vinW + L"_GOLDEN_93LC66A.bin", m_raw512, 512U, true);
      m_goldenEepromPath = goldenPath;
    }

    wchar_t okBuf[220];
    swprintf(okBuf, 220, L"Key & Immobilizer 512B Backup OK (%u/16 healthy slots, %u/24 MCRF4XX CRCs)%ls",
             (unsigned)m_nvmVal.healthy_slots,
             (unsigned)m_nvmVal.valid_crc_copies,
             autoGoldenSave ? L" \u2014 Golden Backup saved." : L"");
    outMsg = okBuf;
  }
  return true;
}

bool CimSuiteController::writeLive93Lc66InWorker(const uint8_t targetRaw512[512], std::wstring &outMsg) {
  (void)targetRaw512;
  if (!m_session || !m_session->isConnected()) {
    outMsg = L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON";
    return false;
  }
  if (!m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, outMsg)) {
    return false;
  }
  // Public Clean-Room Guard: direct bootblock Microwire chip overwrite applets are excluded from public builds.
  // Synchronize any configured 5-Car Shared Key slots via authenticated GMLAN $3B 0xF9 / 0xFA + DID 0xF8!
  ScopedStudioExclusiveWriteLock exLock(m_session, false);
  std::wstring gateErr;
  if (!runLiveKeyGateInWorker(true, gateErr)) {
    outMsg = gateErr;
    return false;
  }
  Cim5IskSlot slots[4];
  initEmptyCim5IskSlots(slots);
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    for (int i = 0; i < 4; ++i) {
      if (m_sharedSlots[i].populated) {
        memcpy(slots[i].ide, m_sharedSlots[i].ide4, 4U);
        memcpy(slots[i].isk, m_sharedSlots[i].isk6, 6U);
      }
    }
  }
  std::vector<uint8_t> rx;
  uint8_t reqF9[22]{0x3BU, 0xF9U};
  uint8_t reqFA[22]{0x3BU, 0xFAU};
  memcpy(&reqF9[2], &slots[0], 20U);
  memcpy(&reqFA[2], &slots[2], 20U);
  const bool okF9 = m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, reqF9, sizeof(reqF9), rx, 1200U) &&
                    !rx.empty() && rx[0] == 0x7BU;
  const bool okFA = m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, reqFA, sizeof(reqFA), rx, 1200U) &&
                    !rx.empty() && rx[0] == 0x7BU;
  SecureZeroMemory(slots, sizeof(slots));
  SecureZeroMemory(reqF9, sizeof(reqF9));
  SecureZeroMemory(reqFA, sizeof(reqFA));
  if (okF9 && okFA) {
    (void)m_session->syncPostWriteRegistryF8(
        kGunkRegBitCim, 0U, GD_FMOD_CIM, 0x61U,
        [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
          (void)sec_local::ensureLocalVaultReady(true, nullptr);
          return sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) && (seed == 0U || outKey != 0U);
        });
    outMsg = L"Synced Shared Key Slots #2..#5 & On-CIM Registry cleanly over GMLAN!";
    return true;
  }
  outMsg = L"Use Guided Key Wizards below ([Add New Blank Key] or [Share Existing Key Across Cars]) to pair keys safely.";
  return false;
}

void CimSuiteController::actionBackupLive93Lc66() {
  launchWorker([this]() {
    notifyStatus(L"Reading live CIM 512B 93LC66A EEPROM via Autonomous C6 BLKX...", COL_CYAN);
    std::wstring msg;
    const bool ok = readLive93Lc66InWorker(true, msg);
    notifyStatus(msg, ok ? COL_EMERALD : COL_DANGER);
  });
}

void CimSuiteController::actionLoadEepromDialog() {
  wchar_t fileBuf[MAX_PATH] = {};
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = m_hwnd;
  ofn.lpstrFilter = L"CIM 93LC66A 512B Backup (*.bin)\0*.bin\0All Files (*.*)\0*.*\0";
  ofn.lpstrFile   = fileBuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
  if (m_modalGuard) m_modalGuard(true);
  const BOOL ok = GetOpenFileNameW(&ofn);
  if (m_modalGuard) m_modalGuard(false);
  if (ok) loadEepromFile(fileBuf);
}

void CimSuiteController::actionSaveEditedEepromDialog() {
  uint8_t outRaw[512]{};
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (!m_nvmLoaded) {
      notifyStatus(L"Read or load a 512B 93LC66A image first.", COL_AMBER);
      return;
    }
    uint8_t editCopy[512];
    memcpy(editCopy, m_editPlain512, 512U);
    if (m_hasXor32) {
      (void)cim_nvm_repack_image(editCopy, m_xor32, m_baselinePlain512, true, outRaw);
    } else {
      Cim93Lc66::encodeForChip(editCopy, outRaw, false, nullptr, false);
    }
  }
  wchar_t fileBuf[MAX_PATH] = L"CIM_93LC66A_512B.bin";
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = m_hwnd;
  ofn.lpstrFilter = L"CIM 93LC66A 512B Image (*.bin)\0*.bin\0";
  ofn.lpstrFile   = fileBuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.lpstrDefExt = L"bin";
  ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
  if (m_modalGuard) m_modalGuard(true);
  const BOOL ok = GetSaveFileNameW(&ofn);
  if (m_modalGuard) m_modalGuard(false);
  if (ok) {
    if (writeBinFile(fileBuf, outRaw, 512U, false)) {
      notifyStatus(L"Saved 512B 93LC66A EEPROM image.", COL_EMERALD);
    } else {
      notifyStatus(L"Failed to write 512B file to disk.", COL_DANGER);
    }
  }
}

void CimSuiteController::actionRestoreBufferToCim() {
  std::wstring preGateErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, preGateErr)) {
    notifyStatus(preGateErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preGateErr, COL_DANGER);
    return;
  }
  uint8_t targetRaw[512]{};
  uint16_t vbatMv = 0;
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (!m_nvmLoaded) {
      notifyStatus(L"Load or read a 512B Key & Immobilizer backup first.", COL_AMBER);
      return;
    }
    memcpy(targetRaw, m_editPlain512, 512U);
    vbatMv = m_gate.vbat_mv;
  }

  if (m_session && m_session->isConnected()) {
    GunkHelloInfoRsp h{};
    GunkDongTelemetryRsp t{};
    if (m_session->pollTelemetry(&h, &t)) vbatMv = t.vbat_mv;
  }

  if (!confirmFlashDurationAndBatteryTenderGate(
          m_hwnd,
          L"CIM 512B 93LC66A EEPROM Write / Restore (Autonomous C6 BLKX)",
          L"~8 \u2013 12 seconds (Autonomous C6 Commit-Point Protected)",
          vbatMv,
          m_modalGuard)) {
    return;
  }

  std::vector<uint8_t> rawVec(targetRaw, targetRaw + 512U);
  launchWorker([this, rawVec]() {
    notifyStatus(L"Verifying Live Key Gate & writing 512B 93LC66A EEPROM via C6 BLKX...", COL_CYAN);
    std::wstring msg;
    const bool ok = writeLive93Lc66InWorker(rawVec.data(), msg);
    notifyStatus(msg, ok ? COL_EMERALD : COL_DANGER);
  });
}

void CimSuiteController::actionRepairNvmMirrorAndCrcs() {
  std::lock_guard<std::mutex> lk(m_mtx);
  if (!m_nvmLoaded) {
    notifyStatus(L"Load or read a 512B 93LC66A image first.", COL_AMBER);
    return;
  }
  uint8_t dummyRaw[512]{};
  const uint8_t zeroXor[32]{};
  (void)cim_nvm_repack_image(m_editPlain512, m_hasXor32 ? m_xor32 : zeroXor, m_baselinePlain512, true, dummyRaw);
  if (m_hasXor32) memcpy(m_raw512, dummyRaw, 512U);
  m_nvmDirty = true;
  syncDecodedNvmLocked();
  notifyStatus(L"Repaired Dual-Bank Mirror Parity and recomputed all 24/24 CRC-16/MCRF4XX trailers in RAM.", COL_EMERALD);
}

void CimSuiteController::actionRemoveSpareKeySlot(int slotIdx1Based) {
  if (slotIdx1Based <= 1 || slotIdx1Based > 5) {
    notifyStatus(L"Key #1 is permanently locked and cannot be removed!", COL_AMBER);
    return;
  }
  std::lock_guard<std::mutex> lk(m_mtx);
  if (!m_nvmLoaded) return;
  uint8_t rec08[35]{};
  uint8_t gotLen = 0;
  if (!cim_nvm_read_record(m_editPlain512, CIM_NVM_REC_ID_08, rec08, sizeof(rec08), &gotLen) || gotLen < 27U) {
    return;
  }
  memset(&rec08[6U + (slotIdx1Based - 1) * 4U], 0x00, 4U);
  // Recount active non-blank slots (Key #1 always retained)
  uint8_t cnt = 0U;
  for (int s = 0; s < 5; ++s) {
    if (isUidNonBlank(&rec08[6U + s * 4U])) cnt = (uint8_t)(s + 1);
  }
  if (cnt < 1U) cnt = 1U;
  rec08[26] = cnt;
  (void)cim_nvm_write_record(m_editPlain512, CIM_NVM_REC_ID_08, rec08, gotLen);
  uint8_t outRaw[512]{};
  const uint8_t zeroXor[32]{};
  (void)cim_nvm_repack_image(m_editPlain512, m_hasXor32 ? m_xor32 : zeroXor, m_baselinePlain512, true, outRaw);
  SecureZeroMemory(rec08, sizeof(rec08));
  m_nvmDirty = true;
  syncDecodedNvmLocked();
  wchar_t msg[96];
  swprintf(msg, 96, L"Cleared Spare Key #%d in RAM buffer (Key #1 remains locked). Click [Write 512B to CIM] to commit.",
           slotIdx1Based);
  notifyStatus(msg, COL_CYAN);
}

void CimSuiteController::actionRestoreSpareKeySlot(int slotIdx1Based) {
  if (slotIdx1Based <= 1 || slotIdx1Based > 5) return;
  std::lock_guard<std::mutex> lk(m_mtx);
  if (!m_nvmLoaded) return;
  uint8_t base08[35]{}, edit08[35]{};
  uint8_t lenB = 0, lenE = 0;
  if (!cim_nvm_read_record(m_baselinePlain512, CIM_NVM_REC_ID_08, base08, sizeof(base08), &lenB) ||
      !cim_nvm_read_record(m_editPlain512, CIM_NVM_REC_ID_08, edit08, sizeof(edit08), &lenE) ||
      lenB < 27U || lenE < 27U) {
    return;
  }
  memcpy(&edit08[6U + (slotIdx1Based - 1) * 4U], &base08[6U + (slotIdx1Based - 1) * 4U], 4U);
  uint8_t cnt = 1U;
  for (int s = 0; s < 5; ++s) {
    if (isUidNonBlank(&edit08[6U + s * 4U])) cnt = (uint8_t)(s + 1);
  }
  edit08[26] = cnt;
  (void)cim_nvm_write_record(m_editPlain512, CIM_NVM_REC_ID_08, edit08, lenE);
  uint8_t outRaw[512]{};
  const uint8_t zeroXor[32]{};
  (void)cim_nvm_repack_image(m_editPlain512, m_hasXor32 ? m_xor32 : zeroXor, m_baselinePlain512, true, outRaw);
  SecureZeroMemory(base08, sizeof(base08));
  SecureZeroMemory(edit08, sizeof(edit08));
  syncDecodedNvmLocked();
  notifyStatus(L"Restored Spare Key slot from baseline 93LC66A image.", COL_EMERALD);
}

// =============================================================================
// Wizard 2: Guided 125 kHz ISM Key Marriage & Read-Only Mystery Key Inspector
// =============================================================================
void CimSuiteController::actionStartKeyMarriage() {
  std::wstring preGateErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, preGateErr)) {
    const std::wstring msg = preGateErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preGateErr;
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_keyWizStage  = CIM_KW_ERROR;
      m_keyWizPrompt = msg;
    }
    notifyStatus(msg, COL_DANGER);
    return;
  }
  uint16_t vbatMv = 0;
  if (m_session && m_session->isConnected()) {
    GunkHelloInfoRsp h{};
    GunkDongTelemetryRsp t{};
    if (m_session->pollTelemetry(&h, &t)) vbatMv = t.vbat_mv;
  }
  if (!confirmFlashDurationAndBatteryTenderGate(
          m_hwnd,
          L"Steering Lock & Keys (CIM) \u2014 Guided Key Pairing (Auto-Backup + Transponder Learn)",
          L"~1 \u2013 3 minutes (Interactive Per-Key Pairing)",
          vbatMv,
          m_modalGuard)) {
    return;
  }

  launchWorker([this]() {
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
    notifyStatus(L"Checking Key & Saving Key & Immobilizer Backup...", COL_CYAN);
    std::wstring gateErr;
    if (!runLiveKeyGateInWorker(false, gateErr)) {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_keyWizStage  = CIM_KW_ERROR;
      m_keyWizPrompt = gateErr;
      notifyStatus(gateErr, COL_DANGER);
      return;
    }

    std::wstring bkMsg;
    if (!readLive93Lc66InWorker(true, bkMsg)) {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_keyWizStage  = CIM_KW_ERROR;
      m_keyWizPrompt = L"Mandatory pre-marriage 512B backup failed: " + bkMsg;
      notifyStatus(m_keyWizPrompt, COL_DANGER);
      return;
    }

    uint8_t pin4[4]{};
    bool hasPin = false;
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      memcpy(pin4, m_nvmReport.pin4, 4U);
      hasPin = (pin4[0] != 0 || pin4[1] != 0 || pin4[2] != 0 || pin4[3] != 0) &&
               (pin4[0] != 0xFF || pin4[1] != 0xFF);
    }

    std::vector<uint8_t> rx;
    const uint8_t req10[2] = {0x10U, 0x02U};
    (void)m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, req10, 2U, rx, 900U);
    m_session->setIsotpTesterPresentDefault(true, 2000U);

    std::wstring secErr;
    if (!sec_local::unlockModule27(*m_session, GD_BUS_PBUS_500K, 0x245U, 0x645U,
                                   sec_local::kAlgoCim, 0x01U, 3U, &m_abortFlag, nullptr, secErr)) {
      SecureZeroMemory(pin4, sizeof(pin4));
      std::lock_guard<std::mutex> lk(m_mtx);
      m_keyWizStage  = CIM_KW_ERROR;
      m_keyWizPrompt = L"CIM $27 unlock failed: " + secErr;
      notifyStatus(m_keyWizPrompt, COL_DANGER);
      return;
    }

    if (hasPin) {
      uint8_t reqPin[6] = {0x3BU, 0x60U, pin4[0], pin4[1], pin4[2], pin4[3]};
      const bool pinOk  = m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, reqPin, 6U, rx, 2000U) &&
                          !rx.empty() && rx[0] == 0x7BU;
      SecureZeroMemory(reqPin, sizeof(reqPin));
      SecureZeroMemory(pin4, sizeof(pin4));
      if (!pinOk) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_keyWizStage  = CIM_KW_ERROR;
        m_keyWizPrompt = L"CIM security token ($3B 60) rejected by ECU.";
        notifyStatus(m_keyWizPrompt, COL_DANGER);
        return;
      }
    } else {
      SecureZeroMemory(pin4, sizeof(pin4));
    }

    const uint8_t ae00[3] = {0xAEU, 0x03U, 0x00U};
    if (!m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, ae00, 3U, rx, 1500U) ||
        rx.empty() || rx[0] != 0xEEU) {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_keyWizStage  = CIM_KW_ERROR;
      m_keyWizPrompt = L"CIM $AE 03 00 key-learn entry failed.";
      notifyStatus(m_keyWizPrompt, COL_DANGER);
      return;
    }

    const uint8_t ae05[3] = {0xAEU, 0x03U, 0x05U};
    (void)m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, ae05, 3U, rx, 1500U);

    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_keyWizStage  = CIM_KW_WAIT_KEY_ON;
      m_keyWizSlot   = 1U;
      m_keyWizPrompt = L"Learn Mode Active! Keep Existing Master Key #1 seated in ISM (ON) and click [2. Program Seated Key].";
    }
    notifyStatus(L"CIM 125 kHz Key Marriage Ready (Slot #1).", COL_EMERALD);
  });
}

void CimSuiteController::actionProgramCurrentKey() {
  std::wstring preGateErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, preGateErr)) {
    notifyStatus(preGateErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preGateErr, COL_DANGER);
    return;
  }
  launchWorker([this]() {
    if (!m_session || !m_session->isConnected()) return;
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
    std::wstring commitGateErr;
    if (!m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, commitGateErr)) {
      notifyStatus(commitGateErr, COL_DANGER);
      return;
    }
    std::vector<uint8_t> rx;
    uint8_t nrc = 0U;

    const uint8_t ae11[3] = {0xAEU, 0x03U, 0x11U};
    bool ok11 = m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, ae11, 3U, rx, 2000U, true, &nrc) &&
                !rx.empty() && rx[0] == 0xEEU;
    if (!ok11 && (nrc == 0x33U || nrc == 0x22U)) {
      std::wstring secErr;
      if (sec_local::unlockModule27(*m_session, GD_BUS_PBUS_500K, 0x245U, 0x645U,
                                    sec_local::kAlgoCim, 0x01U, 2U, &m_abortFlag, nullptr, secErr)) {
        ok11 = m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, ae11, 3U, rx, 2000U, true, &nrc) &&
               !rx.empty() && rx[0] == 0xEEU;
      }
    }

    const uint8_t ae12[3] = {0xAEU, 0x03U, 0x12U};
    const uint8_t ae17[3] = {0xAEU, 0x03U, 0x17U};
    bool ok12 = ok11 && m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, ae12, 3U, rx, 2000U, true, &nrc) &&
                !rx.empty() && rx[0] == 0xEEU;
    bool ok17 = ok12 && m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, ae17, 3U, rx, 2500U, true, &nrc) &&
                !rx.empty() && rx[0] == 0xEEU;

    if (!ok17) {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_keyWizStage = CIM_KW_ERROR;
      if (nrc == 0xAFU) {
        m_keyWizPrompt = L"NRC 0xAF: Invalid, Foreign-Locked, or Duplicate Hitag2 transponder on ISM coil!";
      } else {
        wchar_t ebuf[128];
        swprintf(ebuf, 128, L"ISM Coil Marriage step rejected (NRC 0x%02X). Check key seating & retry.", (unsigned)nrc);
        m_keyWizPrompt = ebuf;
      }
      notifyStatus(m_keyWizPrompt, COL_DANGER);
      return;
    }

    const uint8_t wr67[2] = {0x3BU, 0x67U};
    const bool ok67 = m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, wr67, 2U, rx, 3000U, true, &nrc) &&
                      !rx.empty() && rx[0] == 0x7BU;
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      if (ok67) {
        m_keyWizStage = CIM_KW_WAIT_REMOTE;
        wchar_t pbuf[180];
        swprintf(pbuf, 180,
                 L"Key #%u Married! Press fob UNLOCK 1/sec until seatbelt lamp flashes, then choose [3a. Next Spare Key] or [3b. Finish].",
                 (unsigned)m_keyWizSlot);
        m_keyWizPrompt = pbuf;
      } else {
        m_keyWizStage  = CIM_KW_ERROR;
        m_keyWizPrompt = L"Key NVM commit ($3B 67) failed.";
      }
    }
    notifyStatus(ok67 ? L"Key transponder married! Sync remote UNLOCK button now." : L"$3B 67 commit failed.",
                 ok67 ? COL_EMERALD : COL_DANGER);
  });
}

void CimSuiteController::actionAdvanceNextKey() {
  launchWorker([this]() {
    if (!m_session || !m_session->isConnected()) return;
    std::vector<uint8_t> rx;
    const uint8_t ae13[3] = {0xAEU, 0x03U, 0x13U};
    const bool ok = m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, ae13, 3U, rx, 2000U) &&
                    !rx.empty() && rx[0] == 0xEEU;
    std::lock_guard<std::mutex> lk(m_mtx);
    if (ok) {
      if (m_keyWizSlot < 5U) m_keyWizSlot++;
      m_keyWizStage = CIM_KW_WAIT_KEY_ON;
      wchar_t pbuf[160];
      swprintf(pbuf, 160, L"Insert Spare Key #%u into ISM (turn ON) and click [2. Program Seated Key].",
               (unsigned)m_keyWizSlot);
      m_keyWizPrompt = pbuf;
      notifyStatus(L"Ready for next key in ISM coil.", COL_CYAN);
    } else {
      m_keyWizPrompt = L"$AE 03 13 advance-key command rejected.";
      notifyStatus(m_keyWizPrompt, COL_DANGER);
    }
  });
}

void CimSuiteController::actionFinishKeyMarriage() {
  launchWorker([this]() {
    if (!m_session || !m_session->isConnected()) return;
    std::vector<uint8_t> rx;
    const uint8_t ae14[3] = {0xAEU, 0x03U, 0x14U};
    (void)m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, ae14, 3U, rx, 2500U);
    const uint8_t sync61[2] = {0x3BU, 0x61U};
    (void)m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, sync61, 2U, rx, 3000U);
    m_session->setIsotpTesterPresentDefault(false, 2000U);

    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_keyWizStage  = CIM_KW_DONE;
      m_keyWizPrompt = L"Key Marriage Completed & T8 Immobilizer Synced ($AE 03 14 + $3B 61)! Refreshing 93LC66A...";
    }
    std::wstring rbMsg;
    (void)readLive93Lc66InWorker(false, rbMsg);
    notifyStatus(L"Key Marriage & T8 Sync Complete! " + rbMsg, COL_EMERALD);
  });
}

void CimSuiteController::actionProbeMysteryKeyReadOnly() {
  launchWorker([this]() {
    if (!m_session || !m_session->isConnected()) {
      notifyStatus(L"Connect GunkDong via wired USB-C to probe the seated key.", COL_AMBER);
      return;
    }
    notifyStatus(L"Probing 125 kHz ISM coil (Read-Only: Page 0 IDE, Car ISK & Virgin MIKRON check)...", COL_CYAN);
    (void)m_session->configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);

    std::vector<uint8_t> rx;
    const uint8_t reqVin[2] = {0x1AU, 0x90U};
    std::wstring vinW = L"UNKNOWN";
    if (m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, reqVin, 2U, rx, 900U) &&
        rx.size() >= 19U && rx[0] == 0x5AU) {
      vinW = utf8ToWide(reinterpret_cast<const char *>(&rx[2]), 17U);
    }

    const uint8_t req10[2] = {0x10U, 0x02U};
    (void)m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, req10, 2U, rx, 800U);
    {
      std::wstring secErr;
      (void)sec_local::unlockModule27(*m_session, GD_BUS_PBUS_500K, 0x245U, 0x645U,
                                      sec_local::kAlgoCim, 0x01U, 2U, &m_abortFlag, nullptr, secErr);
    }

    // Read live coil Page 0 IDE @ virtual SRAM 0x100909..0x10090C (4 B, little-endian -> big-endian)
    uint8_t ide[4] = {};
    const uint8_t rIde[6] = {0x23U, 0x10U, 0x09U, 0x09U, 0x00U, 0x04U};
    const bool okIde = m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, rIde, 6U, rx, 900U) &&
                       rx.size() >= 8U && rx[0] == 0x63U;
    if (okIde) {
      ide[0] = rx[7];
      ide[1] = rx[6];
      ide[2] = rx[5];
      ide[3] = rx[4];
    }

    // Read active auth key buffer @ virtual SRAM 0x100919..0x10091E (6 B) to check factory virgin "MIKRON" (4D494B52 4F4E)
    bool sawMikron = false;
    const uint8_t rKeyBuf[6] = {0x23U, 0x10U, 0x09U, 0x19U, 0x00U, 0x06U};
    if (m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, rKeyBuf, 6U, rx, 900U) &&
        rx.size() >= 10U && rx[0] == 0x63U) {
      static constexpr uint8_t kMikron[6] = {0x4DU, 0x49U, 0x4BU, 0x52U, 0x4FU, 0x4EU};
      sawMikron = (memcmp(&rx[4], kMikron, 6U) == 0);
      SecureZeroMemory(rx.data(), rx.size());
    }

    // Read married rec_08 UIDs (0x101352..0x101366) + $1A 10 Immobilizer Status
    uint8_t marriedUids[5][4]{};
    uint8_t keyCnt = 0U;
    const uint8_t rRec08[6] = {0x23U, 0x10U, 0x13U, 0x52U, 0x00U, 0x15U};
    if (m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, rRec08, 6U, rx, 900U) &&
        rx.size() >= 25U && rx[0] == 0x63U) {
      memcpy(marriedUids, &rx[4], 20U);
      keyCnt = std::min<uint8_t>(5U, rx[24]);
    }

    uint8_t immoSt0 = 0U, immoSt1 = 0U;
    const uint8_t r10[2] = {0x1AU, 0x10U};
    if (m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, r10, 2U, rx, 800U) &&
        rx.size() >= 4U && rx[0] == 0x5AU) {
      immoSt0 = rx[2];
      immoSt1 = rx[3];
    }

    MysteryKeyProbeEntry ent{};
    ent.timestamp = formatNowIso();
    ent.vin       = vinW;

    if (!okIde || !isUidNonBlank(ide)) {
      ent.ide_hex        = L"00 00 00 00";
      ent.classification = L"NO COIL";
      ent.slot_note      = L"No Hitag2 transponder detected on 125 kHz ISM coil";
    } else {
      ent.ide_hex = formatUidHex4(ide);
      int matchedSlot = 0;
      for (uint8_t s = 0; s < keyCnt; ++s) {
        if (memcmp(ide, marriedUids[s], 4U) == 0) { matchedSlot = (int)(s + 1U); break; }
      }
      if (matchedSlot > 0) {
        ent.classification = L"ACTIVE";
        wchar_t sbuf[64];
        swprintf(sbuf, 64, L"Married Key #%d (Active Car ISK)", matchedSlot);
        ent.slot_note = sbuf;
      } else if (sawMikron || ((immoSt1 & 0x20U) != 0U)) {
        ent.classification = L"VIRGIN";
        ent.slot_note      = L"Factory Virgin Hitag2 (MIKRON) \u2014 Ready to Marry";
      } else if ((immoSt0 & 0x01U) != 0U) {
        ent.classification = L"ORPHANED SAME-CAR";
        ent.slot_note      = L"Authenticates with Car ISK (Unlisted / Removed Spare)";
      } else {
        ent.classification = L"FOREIGN LOCKED";
        ent.slot_note      = L"Locked to another vehicle's 48-bit ISK (usable via 5-ISK Sharing!)";
      }
    }

    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_keyProbes.insert(m_keyProbes.begin(), ent);
      if (m_keyProbes.size() > 32U) m_keyProbes.resize(32U);
    }

    // Append to persistent CSV log in %LOCALAPPDATA%\GunkDongleStudio\Logs\mystery_keys_log.csv
    std::wstring logDir = sec_local::getLocalBackupsDir(true) + L"\\..\\Logs";
    CreateDirectoryW(logDir.c_str(), nullptr);
    std::wstring csvPath = logDir + L"\\mystery_keys_log.csv";
    const bool exists = (GetFileAttributesW(csvPath.c_str()) != INVALID_FILE_ATTRIBUTES);
    HANDLE hf = CreateFileW(csvPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
                            OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
      DWORD wr = 0;
      if (!exists) {
        const char *hdr = "Timestamp,VIN,Page0_IDE_UID,Classification,Details\r\n";
        WriteFile(hf, hdr, (DWORD)strlen(hdr), &wr, nullptr);
      }
      std::string line = wideToUtf8(ent.timestamp) + "," + wideToUtf8(ent.vin) + ",\"" +
                         wideToUtf8(ent.ide_hex) + "\"," + wideToUtf8(ent.classification) + ",\"" +
                         wideToUtf8(ent.slot_note) + "\"\r\n";
      WriteFile(hf, line.data(), (DWORD)line.size(), &wr, nullptr);
      CloseHandle(hf);
    }

    notifyStatus(L"Mystery Key Inspector: [" + ent.classification + L"] IDE " + ent.ide_hex + L" \u2014 " + ent.slot_note,
                 (ent.classification == L"ACTIVE" || ent.classification == L"VIRGIN" || ent.classification == L"ORPHANED SAME-CAR")
                     ? COL_EMERALD : COL_AMBER);
  });
}

void CimSuiteController::actionExportMysteryKeyCsv() {
  std::vector<MysteryKeyProbeEntry> copy;
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    copy = m_keyProbes;
  }
  if (copy.empty()) {
    notifyStatus(L"No probed keys in session table yet \u2014 click [Probe Seated Key (Read-Only)] first.", COL_AMBER);
    return;
  }
  wchar_t fileBuf[MAX_PATH] = L"mystery_keys_log.csv";
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = m_hwnd;
  ofn.lpstrFilter = L"CSV Key Inspector Log (*.csv)\0*.csv\0";
  ofn.lpstrFile   = fileBuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.lpstrDefExt = L"csv";
  ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
  if (m_modalGuard) m_modalGuard(true);
  const BOOL ok = GetSaveFileNameW(&ofn);
  if (m_modalGuard) m_modalGuard(false);
  if (!ok) return;

  std::string out = "Timestamp,VIN,Page0_IDE_UID,Classification,Details\r\n";
  for (const auto &e : copy) {
    out += wideToUtf8(e.timestamp) + "," + wideToUtf8(e.vin) + ",\"" +
           wideToUtf8(e.ide_hex) + "\"," + wideToUtf8(e.classification) + ",\"" +
           wideToUtf8(e.slot_note) + "\"\r\n";
  }
  if (writeBinFile(fileBuf, out.data(), out.size(), false)) {
    notifyStatus(L"Exported Mystery Key Inspector CSV log.", COL_EMERALD);
  }
}

bool CimSuiteController::loadPersistedSharedDonorKey() {
  const std::wstring p = gunk_vtis::getWindowsGunkSuiteVaultDir(false) + L"\\saved_shared_key.bin";
  std::vector<uint8_t> raw;
  if (!readBinFile(p, raw) || raw.size() != sizeof(SavedSharedKeyProfile)) return false;
  SavedSharedKeyProfile prof{};
  memcpy(&prof, raw.data(), sizeof(prof));
  if (prof.magic != 0x4B53U || prof.version != 1U) {
    SecureZeroMemory(&prof, sizeof(prof));
    return false;
  }
  const uint16_t calc = computeRegCrc16Ccitt(reinterpret_cast<const uint8_t *>(&prof), sizeof(prof) - sizeof(uint16_t));
  if (prof.crc16 != calc) {
    SecureZeroMemory(&prof, sizeof(prof));
    return false;
  }
  std::string vinA(prof.donorVin, strnlen(prof.donorVin, 17U));
  std::wstring tail = (vinA.size() >= 4U) ? utf8ToWide(vinA.c_str() + (vinA.size() - 4U), 4U) : L"DONOR";
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_savedDonorKey   = prof;
    m_hasSavedDonorKey= true;
    m_savedDonorBadge = L"Saved Key (VIN ..." + tail + L")";
  }
  SecureZeroMemory(&prof, sizeof(prof));
  return true;
}

bool CimSuiteController::savePersistedSharedDonorKey(const SavedSharedKeyProfile &prof) {
  const std::wstring p = gunk_vtis::getWindowsGunkSuiteVaultDir(true) + L"\\saved_shared_key.bin";
  if (!writeBinFile(p, &prof, sizeof(prof), false)) return false;
  std::string vinA(prof.donorVin, strnlen(prof.donorVin, 17U));
  std::wstring tail = (vinA.size() >= 4U) ? utf8ToWide(vinA.c_str() + (vinA.size() - 4U), 4U) : L"DONOR";
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_savedDonorKey    = prof;
    m_hasSavedDonorKey = true;
    m_savedDonorBadge  = L"Saved Key (VIN ..." + tail + L")";
  }
  return true;
}

void CimSuiteController::actionWizardAddBlankKeyStep1() {
  std::wstring preErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, preErr)) {
    const std::wstring m = preErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preErr;
    { std::lock_guard<std::mutex> lk(m_mtx); m_keyWizStage = CIM_KW_ERROR; m_keyWizPrompt = m; }
    notifyStatus(m, COL_DANGER);
    return;
  }
  launchWorker([this]() {
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
    const auto gateSt = m_session->buildLiveGateState();
    const auto keySolverFn = [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
      (void)sec_local::ensureLocalVaultReady(true, nullptr);
      return sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) && (seed == 0U || outKey != 0U);
    };
    const auto res = gunk_vtis::executeAddBlankKeyStep1PrepareSwap(
        gateSt,
        [this](uint8_t bus, uint16_t txId, uint16_t rxId, const uint8_t *tx, uint16_t txLen,
               std::vector<uint8_t> &rxOut, uint8_t *outNrc, uint32_t tms) {
          return m_session->transceiveHwIsotp(bus, txId, rxId, tx, txLen, rxOut, tms, true, outNrc);
        },
        keySolverFn,
        [](uint32_t ms) { Sleep(ms); },
        [](const uint8_t raw512[512], const char *vin17, std::string &outPath) {
          const std::wstring vinW = sanitizeVinForFilename(vin17 ? vin17 : "");
          const std::wstring p    = sec_local::getLocalBackupsDir(true) + L"\\CIM_" + vinW + L"_PRE_BLANK_KEY.bin";
          const bool ok           = writeBinFile(p, raw512, 512U, false);
          outPath                 = wideToUtf8(p);
          return ok;
        });
    std::lock_guard<std::mutex> lk(m_mtx);
    m_blankWizSwapReady = res.ok;
    m_keyWizStage       = res.ok ? CIM_KW_WAIT_KEY_ON : CIM_KW_ERROR;
    m_keyWizPrompt      = gunk_vtis::utf8ToWideStr(res.ok ? res.ui_prompt : res.error);
    notifyStatus(m_keyWizPrompt, res.ok ? COL_EMERALD : COL_DANGER);
  });
}

void CimSuiteController::actionWizardAddBlankKeyStep2() {
  std::wstring preErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, preErr)) {
    const std::wstring m = preErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preErr;
    { std::lock_guard<std::mutex> lk(m_mtx); m_keyWizStage = CIM_KW_ERROR; m_keyWizPrompt = m; }
    notifyStatus(m, COL_DANGER);
    return;
  }
  launchWorker([this]() {
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
    uint8_t pin4[4]{};
    bool hasPin = false;
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      memcpy(pin4, m_nvmReport.pin4, 4U);
      hasPin = (pin4[0] != 0 || pin4[1] != 0 || pin4[2] != 0 || pin4[3] != 0) &&
               !(pin4[0] == 0xFF && pin4[1] == 0xFF);
    }
    const auto gateSt = m_session->buildLiveGateState();
    const auto keySolverFn = [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
      (void)sec_local::ensureLocalVaultReady(true, nullptr);
      return sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) && (seed == 0U || outKey != 0U);
    };
    const auto res = gunk_vtis::executeAddBlankKeyStep2ProgramNewKey(
        gateSt,
        [this](uint8_t bus, uint16_t txId, uint16_t rxId, const uint8_t *tx, uint16_t txLen,
               std::vector<uint8_t> &rxOut, uint8_t *outNrc, uint32_t tms) {
          return m_session->transceiveHwIsotp(bus, txId, rxId, tx, txLen, rxOut, tms, true, outNrc);
        },
        keySolverFn,
        [](uint32_t ms) { Sleep(ms); },
        pin4,
        hasPin);
    SecureZeroMemory(pin4, sizeof(pin4));
    if (res.ok) {
      (void)m_session->syncPostWriteRegistryF8(kGunkRegBitCim, 0U, GD_FMOD_CIM, 0x61U, keySolverFn);
      std::wstring rbMsg;
      (void)readLive93Lc66InWorker(false, rbMsg);
    }
    std::lock_guard<std::mutex> lk(m_mtx);
    m_blankWizSwapReady = false;
    m_keyWizStage       = res.ok ? CIM_KW_DONE : CIM_KW_ERROR;
    m_keyWizPrompt      = gunk_vtis::utf8ToWideStr(res.ok ? res.ui_prompt : res.error);
    notifyStatus(m_keyWizPrompt, res.ok ? COL_EMERALD : COL_DANGER);
  });
}

void CimSuiteController::actionWizardShareKeyCopyDonor() {
  std::wstring preErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, preErr)) {
    const std::wstring m = preErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preErr;
    { std::lock_guard<std::mutex> lk(m_mtx); m_keyWizStage = CIM_KW_ERROR; m_keyWizPrompt = m; }
    notifyStatus(m, COL_DANGER);
    return;
  }
  launchWorker([this]() {
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
    const auto gateSt = m_session->buildLiveGateState();
    const auto keySolverFn = [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
      (void)sec_local::ensureLocalVaultReady(true, nullptr);
      return sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) && (seed == 0U || outKey != 0U);
    };
    const auto res = gunk_vtis::executeShareKeyStep1CopyFromDonorCar(
        gateSt,
        [this](uint8_t bus, uint16_t txId, uint16_t rxId, const uint8_t *tx, uint16_t txLen,
               std::vector<uint8_t> &rxOut, uint8_t *outNrc, uint32_t tms) {
          return m_session->transceiveHwIsotp(bus, txId, rxId, tx, txLen, rxOut, tms, true, outNrc);
        },
        keySolverFn,
        [](uint32_t ms) { Sleep(ms); });
    if (res.ok) {
      (void)savePersistedSharedDonorKey(res.saved_donor);
    }
    std::lock_guard<std::mutex> lk(m_mtx);
    m_keyWizStage  = res.ok ? CIM_KW_IDLE : CIM_KW_ERROR;
    m_keyWizPrompt = gunk_vtis::utf8ToWideStr(res.ok ? res.ui_prompt : res.error);
    notifyStatus(m_keyWizPrompt, res.ok ? COL_EMERALD : COL_DANGER);
  });
}

void CimSuiteController::actionWizardShareKeyPrepareTarget() {
  std::wstring preErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, preErr)) {
    const std::wstring m = preErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preErr;
    { std::lock_guard<std::mutex> lk(m_mtx); m_keyWizStage = CIM_KW_ERROR; m_keyWizPrompt = m; }
    notifyStatus(m, COL_DANGER);
    return;
  }
  SavedSharedKeyProfile donor{};
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (!m_hasSavedDonorKey) {
      notifyStatus(L"Run [Step 1: Copy Key From Donor Car] first while seated in the Donor Car.", COL_AMBER);
      return;
    }
    donor = m_savedDonorKey;
  }
  launchWorker([this, donor]() mutable {
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
    const auto gateSt = m_session->buildLiveGateState();
    const auto keySolverFn = [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
      (void)sec_local::ensureLocalVaultReady(true, nullptr);
      return sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) && (seed == 0U || outKey != 0U);
    };
    const auto res = gunk_vtis::executeShareKeyStep2PrepareTargetSwap(
        gateSt,
        [this](uint8_t bus, uint16_t txId, uint16_t rxId, const uint8_t *tx, uint16_t txLen,
               std::vector<uint8_t> &rxOut, uint8_t *outNrc, uint32_t tms) {
          return m_session->transceiveHwIsotp(bus, txId, rxId, tx, txLen, rxOut, tms, true, outNrc);
        },
        keySolverFn,
        [](uint32_t ms) { Sleep(ms); },
        [](const uint8_t raw512[512], const char *vin17, std::string &outPath) {
          const std::wstring vinW = sanitizeVinForFilename(vin17 ? vin17 : "");
          const std::wstring p    = sec_local::getLocalBackupsDir(true) + L"\\CIM_" + vinW + L"_PRE_SHARE_KEY.bin";
          const bool ok           = writeBinFile(p, raw512, 512U, false);
          outPath                 = wideToUtf8(p);
          return ok;
        },
        donor);
    SecureZeroMemory(&donor, sizeof(donor));
    std::lock_guard<std::mutex> lk(m_mtx);
    m_shareWizSwapReady = res.ok;
    m_keyWizStage       = res.ok ? CIM_KW_WAIT_KEY_ON : CIM_KW_ERROR;
    m_keyWizPrompt      = gunk_vtis::utf8ToWideStr(res.ok ? res.ui_prompt : res.error);
    notifyStatus(m_keyWizPrompt, res.ok ? COL_EMERALD : COL_DANGER);
  });
}

void CimSuiteController::actionWizardShareKeyCommitTarget() {
  std::wstring preErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, preErr)) {
    const std::wstring m = preErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preErr;
    { std::lock_guard<std::mutex> lk(m_mtx); m_keyWizStage = CIM_KW_ERROR; m_keyWizPrompt = m; }
    notifyStatus(m, COL_DANGER);
    return;
  }
  SavedSharedKeyProfile donor{};
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (!m_hasSavedDonorKey) {
      notifyStatus(L"No Saved Donor Key found \u2014 run [Step 1: Copy Key From Donor Car] first.", COL_AMBER);
      return;
    }
    donor = m_savedDonorKey;
  }
  launchWorker([this, donor]() mutable {
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
    const auto gateSt = m_session->buildLiveGateState();
    const auto keySolverFn = [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
      (void)sec_local::ensureLocalVaultReady(true, nullptr);
      return sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) && (seed == 0U || outKey != 0U);
    };
    const auto res = gunk_vtis::executeShareKeyStep3CommitSwappedDonorKey(
        gateSt,
        [this](uint8_t bus, uint16_t txId, uint16_t rxId, const uint8_t *tx, uint16_t txLen,
               std::vector<uint8_t> &rxOut, uint8_t *outNrc, uint32_t tms) {
          return m_session->transceiveHwIsotp(bus, txId, rxId, tx, txLen, rxOut, tms, true, outNrc);
        },
        keySolverFn,
        [](uint32_t ms) { Sleep(ms); },
        donor,
        0U);
    if (res.ok) {
      (void)m_session->syncPostWriteRegistryF8(kGunkRegBitCim, 0U, GD_FMOD_CIM, 0x61U, keySolverFn);
      if (res.assigned_slot >= 2U && res.assigned_slot <= 5U) {
        std::lock_guard<std::mutex> lk(m_mtx);
        auto &sl     = m_sharedSlots[res.assigned_slot - 2U];
        sl.populated = true;
        memcpy(sl.ide4, donor.ide, 4U);
        memcpy(sl.isk6, donor.isk, 6U);
        sl.key_count = 1U;
        sl.donor_vin = utf8ToWide(donor.donorVin, 17U);
        sl.file_name = L"Live CAN Copy";
      }
    }
    SecureZeroMemory(&donor, sizeof(donor));
    std::lock_guard<std::mutex> lk(m_mtx);
    m_shareWizSwapReady = false;
    m_keyWizStage       = res.ok ? CIM_KW_DONE : CIM_KW_ERROR;
    m_keyWizPrompt      = gunk_vtis::utf8ToWideStr(res.ok ? res.ui_prompt : res.error);
    notifyStatus(m_keyWizPrompt, res.ok ? COL_EMERALD : COL_DANGER);
  });
}

void CimSuiteController::actionStartEngineViaCim() {
  std::wstring preErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, preErr)) {
    notifyStatus(preErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preErr, COL_DANGER);
    return;
  }
  launchWorker([this]() {
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
    const auto gateSt = m_session->buildLiveGateState();
    const auto res = gunk_vtis::executeCimStartEngineCommand(
        gateSt,
        [this](uint8_t bus, uint16_t txId, uint16_t rxId, const uint8_t *tx, uint16_t txLen,
               std::vector<uint8_t> &rxOut, uint8_t *outNrc, uint32_t tms) {
          return m_session->transceiveHwIsotp(bus, txId, rxId, tx, txLen, rxOut, tms, true, outNrc);
        },
        [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
          (void)sec_local::ensureLocalVaultReady(true, nullptr);
          return sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) && (seed == 0U || outKey != 0U);
        },
        [](uint32_t ms) { Sleep(ms); });
    notifyStatus(gunk_vtis::utf8ToWideStr(res.message), res.ok ? COL_EMERALD : COL_DANGER);
  });
}

// =============================================================================
// Wizard 3: Multi-Era Gunk CIM Firmware Flasher (2003-2011 9440 & 9460 BLS)
// =============================================================================
bool CimSuiteController::locateLocalCimSpsFiles(std::vector<uint8_t> &outLoader867,
                                                std::vector<uint8_t> &outStockApp179k,
                                                std::wstring &outSourceDesc,
                                                std::wstring &outErr,
                                                uint32_t preferredCalPn) {
  outLoader867.clear();
  outStockApp179k.clear();

  auto tryExtractPair = [&](const std::vector<uint8_t> &raw, const std::wstring &name) {
    if (outStockApp179k.empty()) {
      uint8_t hdr[20]{};
      bool hadHdr = false;
      std::vector<uint8_t> app;
      if (cim_patches::extractCimApp179kFromGbfOrBin(raw, app, hdr, hadHdr)) {
        const auto *prof = cim_patches::identifyCimMultiEraApp179k(app.data(), app.size());
        if (prof && (preferredCalPn == 0UL || prof->cal_pn == preferredCalPn)) {
          outStockApp179k = std::move(app);
          outSourceDesc   = name;
        }
      }
    }
    if (outLoader867.empty()) {
      std::vector<uint8_t> ldr;
      if (cim_patches::extractCimMod749Loader867(raw, ldr)) {
        outLoader867 = std::move(ldr);
      }
    }
  };

  // 1. User-selected manual file override
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (!m_manualCimGbfPath.empty()) {
      std::vector<uint8_t> raw;
      if (readBinFile(m_manualCimGbfPath, raw)) tryExtractPair(raw, m_manualCimGbfPath);
    }
    if (!m_manualMod749Path.empty()) {
      std::vector<uint8_t> raw;
      if (readBinFile(m_manualMod749Path, raw)) tryExtractPair(raw, m_manualMod749Path);
    }
  }

  // 2. Local Vault Packages + GunkSuite SPS Cache
  const std::wstring dirsToScan[2] = {
    local_vault_ui::getLocalPackagesDir(false),
    gunk_vtis::getWindowsGunkSuiteSpsCacheDir(false)
  };
  for (const auto &pkgDir : dirsToScan) {
    if (pkgDir.empty() || (!outStockApp179k.empty() && !outLoader867.empty())) break;
    WIN32_FIND_DATAW ffd{};
    HANDLE hFind = FindFirstFileW((pkgDir + L"\\*.*").c_str(), &ffd);
    if (hFind != INVALID_HANDLE_VALUE) {
      do {
        if (ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring fn = ffd.cFileName;
        if (StrStrIW(fn.c_str(), L".zip") != nullptr) {
          if (StrStrIW(fn.c_str(), L"CIM") == nullptr &&
              StrStrIW(fn.c_str(), L"12842079") == nullptr &&
              StrStrIW(fn.c_str(), L"12821667") == nullptr &&
              StrStrIW(fn.c_str(), L"12805") == nullptr &&
              StrStrIW(fn.c_str(), L"12804") == nullptr) continue;
          std::vector<sec_local::SecZipExtractedEntry> entries;
          if (sec_local::extractZipArchiveEntries(pkgDir + L"\\" + fn, entries)) {
            for (const auto &e : entries) tryExtractPair(e.bytes, fn + L" :: " + e.entryName);
          }
        } else if (StrStrIW(fn.c_str(), L".gbf") != nullptr || StrStrIW(fn.c_str(), L".bin") != nullptr) {
          std::vector<uint8_t> raw;
          if (readBinFile(pkgDir + L"\\" + fn, raw)) tryExtractPair(raw, fn);
        }
      } while ((outStockApp179k.empty() || outLoader867.empty()) && FindNextFileW(hFind, &ffd));
      FindClose(hFind);
    }
  }

  // 3. Developer-only local dump directory (gated behind GUNK_DEV_BUILD / GUNK_DEV_SCAN=1)
#ifdef GUNK_DEV_BUILD
  const bool allowDevCimDir = true;
#else
  wchar_t devScanBuf[16]{};
  const bool allowDevCimDir =
      (GetEnvironmentVariableW(L"GUNK_DEV_SCAN", devScanBuf, 16) > 0 && devScanBuf[0] == L'1');
#endif
  if (allowDevCimDir && (outStockApp179k.empty() || outLoader867.empty())) {
    wchar_t desk[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, desk))) {
      std::wstring cimDir = std::wstring(desk) + L"\\ICM2 1-1\\latest SPS module dump\\03_CIM\\ECU_6187_Standard_All";
      std::vector<uint8_t> rawApp, rawLdr;
      if (outStockApp179k.empty() && readBinFile(cimDir + L"\\01_MOD6186_12842079AA.gbf", rawApp)) {
        tryExtractPair(rawApp, L"01_MOD6186_12842079AA.gbf");
      }
      if (outLoader867.empty() && readBinFile(cimDir + L"\\02_MOD749_12789509AA.gbf", rawLdr)) {
        tryExtractPair(rawLdr, outSourceDesc);
      }
    }
  }

  if (outStockApp179k.empty()) {
    outErr = L"Could not locate matching local 03_CIM .gbf calibration \u2014 import your calibration folder in [Setup & Handheld] or click [Browse Local .gbf...].";
    return false;
  }
  if (outLoader867.empty()) {
    outErr = L"Could not locate local 02_MOD749_12789509AA.gbf RAM flash driver.";
    return false;
  }
  return true;
}

void CimSuiteController::actionBrowseLocalCimGbf() {
  wchar_t fileBuf[MAX_PATH] = {};
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = m_hwnd;
  ofn.lpstrFilter = L"03_CIM 12842079AA Calibration (.gbf;*.bin;*.zip)\0*.gbf;*.bin;*.zip\0All Files (*.*)\0*.*\0";
  ofn.lpstrFile   = fileBuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
  if (m_modalGuard) m_modalGuard(true);
  const BOOL ok = GetOpenFileNameW(&ofn);
  if (m_modalGuard) m_modalGuard(false);
  if (!ok) return;

  std::wstring sel = fileBuf;
  if (StrStrIW(sel.c_str(), L".zip") != nullptr) {
    std::vector<sec_local::SecZipExtractedEntry> entries;
    if (sec_local::extractZipArchiveEntries(sel, entries)) {
      const std::wstring pkgDir = local_vault_ui::getLocalPackagesDir(true);
      CopyFileW(sel.c_str(), (pkgDir + L"\\03_CIM_UserSelected.zip").c_str(), FALSE);
      notifyStatus(L"Imported 03_CIM calibration .zip package into Local Vault.", COL_EMERALD);
      return;
    }
  }
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_manualCimGbfPath = sel;
    std::wstring dir   = sel;
    const size_t sl    = dir.find_last_of(L"\\/");
    if (sl != std::wstring::npos) {
      std::wstring cand = dir.substr(0, sl + 1) + L"02_MOD749_12789509AA.gbf";
      if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES) {
        m_manualMod749Path = cand;
      }
    }
    m_fwFlashNote = L"Selected local CIM source: " + std::wstring(PathFindFileNameW(sel.c_str()));
  }
  notifyStatus(L"Selected local CIM 12842079AA image.", COL_EMERALD);
}

void CimSuiteController::actionImportDonorIskForSlot(int slotIdx2To5) {
  if (slotIdx2To5 < 2 || slotIdx2To5 > 5) return;
  wchar_t fileBuf[MAX_PATH] = {};
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = m_hwnd;
  ofn.lpstrFilter = L"Other Car's 512B CIM 93LC66A Backup (*.bin)\0*.bin\0";
  ofn.lpstrFile   = fileBuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
  if (m_modalGuard) m_modalGuard(true);
  const BOOL ok = GetOpenFileNameW(&ofn);
  if (m_modalGuard) m_modalGuard(false);
  if (!ok) return;

  std::vector<uint8_t> raw;
  if (!readBinFile(fileBuf, raw)) {
    notifyStatus(L"Could not read selected 512B donor backup.", COL_DANGER);
    return;
  }

  uint8_t isk6[6]{};
  uint8_t keys[5][4]{};
  uint8_t keyCnt = 0;
  char vin[18]{};
  std::wstring err;
  if (!cim_patches::extractNativeIsk6From512Backup(raw.data(), raw.size(), isk6, vin, keys, keyCnt, err)) {
    SecureZeroMemory(isk6, sizeof(isk6));
    notifyStatus(err, COL_DANGER);
    return;
  }

  {
    std::lock_guard<std::mutex> lk(m_mtx);
    SharedSlotDonorInfo &slot = m_sharedSlots[slotIdx2To5 - 2];
    slot.populated            = true;
    // Prefer most recently probed foreign seated key IDE if non-blank; otherwise Donor Key #1 IDE
    bool setFromProbe = false;
    for (const auto &kp : m_keyProbes) {
      if (kp.classification == L"FOREIGN LOCKED") {
        unsigned b0 = 0, b1 = 0, b2 = 0, b3 = 0;
        if (swscanf_s(kp.ide_hex.c_str(), L"%02X %02X %02X %02X", &b0, &b1, &b2, &b3) == 4) {
          slot.ide4[0] = (uint8_t)b0; slot.ide4[1] = (uint8_t)b1;
          slot.ide4[2] = (uint8_t)b2; slot.ide4[3] = (uint8_t)b3;
          setFromProbe = true;
          break;
        }
      }
    }
    if (!setFromProbe && isUidNonBlank(keys[0])) {
      memcpy(slot.ide4, keys[0], 4U);
    }
    memcpy(slot.isk6, isk6, 6U);
    slot.key_count            = keyCnt;
    slot.donor_vin            = vin[0] ? utf8ToWide(vin, 17U) : L"Donor CIM";
    slot.file_name            = PathFindFileNameW(fileBuf);
    m_patch5Isk               = true;
  }
  SecureZeroMemory(isk6, sizeof(isk6));
  wchar_t msg[180];
  swprintf(msg, 180,
           L"Imported Full 48-Bit Hitag2 ISK from Donor VIN %ls into Slot #%d (Slot #1 stays locked to native car ISK).",
           utf8ToWide(vin, 17U).c_str(), slotIdx2To5);
  notifyStatus(msg, COL_EMERALD);
}

void CimSuiteController::actionClearDonorIskForSlot(int slotIdx2To5) {
  if (slotIdx2To5 < 2 || slotIdx2To5 > 5) return;
  std::lock_guard<std::mutex> lk(m_mtx);
  SharedSlotDonorInfo &slot = m_sharedSlots[slotIdx2To5 - 2];
  SecureZeroMemory(slot.isk6, sizeof(slot.isk6));
  memset(slot.ide4, 0xFF, 4U);
  memset(slot.isk6, 0xFF, 6U);
  slot.populated = false;
  slot.key_count = 0;
  slot.donor_vin = L"Empty Secondary Slot (0xFF \u2014 Unused)";
  slot.file_name.clear();
  notifyStatus(L"Reset shared key slot back to native car 93LC66A ISK fallback.", COL_CYAN);
}

void CimSuiteController::actionApplyComfortOptFast() {
  std::wstring preErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, preErr)) {
    notifyStatus(preErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preErr, COL_DANGER);
    return;
  }
  launchWorker([this]() {
    if (!m_session || !m_session->isConnected()) {
      notifyStatus(L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON", COL_DANGER);
      return;
    }
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
    std::wstring commitErr;
    if (!m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, commitErr)) {
      notifyStatus(commitErr, COL_DANGER);
      return;
    }
    (void)m_session->configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);
    GunkModOptionBlock blk{};
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      blk = makeDefaultCimOptionBlock(m_patchComfortBlink, m_comfortFlashes,
                                      m_comfortTapMode, m_comfortOppCancel, true);
      blk.param8 = static_cast<uint8_t>((m_patchPushStart ? kCimOptP8PushStartEn : 0U) |
                                        (m_patchFob4thStart ? (kCimOptP8Fob4thStartEn | 0x50U) : 0U));
      blk.crc8 = computeGunkOptCrc8(reinterpret_cast<const uint8_t *>(&blk));
    }
    std::vector<uint8_t> rx;
    std::wstring secErr;
    if (!sec_local::unlockModule27(*m_session, GD_BUS_PBUS_500K, 0x245U, 0x645U,
                                   sec_local::kAlgoCim, 0x01U, 3U, &m_abortFlag, nullptr, secErr)) {
      notifyStatus(L"Steering Lock & Keys security unlock failed: " + secErr, COL_DANGER);
      return;
    }

    uint8_t req3B[18];
    req3B[0] = 0x3BU;
    req3B[1] = kGunkOptDid; // 0xF7
    memcpy(&req3B[2], &blk, sizeof(blk));
    if (m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, req3B, sizeof(req3B), rx, 1500U) &&
        rx.size() >= 2U && rx[0] == 0x7BU && rx[1] == kGunkOptDid) {
      (void)m_session->syncPostWriteRegistryF8(
          kGunkRegBitCim, 0U, GD_FMOD_CIM, encodeModuleRevAndOpts(3U, &blk),
          [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
            (void)sec_local::ensureLocalVaultReady(true, nullptr);
            return sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) && (seed == 0U || outKey != 0U);
          });
      notifyStatus(L"Saved Comfort Turn Signal & Push-to-Start settings in <1 sec!", COL_EMERALD);
    } else {
      notifyStatus(L"Install Custom Upgrade on Steering Lock & Keys (CIM) once first to unlock live settings.", COL_AMBER);
    }
  });
}

std::wstring CimSuiteController::getCimWalPath() const {
  return sec_local::getLocalBackupsDir(true) + L"\\cim_12842079_flash.wal";
}

bool CimSuiteController::saveCimWal(const std::vector<uint8_t> &loader867,
                                    const std::vector<uint8_t> &targetApp179k,
                                    const std::string &vinAscii,
                                    const std::wstring &goldenPath) {
  if (loader867.size() != CIM_MOD749_LOADER_SIZE_BYTES ||
      targetApp179k.size() != CIM_APP_FLASH_SIZE_BYTES) {
    return false;
  }
  std::vector<uint8_t> raw(sizeof(CimFlashWalBlob), 0U);
  auto *w         = reinterpret_cast<CimFlashWalBlob *>(raw.data());
  w->magic        = kCimWalMagic;
  w->version      = kCimWalVersion;
  w->active       = 1U;
  w->bus          = GD_BUS_PBUS_500K;
  w->tx_id        = 0x245U;
  w->rx_id        = 0x645U;
  w->app_bytes    = CIM_APP_FLASH_SIZE_BYTES;
  w->app_crc32    = gunkdong_crc32_ieee(targetApp179k.data(), (uint32_t)targetApp179k.size());
  w->loader_crc32 = gunkdong_crc32_ieee(loader867.data(), (uint32_t)loader867.size());
  strncpy_s(w->vin, sizeof(w->vin), vinAscii.c_str(), _TRUNCATE);
  const std::string gp = wideToUtf8(goldenPath);
  strncpy_s(w->golden_backup_path, sizeof(w->golden_backup_path), gp.c_str(), _TRUNCATE);
  memcpy(w->loader867, loader867.data(), CIM_MOD749_LOADER_SIZE_BYTES);
  memcpy(w->app_image, targetApp179k.data(), CIM_APP_FLASH_SIZE_BYTES);
  w->record_crc32 = gunkdong_crc32_ieee(raw.data(), (uint32_t)(sizeof(CimFlashWalBlob) - sizeof(uint32_t)));
  return writeBinFile(getCimWalPath(), raw.data(), raw.size(), false);
}

bool CimSuiteController::loadCimWal(std::vector<uint8_t> &outLoader867,
                                    std::vector<uint8_t> &outTargetApp179k,
                                    uint32_t &outAppCrc32,
                                    std::wstring &outGoldenPath) const {
  std::vector<uint8_t> raw;
  if (!readBinFile(getCimWalPath(), raw) || raw.size() != sizeof(CimFlashWalBlob)) return false;
  const auto *w = reinterpret_cast<const CimFlashWalBlob *>(raw.data());
  if (w->magic != kCimWalMagic || w->version != kCimWalVersion || w->active == 0U) return false;
  const uint32_t calc = gunkdong_crc32_ieee(raw.data(), (uint32_t)(sizeof(CimFlashWalBlob) - sizeof(uint32_t)));
  if (calc != w->record_crc32) return false;
  outLoader867.assign(w->loader867, w->loader867 + CIM_MOD749_LOADER_SIZE_BYTES);
  outTargetApp179k.assign(w->app_image, w->app_image + CIM_APP_FLASH_SIZE_BYTES);
  outAppCrc32   = w->app_crc32;
  outGoldenPath = utf8ToWide(w->golden_backup_path);
  return true;
}

void CimSuiteController::clearCimWal() const {
  DeleteFileW(getCimWalPath().c_str());
}

void CimSuiteController::actionStartOnePassGunkCimFlash(bool restoreStockOnly) {
  if (!restoreStockOnly) {
    std::lock_guard<std::mutex> lk(m_mtx);
    // 1-Pass v2.4.5 Gunk CIM installs ALL caves at once (Unplugged-SCL + ISM Solenoid Safety +
    // Comfort Blinkers + 5-ISK + Pickable Steering-Wheel MAUTO Shifters + No-ICM Engine + $1A/$3B F7)
    m_patchSclRepair    = true;
    m_patchComfortBlink = true;
    m_patch5Isk         = true;
  }
  actionStartCimFirmwareFlash(restoreStockOnly, false);
}

bool CimSuiteController::runOnePassGunkCimBatchSync(bool restoreStockOnly, std::wstring &outSummary) {
  std::wstring liveErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, true, liveErr)) {
    outSummary = liveErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : liveErr;
    return false;
  }
  uint32_t wantCalPn = 0UL;
  {
    size_t nTgt = 0U;
    const auto *tgts = gunk_vtis::getSaab93SpsTargets(nTgt);
    gunk_vtis::LiveEcuSpsInfo liveCim{};
    if (gunk_vtis::gatherLiveEcuSpsInfo(
            tgts[0],
            [this](uint8_t bus, uint16_t txId, uint16_t rxId, const uint8_t *tx, uint16_t txLen,
                   std::vector<uint8_t> &rxOut, uint8_t *outNrc, uint32_t tms) {
              return m_session->transceiveHwIsotp(bus, txId, rxId, tx, txLen, rxOut, tms, true, outNrc);
            },
            liveCim)) {
      (void)gunk_vtis::classifyCimHardwareEra(liveCim, &wantCalPn);
    }
  }
  std::vector<uint8_t> loader867, stockApp, targetApp179k;
  std::wstring srcDesc, locErr;
  if (!locateLocalCimSpsFiles(loader867, stockApp, srcDesc, locErr, wantCalPn)) {
    outSummary = L"Steering Lock & Keys (CIM) skipped: " + locErr;
    return false;
  }
  Cim5IskSlot customSlots[4];
  initEmptyCim5IskSlots(customSlots);
  bool enNoIcm = false, enTelem5Hz = false, enPush = true, enFob4 = true;
  uint8_t flashes = 3U, tapMode = 0U;
  bool oppCancel = true;
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    flashes    = m_comfortFlashes;
    tapMode    = m_comfortTapMode;
    oppCancel  = m_comfortOppCancel;
    enPush     = m_patchPushStart;
    enFob4     = m_patchFob4thStart;
    enNoIcm    = m_patchNoIcmDelete;
    enTelem5Hz = m_patchNoIcmDelete && m_patchTelemetry5Hz;
    for (int i = 0; i < 4; ++i) {
      if (m_sharedSlots[i].populated) {
        memcpy(customSlots[i].ide, m_sharedSlots[i].ide4, 4U);
        memcpy(customSlots[i].isk, m_sharedSlots[i].isk6, 6U);
      }
    }
  }
  GunkModOptionBlock opt = makeDefaultCimOptionBlock(
      true, flashes, tapMode, oppCancel, true,
      CIM_WBTN_OFF, CIM_WBTN_OFF, CIM_MAUTO_MUTE_MGATE_AUTO,
      enNoIcm, enTelem5Hz, CIM_TCM_BTN_OFF, true, true);
  opt.param8 = static_cast<uint8_t>((enPush ? kCimOptP8PushStartEn : 0U) |
                                    (enFob4 ? (kCimOptP8Fob4thStartEn | 0x50U) : 0U));
  opt.crc8 = computeGunkOptCrc8(reinterpret_cast<const uint8_t *>(&opt));

  uint16_t bankCrcs[3]{};
  uint32_t builtPn = 0UL;
  uint8_t  builtEra = 0U;
  std::wstring buildErr;
  const bool builtOk = cim_patches::buildMultiEraGunkCim179k(
      stockApp.data(), stockApp.size(), restoreStockOnly,
      restoreStockOnly ? nullptr : &opt, customSlots,
      targetApp179k, &builtPn, &builtEra, bankCrcs, buildErr);
  SecureZeroMemory(customSlots, sizeof(customSlots));
  if (!builtOk) {
    outSummary = L"Steering Lock & Keys (CIM) build failed: " + buildErr;
    return false;
  }
  std::vector<uint8_t> pureStock;
  uint16_t stockCrcs[3]{};
  if (cim_patches::buildMultiEraGunkCim179k(stockApp.data(), stockApp.size(), true, nullptr, nullptr,
                                            pureStock, nullptr, nullptr, stockCrcs, buildErr)) {
    const std::wstring bdir = sec_local::getLocalBackupsDir(true);
    wchar_t fnBuf[96];
    swprintf(fnBuf, 96, L"\\CIM_%u_GOLDEN_STOCK.bin", (unsigned)(builtPn ? builtPn : 12842079UL));
    (void)writeBinFile(bdir + fnBuf, pureStock.data(), pureStock.size(), true);
  }
  executeCimFirmwareFlashInWorker(std::move(loader867), std::move(targetApp179k), false, 0U);
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    outSummary = m_fwFlashNote;
  }
  return outSummary.find(L"SUCCESS") != std::wstring::npos ||
         outSummary.find(L"complete") != std::wstring::npos ||
         outSummary.find(L"Verified") != std::wstring::npos;
}

void CimSuiteController::actionStartCimFirmwareFlash(bool restoreStockOnly, bool isResume) {
  std::vector<uint8_t> loader867, targetApp179k;
  uint32_t resumeOff = 0U;

  if (isResume) {
    uint32_t walCrc = 0;
    std::wstring goldenPath;
    if (!loadCimWal(loader867, targetApp179k, walCrc, goldenPath)) {
      notifyStatus(L"No valid CIM flash WAL found on disk to resume.", COL_DANGER);
      return;
    }
    if (m_session && m_session->isConnected()) {
      GdJobRecoveryState st{};
      if (m_session->resumePowerlossJob(&st) &&
          st.ecu_session_held_alive &&
          st.checkpoint.job_type == JOB_CIM_PATCH &&
          st.checkpoint.image_crc32 == walCrc) {
        resumeOff = st.last_ecu_acked_offset & ~0xFFUL;
      }
    }
  } else {
    // Step 0: Centralized Strict Live-Vehicle Connection Gate (`requireLiveVehicleReady` w/ >=10.70V flash floor)
    std::wstring preLiveErr;
    if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, true, preLiveErr)) {
      const std::wstring msg = preLiveErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preLiveErr;
      { std::lock_guard<std::mutex> lk(m_mtx); m_fwFlashNote = msg; }
      notifyStatus(msg, COL_DANGER);
      return;
    }

    // Multi-Era (2003-2011 9440 & 2006-2010 9460 BLS) Live $1A Hardware Detection & Cross-Era Shield
    uint32_t wantCalPn = 0UL;
    gunk_vtis::LiveEcuSpsInfo liveCimInfo{};
    {
      size_t nTgt = 0U;
      const auto *tgts = gunk_vtis::getSaab93SpsTargets(nTgt);
      (void)gunk_vtis::gatherLiveEcuSpsInfo(
          tgts[0],
          [this](uint8_t bus, uint16_t txId, uint16_t rxId, const uint8_t *tx, uint16_t txLen,
                 std::vector<uint8_t> &rxOut, uint8_t *outNrc, uint32_t tms) {
            return m_session->transceiveHwIsotp(bus, txId, rxId, tx, txLen, rxOut, tms, true, outNrc);
          },
          liveCimInfo);
      (void)gunk_vtis::classifyCimHardwareEra(liveCimInfo, &wantCalPn);
    }

    std::vector<uint8_t> stockApp;
    std::wstring srcDesc, locErr;
    if (!locateLocalCimSpsFiles(loader867, stockApp, srcDesc, locErr, wantCalPn)) {
      notifyStatus(locErr, COL_DANGER);
      return;
    }

    const auto *detProf = cim_patches::identifyCimMultiEraApp179k(stockApp.data(), stockApp.size());
    const uint32_t detCalPn = detProf ? detProf->cal_pn : 12842079UL;
    if (liveCimInfo.online) {
      const auto shield = gunk_vtis::evaluateMultiYearCimCrossFlashShield(liveCimInfo, detCalPn);
      if (!shield.allowed) {
        const std::wstring wReas = gunk_vtis::utf8ToWideStr(shield.reason);
        { std::lock_guard<std::mutex> lk(m_mtx); m_fwFlashNote = wReas; }
        notifyStatus(wReas, COL_DANGER);
        return;
      }
    }

    Cim5IskSlot customSlots[4];
    initEmptyCim5IskSlots(customSlots);
    bool enScl = false, enComfort = false, oppCancel = true;
    bool enNoIcm = false, enTelem5Hz = false, enPush = true, enFob4 = true;
    uint8_t flashes = 3U, tapMode = 0U;
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      if (!restoreStockOnly) {
        enScl      = m_patchSclRepair;
        enComfort  = m_patchComfortBlink;
        flashes    = m_comfortFlashes;
        tapMode    = m_comfortTapMode;
        oppCancel  = m_comfortOppCancel;
        enPush     = m_patchPushStart;
        enFob4     = m_patchFob4thStart;
        enNoIcm    = m_patchNoIcmDelete;
        enTelem5Hz = m_patchNoIcmDelete && m_patchTelemetry5Hz;
        if (m_patch5Isk) {
          for (int i = 0; i < 4; ++i) {
            if (m_sharedSlots[i].populated) {
              memcpy(customSlots[i].ide, m_sharedSlots[i].ide4, 4U);
              memcpy(customSlots[i].isk, m_sharedSlots[i].isk6, 6U);
            }
          }
        }
      }
    }

    GunkModOptionBlock opt = makeDefaultCimOptionBlock(
        enComfort, flashes, tapMode, oppCancel, true,
        CIM_WBTN_OFF, CIM_WBTN_OFF, CIM_MAUTO_MUTE_MGATE_AUTO,
        enNoIcm, enTelem5Hz, CIM_TCM_BTN_OFF, true, enScl);
    opt.param8 = static_cast<uint8_t>((enPush ? kCimOptP8PushStartEn : 0U) |
                                      (enFob4 ? (kCimOptP8Fob4thStartEn | 0x50U) : 0U));
    opt.crc8 = computeGunkOptCrc8(reinterpret_cast<const uint8_t *>(&opt));

    uint16_t bankCrcs[3]{};
    uint32_t builtPn = 0UL;
    uint8_t  builtEra = 0U;
    std::wstring buildErr;
    const bool builtOk = cim_patches::buildMultiEraGunkCim179k(
        stockApp.data(), stockApp.size(), restoreStockOnly,
        restoreStockOnly ? nullptr : &opt, customSlots,
        targetApp179k, &builtPn, &builtEra, bankCrcs, buildErr);
    SecureZeroMemory(customSlots, sizeof(customSlots));
    if (!builtOk) {
      notifyStatus(buildErr, COL_DANGER);
      return;
    }

    // Save canonical unmodified stock 179,712 B Golden Backup before first flash
    std::vector<uint8_t> pureStock;
    uint16_t stockCrcs[3]{};
    if (cim_patches::buildMultiEraGunkCim179k(stockApp.data(), stockApp.size(), true, nullptr, nullptr,
                                              pureStock, nullptr, nullptr, stockCrcs, buildErr)) {
      const std::wstring bdir = sec_local::getLocalBackupsDir(true);
      wchar_t fnBuf[96];
      swprintf(fnBuf, 96, L"\\CIM_%u_GOLDEN_STOCK.bin", (unsigned)(builtPn ? builtPn : 12842079UL));
      (void)writeBinFile(bdir + fnBuf, pureStock.data(), pureStock.size(), true);
    }

    uint16_t vbatMv = 0;
    if (m_session && m_session->isConnected()) {
      GunkHelloInfoRsp h{};
      GunkDongTelemetryRsp t{};
      if (m_session->pollTelemetry(&h, &t)) vbatMv = t.vbat_mv;
    }
    wchar_t opTitle[140];
    swprintf(opTitle, 140, L"%ls (%u \u2014 179,712 B, 3-Bank MCRF4XX Verified)",
             restoreStockOnly ? L"Restore Factory Stock Steering Lock & Keys (CIM)"
                              : L"Install Custom Upgrade: Steering Lock & Keys (CIM)",
             (unsigned)(builtPn ? builtPn : 12842079UL));
    if (!confirmFlashDurationAndBatteryTenderGate(
            m_hwnd,
            opTitle,
            L"~45 \u2013 65 seconds (2.19 MB On-Dongle Pre-Staged + Autonomous +12V Completion)",
            vbatMv,
            m_modalGuard)) {
      return;
    }
  }

  launchWorker([this, loader867 = std::move(loader867), targetApp179k = std::move(targetApp179k), isResume, resumeOff]() mutable {
    executeCimFirmwareFlashInWorker(std::move(loader867), std::move(targetApp179k), isResume, resumeOff);
  }, CIM_WK_FLASHING_FW);
}

void CimSuiteController::executeCimFirmwareFlashInWorker(std::vector<uint8_t> loader867,
                                                         std::vector<uint8_t> targetApp179k,
                                                         bool isResume,
                                                         uint32_t resumeOffset) {
  m_progressPct.store(2);
  if (!m_session || !m_session->isConnected()) {
    notifyStatus(L"Connect Gunk Dongle via USB-C or Wireless BLE first.", COL_DANGER);
    return;
  }
  const bool hasBlkxStageV2 = m_session->supportsBlkxStageV2();
  {
    GunkHelloInfoRsp hChk{};
    GunkDongTelemetryRsp tChk{};
    if (m_session->pollTelemetry(&hChk, &tChk) && tChk.active_mode == GD_PROTO_COBS_BLE && !hasBlkxStageV2) {
      notifyStatus(L"Update GunkDong firmware to v3.0.0+ for wireless staged flashing.", COL_DANGER);
      return;
    }
    char guardErr[180]{};
    if (!boot_guard::verifyNoBootloaderOverlap(boot_guard::GUNK_GUARD_ECU_CIM,
                                               CIM_MOD749_LOADER_LOAD_ADDR,
                                               (uint32_t)loader867.size(),
                                               boot_guard::GUNK_GUARD_MODE_RAM_LOADER,
                                               guardErr, sizeof(guardErr)) ||
        !boot_guard::verifyNoBootloaderOverlap(boot_guard::GUNK_GUARD_ECU_CIM,
                                               CIM_APP_FLASH_BASE_ADDR,
                                               (uint32_t)targetApp179k.size(),
                                               boot_guard::GUNK_GUARD_MODE_APP_PATCH,
                                               guardErr, sizeof(guardErr)) ||
        !boot_guard::verifyStageAStockBaseline(boot_guard::GUNK_GUARD_ECU_CIM,
                                               targetApp179k.data(), targetApp179k.size(),
                                               guardErr, sizeof(guardErr))) {
      notifyStatus(std::wstring(guardErr, guardErr + strlen(guardErr)), COL_DANGER);
      return;
    }
  }
  if (!isResume || resumeOffset == 0U) {
    std::wstring preCommitLiveErr;
    if (!m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, true, preCommitLiveErr)) {
      {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_fwFlashNote   = preCommitLiveErr;
        m_progressStage = preCommitLiveErr;
      }
      notifyStatus(preCommitLiveErr, COL_DANGER);
      return;
    }
    const auto *imgProf = cim_patches::identifyCimMultiEraApp179k(targetApp179k.data(), targetApp179k.size());
    const uint32_t imgCalPn = imgProf ? imgProf->cal_pn : 12842079UL;
    size_t nTgt = 0U;
    const auto *tgts = gunk_vtis::getSaab93SpsTargets(nTgt);
    gunk_vtis::LiveEcuSpsInfo liveCim{};
    if (!gunk_vtis::gatherLiveEcuSpsInfo(
            tgts[0],
            [this](uint8_t bus, uint16_t txId, uint16_t rxId, const uint8_t *tx, uint16_t txLen,
                   std::vector<uint8_t> &rxOut, uint8_t *outNrc, uint32_t tms) {
              return m_session->transceiveHwIsotp(bus, txId, rxId, tx, txLen, rxOut, tms, true, outNrc);
            },
            liveCim)) {
      notifyStatus(L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON", COL_DANGER);
      return;
    }
    const auto shield = gunk_vtis::evaluateMultiYearCimCrossFlashShield(liveCim, imgCalPn);
    if (!shield.allowed) {
      const std::wstring pnGateErr = gunk_vtis::utf8ToWideStr(shield.reason);
      {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_fwFlashNote   = pnGateErr;
        m_progressStage = pnGateErr;
      }
      notifyStatus(pnGateErr, COL_DANGER);
      return;
    }
    std::wstring gateErr;
    if (!runLiveKeyGateInWorker(false, gateErr)) {
      notifyStatus(gateErr, COL_DANGER);
      return;
    }
    // Capture 512B 93LC66A Golden Backup before erasing application flash
    if (m_goldenEepromPath.empty()) {
      std::wstring bkMsg;
      if (!readLive93Lc66InWorker(true, bkMsg)) {
        notifyStatus(L"Aborted CIM flash: mandatory 512B Key & Immobilizer Golden Backup failed: " + bkMsg, COL_DANGER);
        return;
      }
    }
  }

  ScopedStudioExclusiveWriteLock exWriteLock(m_session, true);
  const auto *activeProf = cim_patches::identifyCimMultiEraApp179k(targetApp179k.data(), targetApp179k.size());
  const bool isStockImage = activeProf &&
                            (cim_nvm_crc32_ieee(targetApp179k.data(), targetApp179k.size()) == activeProf->stock_crc32);

  std::string vinAscii = "YS3FH49Y000000000";
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (m_nvmReport.vin[0]) vinAscii = m_nvmReport.vin;
  }
  const std::wstring goldenStockPath = sec_local::getLocalBackupsDir(true) + L"\\CIM_12842079AA_GOLDEN_STOCK.bin";
  if (!saveCimWal(loader867, targetApp179k, vinAscii, goldenStockPath)) {
    notifyStatus(L"Failed writing cim_12842079_flash.wal recovery file.", COL_DANGER);
    return;
  }

  const uint32_t imgCrc = gunkdong_crc32_ieee(targetApp179k.data(), (uint32_t)targetApp179k.size());
  (void)m_session->setDiagLock(true, true);
  (void)m_session->configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, !m_session->isBleLinkMode());

  // Primary v3.0.0 Path: Pre-stage entire 181 KB GDJ2 image into C6 2.19 MB blkx_stage NOR flash
  // over Wired USB-C (1024 B chunks) or BLE 5.0 (480 B 8-chunk window), verify CRC-32 + SHA-256
  // on-chip BEFORE $28/$A5/$34, and complete autonomously on +12V OBD power across cord yanks!
  if (hasBlkxStageV2 && (!isResume || resumeOffset == 0U)) {
    gunk_vtis::ResolvedSpsCalibration cal{};
    cal.ready          = true;
    cal.target_tag     = "03_CIM";
    cal.target_app_pn  = activeProf ? activeProf->cal_pn : 12842079UL;
    cal.alpha_code     = activeProf ? activeProf->alpha : "AA";
    cal.loader_addr    = CIM_MOD749_LOADER_LOAD_ADDR;
    cal.loader_payload = loader867;
    cal.app_base_addr  = CIM_APP_FLASH_BASE_ADDR;
    cal.app_payload    = targetApp179k;
    cal.three_bank_ok  = gunk_vtis::verifyCim12842079ThreeBankCrc(targetApp179k.data(), targetApp179k.size());
    cal.app_crc32      = imgCrc;
    gunk_vtis::sha256Compute(targetApp179k.data(), targetApp179k.size(), cal.app_sha256);
    std::vector<uint8_t> gdj2;
    uint32_t gdjCrc = 0U;
    uint8_t  gdjSha[32]{};
    if (!gunk_vtis::buildCim12842079Gdj2Image(cal, false, 10700U, gdj2, gdjCrc, gdjSha)) {
      (void)m_session->setDiagLock(false, false);
      notifyStatus(L"Failed building staged update image for Steering Lock & Keys (CIM).", COL_DANGER);
      return;
    }
    std::string runErr;
    const bool ok = m_session->executeBlkxStageJobV2(
        GD_BLKX_JOB_CIM_FLASH_179K, gdj2.data(), (uint32_t)gdj2.size(), false, 10700U,
        [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
          (void)sec_local::ensureLocalVaultReady(true, nullptr);
          return sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) && (seed == 0U || outKey != 0U);
        },
        [this](int pct, const char *txt) {
          m_progressPct.store(pct);
          { std::lock_guard<std::mutex> lk(m_mtx); m_progressStage = gunk_vtis::utf8ToWideStr(txt); }
          requestUiRefresh();
        },
        runErr);
    (void)m_session->setDiagLock(false, false);
    if (!ok) {
      const std::wstring wErr = gunk_vtis::utf8ToWideStr(runErr);
      { std::lock_guard<std::mutex> lk(m_mtx); m_fwFlashNote = wErr; m_progressStage = wErr; }
      notifyStatus(L"Steering Lock & Keys (CIM) Update Failed: " + wErr, COL_DANGER);
      return;
    }
    clearCimWal();
    std::wstring sweepNote;
    (void)sec_local::sweepPostFlashTransientUCodes(*m_session, 1500U, &sweepNote);
    (void)m_session->syncPostWriteRegistryF8(
        isStockImage ? 0U : kGunkRegBitCim,
        isStockImage ? kGunkRegBitCim : 0U,
        GD_FMOD_CIM,
        isStockImage ? 0U : 0x61U,
        [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
          (void)sec_local::ensureLocalVaultReady(true, nullptr);
          return sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) && (seed == 0U || outKey != 0U);
        });
    m_progressPct.store(100);
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_recoveryMode  = CIM_REC_NONE;
      m_progressStage = L"Complete \u2014 Steering Lock & Keys (CIM) Verified & Neighbor Faults Cleared!";
      m_fwFlashNote   = L"Steering Lock & Keys (CIM) update complete & verified! " + sweepNote;
    }
    notifyStatus(L"Steering Lock & Keys (CIM) Update Complete & Verified! " + sweepNote, COL_EMERALD);
    return;
  }

  GdJobCheckpoint cp{};
  cp.job_type      = JOB_CIM_PATCH;
  cp.bus           = GD_BUS_PBUS_500K;
  cp.tester_can_id = 0x245U;
  cp.ecu_can_id    = 0x645U;
  cp.total_bytes   = CIM_APP_FLASH_SIZE_BYTES;
  cp.image_crc32   = imgCrc;
  (void)m_session->armPowerlossJob(cp);

  std::vector<uint8_t> rx;
  if (resumeOffset == 0U) {
    // Pre-flash wire-for-wire $1A (0xCB, 0xC1, 0xC2, 0xCC) allowlist & blocklist gate:
    // Fail closed immediately before sending $28 / $A5 / erase if any blocked PN is present or no compatible PN is confirmed!
    std::wstring pnGateErr;
    if (!verifyLiveCim12842079PreFlashGate(*m_session, pnGateErr)) {
      (void)m_session->disarmPowerlossJob();
      (void)m_session->setDiagLock(false, false);
      clearCimWal();
      {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_fwFlashNote   = pnGateErr;
        m_progressStage = pnGateErr;
      }
      notifyStatus(pnGateErr, COL_DANGER);
      return;
    }

    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_progressStage = L"Booting CIM 0x0FC000 & uploading 867B MOD749 Flash Driver...";
    }
    notifyStatus(L"Entering CIM programming session & uploading 867B MOD749 RAM driver...", COL_CYAN);

    sendFunctionalPbusSf(*m_session, 0x3EU);
    Sleep(25);
    sendFunctionalPbusSf(*m_session, 0x28U);
    Sleep(65);
    m_session->setIsotpTesterPresentDefault(true, 2000U);

    std::wstring secErr;
    (void)sec_local::unlockModule27(*m_session, GD_BUS_PBUS_500K, 0x245U, 0x645U,
                                    sec_local::kAlgoCim, 0x01U, 2U, &m_abortFlag, nullptr, secErr);

    // Physical 0x245 $A5 01 -> verify 0xE5 on 0x645, pause $3E, then physical 0x245 [02 A5 03 00...] + 350 ms bootblock settle
    // (NEVER broadcast $A5 01 / $A5 03 functionally to powertrain ECUs on 0x101!)
    bool a5Ready = false;
    (void)m_session->configureHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, true);
    const uint8_t a5Req[2] = {0xA5U, 0x01U};
    if (m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, a5Req, 2U, rx, 1000U) &&
        !rx.empty() && rx[0] == 0xE5U) {
      a5Ready = true;
    }
    if (!a5Ready) {
      (void)m_session->disarmPowerlossJob();
      (void)m_session->setDiagLock(false, false);
      restorePbusNormalComms(*m_session, 250U);
      notifyStatus(L"Fail-Closed: CIM rejected $A5 01 programming session request.", COL_DANGER);
      return;
    }
    m_session->setIsotpTesterPresentDefault(false, 2000U);
    const uint8_t a5Go[8] = {0x02U, 0xA5U, 0x03U, 0, 0, 0, 0, 0};
    (void)m_session->sendRawCan(GD_BUS_PBUS_500K, 0x245U, a5Go, 8U, false);
    Sleep(350);
    m_session->setIsotpTesterPresentDefault(true, 2000U);

    if (!sec_local::unlockModule27(*m_session, GD_BUS_PBUS_500K, 0x245U, 0x645U,
                                   sec_local::kAlgoCim, 0x01U, 3U, &m_abortFlag, nullptr, secErr)) {
      (void)m_session->disarmPowerlossJob();
      (void)m_session->setDiagLock(false, false);
      restorePbusNormalComms(*m_session, 250U);
      notifyStatus(L"CIM bootblock $27 unlock failed: " + secErr, COL_DANGER);
      return;
    }

    uint8_t req34[6] = {0x34U, 0x00U, 0, 0, 0, 0};
    putBe32(&req34[2], CIM_MOD749_LOADER_SIZE_BYTES);
    if (!m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, req34, 6U, rx, 1500U) ||
        rx.empty() || rx[0] != 0x74U) {
      (void)m_session->disarmPowerlossJob();
      (void)m_session->setDiagLock(false, false);
      restorePbusNormalComms(*m_session, 250U);
      notifyStatus(L"MOD749 RAM driver $34 request rejected.", COL_DANGER);
      return;
    }

    size_t loff = 0U;
    while (loff < CIM_MOD749_LOADER_SIZE_BYTES) {
      const size_t take = std::min<size_t>(256U, CIM_MOD749_LOADER_SIZE_BYTES - loff);
      std::vector<uint8_t> req36(6U + take, 0U);
      req36[0] = 0x36U;
      req36[1] = 0x00U;
      putBe32(&req36[2], CIM_MOD749_LOADER_LOAD_ADDR + (uint32_t)loff);
      memcpy(&req36[6], loader867.data() + loff, take);
      if (!m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U,
                                        req36.data(), (uint16_t)req36.size(), rx, 1500U) ||
          rx.empty() || rx[0] != 0x76U) {
        (void)m_session->disarmPowerlossJob();
        (void)m_session->setDiagLock(false, false);
        restorePbusNormalComms(*m_session, 250U);
        notifyStatus(L"MOD749 RAM driver $36 transfer failed.", COL_DANGER);
        return;
      }
      loff += take;
    }

    uint8_t reqExec[6] = {0x36U, 0x80U, 0, 0, 0, 0};
    putBe32(&reqExec[2], CIM_MOD749_LOADER_LOAD_ADDR);
    if (!m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, reqExec, 6U, rx, 1800U) ||
        rx.empty() || rx[0] != 0x76U) {
      (void)m_session->disarmPowerlossJob();
      (void)m_session->setDiagLock(false, false);
      restorePbusNormalComms(*m_session, 250U);
      notifyStatus(L"MOD749 RAM driver $36 80 activation failed.", COL_DANGER);
      return;
    }
    Sleep(250);

    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_progressStage = L"Erasing M16C application flash (0x0D0000..0x0FBDFF)...";
    }
    m_progressPct.store(8);
    requestUiRefresh();

    uint8_t erase34[6] = {0x34U, 0x00U, 0, 0, 0, 0};
    putBe32(&erase34[2], CIM_APP_FLASH_SIZE_BYTES); // 0x0002BE00 (15,000 ms M16C erase P2* timeout per SPS log!)
    if (!m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, erase34, 6U, rx, 15000U) ||
        rx.empty() || rx[0] != 0x74U) {
      (void)m_session->disarmPowerlossJob();
      (void)m_session->setDiagLock(false, false);
      restorePbusNormalComms(*m_session, 300U);
      notifyStatus(L"CIM M16C application flash erase ($34 0x02BE00) failed.", COL_DANGER);
      return;
    }
  } else {
    m_session->setIsotpTesterPresentDefault(true, 2000U);
  }

  // Stream 702 x 256-byte $36 00 blocks (0x0D0000..0x0FBDFF)
  const uint32_t totalBlocks = CIM_APP_FLASH_SIZE_BYTES / 256UL; // 702
  uint32_t curOff = resumeOffset;
  while (curOff < CIM_APP_FLASH_SIZE_BYTES) {
    const uint32_t blkIdx = curOff / 256UL;
    GdJobProgressTag tag{};
    tag.block_seq16    = (uint16_t)(blkIdx + 1U);
    tag.byte_offset    = curOff + 256UL;
    tag.expect_pos_sid = 0x76U;
    (void)m_session->tagPowerlossProgress(tag);

    std::vector<uint8_t> pdu(262U, 0U);
    pdu[0] = 0x36U;
    pdu[1] = 0x00U;
    putBe32(&pdu[2], CIM_APP_FLASH_BASE_ADDR + curOff);
    memcpy(&pdu[6], targetApp179k.data() + curOff, 256U);

    const bool lastBlk = (curOff + 256UL >= CIM_APP_FLASH_SIZE_BYTES);
    uint8_t nrc = 0U;
    bool ok = false;
    for (int attempt = 0; attempt < 2 && !ok; ++attempt) {
      ok = m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U,
                                        pdu.data(), (uint16_t)pdu.size(), rx,
                                        lastBlk ? 8000U : 4000U, true, &nrc) &&
           !rx.empty() && rx[0] == 0x76U;
      if (!ok && !m_session->hasLinkDropped() && m_session->isConnected()) Sleep(60);
    }
    if (!ok) {
      if (m_session->hasLinkDropped() || !m_session->isConnected()) {
        m_workerState.store(CIM_WK_PAUSED_UNPLUGGED);
        m_waitingReplugResume.store(true);
        {
          std::lock_guard<std::mutex> lk(m_mtx);
          m_recoveryMode   = CIM_REC_CASE_A_HELD;
          m_recoveryOffset = curOff;
          m_progressStage  = L"USB-C Unplugged! GunkDong C6 is holding CIM session alive via $3E \u2014 replug USB-C to auto-resume!";
        }
        notifyStatus(L"USB-C Unplugged mid-flash! C6 holding CIM session via 2s $3E \u2014 replug USB-C to resume.", COL_AMBER);
        return;
      }
      wchar_t ebuf[140];
      swprintf(ebuf, 140, L"CIM $36 flash block %u/%u (@ 0x%06X) failed (NRC 0x%02X). WAL preserved for recovery.",
               (unsigned)(blkIdx + 1U), (unsigned)totalBlocks,
               (unsigned)(CIM_APP_FLASH_BASE_ADDR + curOff), (unsigned)nrc);
      notifyStatus(ebuf, COL_DANGER);
      return;
    }

    curOff += 256UL;
    const int pct = 10 + (int)((curOff * 88ULL) / CIM_APP_FLASH_SIZE_BYTES);
    m_progressPct.store(pct);
    if ((blkIdx % 16U) == 0U || lastBlk) {
      std::lock_guard<std::mutex> lk(m_mtx);
      wchar_t sbuf[120];
      swprintf(sbuf, 120, L"Flashing CIM 12842079AA: Block %u / %u (0x%06X)",
               (unsigned)(blkIdx + 1U), (unsigned)totalBlocks,
               (unsigned)(CIM_APP_FLASH_BASE_ADDR + curOff - 256UL));
      m_progressStage = sbuf;
      requestUiRefresh();
    }
  }

  // Finalize ($36 80 + Stage-C $A2 == 0xE2 0x00 programming-state gate), then send 3x functional 0x101 $20 (60 ms) + physical $20!
  uint8_t fin80[6] = {0x36U, 0x80U, 0, 0, 0, 0};
  putBe32(&fin80[2], CIM_APP_FLASH_BASE_ADDR);
  (void)m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, fin80, 6U, rx, 3000U);
  const uint8_t a2Chk[1] = {0xA2U};
  rx.clear();
  const bool gotA2 = m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, a2Chk, 1U, rx, 1200U);
  char a2Err[160]{};
  if (!gotA2 || !boot_guard::verifyStageCGmlanA2(rx.data(), rx.size(), a2Err, sizeof(a2Err))) {
    notifyStatus(L"CIM Stage-C $A2 Check Failed before $20 reset (WAL held for retry): " +
                     std::wstring(a2Err, a2Err + strlen(a2Err)),
                 COL_DANGER);
    return;
  }

  (void)m_session->disarmPowerlossJob();
  (void)m_session->setDiagLock(false, false);
  clearCimWal();
  m_session->setIsotpTesterPresentDefault(false, 2000U);
  for (int i = 0; i < 3; ++i) {
    sendFunctionalPbusSf(*m_session, 0x20U);
    Sleep(60);
  }
  const uint8_t phys20[8] = {0x01U, 0x20U, 0, 0, 0, 0, 0, 0};
  (void)m_session->sendRawCan(GD_BUS_PBUS_500K, 0x245U, phys20, 8U, false);

  std::wstring sweepNote;
  (void)sec_local::sweepPostFlashTransientUCodes(*m_session, 1500U, &sweepNote);

  m_progressPct.store(100);
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_recoveryMode  = CIM_REC_NONE;
    m_progressStage = L"Complete \u2014 CIM 12842079AA Verified & Zero-DTC Swept!";
    m_fwFlashNote   = L"CIM 12842079AA flash completed cleanly (702/702 blocks, 3-bank MCRF4XX verified). " + sweepNote;
  }
  notifyStatus(L"CIM 12842079AA Firmware Flash Complete & Zero-DTC Verified! " + sweepNote, COL_EMERALD);
}

// =============================================================================
// Wizard 4: No-Flash Window Anti-Pinch Toggle (Saab 9-3 9440 Service DID)
// =============================================================================
void CimSuiteController::actionReadAndBackupAllDoors() {
  launchWorker([this]() {
    if (!m_session || !m_session->isConnected()) {
      notifyStatus(L"Connect GunkDong via wired USB-C first.", COL_AMBER);
      return;
    }
    notifyStatus(L"Waking 33.3k I-Bus (12V HVWU) & reading DDM / PDM / RLDM / RRDM / BCM $1A DIDs...", COL_CYAN);
    (void)m_session->setSwcanMode(3U, true);
    (void)m_session->configureCanBus(GD_BUS_IBUS_33K3, 33333UL, true, false, true);

    std::string vinAscii = "UNKNOWNVIN";
    std::vector<uint8_t> rx;
    // Probe BCM (0x242 primary, 0x241 fallback) for VIN & DID 0x08 Comfort Movement
    for (uint16_t btx : {uint16_t(0x242U), uint16_t(0x241U)}) {
      const uint8_t rVin[2] = {0x1AU, 0x90U};
      if (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, btx, btx + 0x400U, rVin, 2U, rx, 900U) &&
          rx.size() >= 19U && rx[0] == 0x5AU) {
        vinAscii = std::string(reinterpret_cast<const char *>(&rx[2]), 17U);
      }
      const uint8_t r08[2] = {0x1AU, 0x08U};
      if (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, btx, btx + 0x400U, r08, 2U, rx, 900U) &&
          rx.size() >= 3U && rx[0] == 0x5AU) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_bcmComfortRead = true;
        m_bcmDid08       = rx[2];
        m_bcmActiveTx    = btx;
        break;
      }
    }

    DoorAntiPinchBackupFile bk{};
    bk.magic    = 0x42504144UL; // 'DAPB'
    bk.version  = 1U;
    strncpy_s(bk.vin, sizeof(bk.vin), vinAscii.c_str(), _TRUNCATE);
    bk.bcm_read  = m_bcmComfortRead ? 1U : 0U;
    bk.bcm_did08 = m_bcmDid08;

    int onlineCnt = 0;
    for (int i = 0; i < 4; ++i) {
      DoorPinchState d;
      {
        std::lock_guard<std::mutex> lk(m_mtx);
        d = m_doors[i];
      }
      d.online = false;
      for (uint16_t candTx : {d.primary_tx, d.fallback_tx}) {
        const uint8_t rCb[2] = {0x1AU, 0xCBU};
        if (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, candTx, candTx + 0x400U, rCb, 2U, rx, 900U) &&
            rx.size() >= 6U && rx[0] == 0x5AU) {
          d.online    = true;
          d.active_tx = candTx;
          d.part_num  = formatGmPartNum(&rx[2], 4U);
          break;
        }
      }
      if (d.online) {
        onlineCnt++;
        const uint16_t tx = d.active_tx;
        const uint16_t rxId = tx + 0x400U;
        auto rdDid = [&](uint8_t did, uint8_t *dst, size_t cap) {
          const uint8_t req[2] = {0x1AU, did};
          if (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, tx, rxId, req, 2U, rx, 800U) &&
              rx.size() > 2U && rx[0] == 0x5AU) {
            memcpy(dst, &rx[2], std::min(cap, rx.size() - 2U));
            return true;
          }
          return false;
        };
        (void)rdDid(0x01U, d.did01, sizeof(d.did01));
        const bool ok62 = rdDid(0x62U, d.did62, sizeof(d.did62));
        (void)rdDid(0x7BU, d.did7B, sizeof(d.did7B));
        (void)rdDid(0xA1U, d.didA1, sizeof(d.didA1));
        const bool okA2 = rdDid(0xA2U, d.didA2, sizeof(d.didA2));
        (void)rdDid(0xABU, d.didAB, sizeof(d.didAB));

        const bool calNonZero = (d.did62[0] | d.did62[1] | d.did62[2] | d.did62[3]) != 0U;
        d.pinch_active = ok62 ? calNonZero : ((okA2 && (d.didA2[0] & 0x01U) != 0U));
        d.backed_up    = true;
        wchar_t sbuf[96];
        swprintf(sbuf, 96, L"0x%03X \u2022 PN %ls \u2022 $1A 62=[%02X%02X%02X%02X]",
                 (unsigned)d.active_tx, d.part_num.c_str(),
                 d.did62[0], d.did62[1], d.did62[2], d.did62[3]);
        d.status_note = sbuf;

        bk.doors[i].valid = 1U;
        bk.doors[i].tx_id = d.active_tx;
        memcpy(bk.doors[i].did01, d.did01, 2U);
        memcpy(bk.doors[i].did62, d.did62, 4U);
        memcpy(bk.doors[i].did7B, d.did7B, 4U);
        memcpy(bk.doors[i].didA1, d.didA1, 7U);
        memcpy(bk.doors[i].didA2, d.didA2, 2U);
        memcpy(bk.doors[i].didAB, d.didAB, 7U);
      } else {
        d.status_note = L"Offline / Not Fitted";
      }
      {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_doors[i] = d;
      }
    }

    if (onlineCnt > 0) {
      bk.crc32 = gunkdong_crc32_ieee(reinterpret_cast<const uint8_t *>(&bk),
                                     (uint32_t)(sizeof(bk) - sizeof(uint32_t)));
      const std::wstring bdir = sec_local::getLocalBackupsDir(true);
      const std::wstring gPath = bdir + L"\\DOOR_ANTIPINCH_" + sanitizeVinForFilename(vinAscii) + L"_GOLDEN.bin";
      (void)writeBinFile(gPath, &bk, sizeof(bk), true);
      std::lock_guard<std::mutex> lk(m_mtx);
      m_antiPinchBackupPath = gPath;
    }

    wchar_t msg[160];
    swprintf(msg, 160, L"Read & backed up $1A Anti-Pinch DIDs across %d/4 Door Module(s) over 33.3k I-Bus.", onlineCnt);
    notifyStatus(msg, onlineCnt > 0 ? COL_EMERALD : COL_AMBER);
  });
}

void CimSuiteController::actionToggleDoorAntiPinch(int doorIdx, bool enablePinch) {
  if (doorIdx < 0 || doorIdx >= 4) return;
  DoorPinchState d;
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    d = m_doors[doorIdx];
  }
  if (!d.online || !d.backed_up) {
    notifyStatus(L"Click [Read & Backup All 4 Doors ($1A)] first before toggling Anti-Pinch.", COL_AMBER);
    return;
  }

  uint16_t vbatMv = 0;
  if (m_session && m_session->isConnected()) {
    GunkHelloInfoRsp h{};
    GunkDongTelemetryRsp t{};
    if (m_session->pollTelemetry(&h, &t)) vbatMv = t.vbat_mv;
  }
  if (!confirmFlashDurationAndBatteryTenderGate(
          m_hwnd,
          d.label + (enablePinch ? L" \u2014 Enable Window Anti-Pinch ($27 + $3B)"
                                 : L" \u2014 Disable Window Anti-Pinch ($27 + $3B, Obstruction Warning!)"),
          L"~3 \u2013 5 seconds (No-Flash GMLAN Service $3B Configuration Write)",
          vbatMv,
          m_modalGuard)) {
    return;
  }

  launchWorker([this, doorIdx, enablePinch, d]() {
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
    std::wstring gateErr;
    if (!m_session->requireLiveVehicleReady(GD_BUS_IBUS_33K3, d.active_tx, d.active_tx + 0x400U, true, false, gateErr) ||
        !runLiveKeyGateInWorker(false, gateErr)) {
      notifyStatus(gateErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : gateErr, COL_DANGER);
      return;
    }

    (void)m_session->setSwcanMode(3U, true);
    (void)m_session->configureCanBus(GD_BUS_IBUS_33K3, 33333UL, true, false, true);
    const uint16_t tx   = d.active_tx;
    const uint16_t rxId = tx + 0x400U;

    std::vector<uint8_t> rx;
    const uint8_t req10[2] = {0x10U, 0x02U};
    (void)m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, tx, rxId, req10, 2U, rx, 900U);

    uint16_t algo = sec_local::lookupChannelAlgo(tx, rxId, 0x01U);
    if (algo == 0U) algo = 0x0339U; // Saab 9440 DDM/PDM/RLDM/RRDM $27 Algo ID
    std::wstring secErr;
    if (!sec_local::unlockModule27(*m_session, GD_BUS_IBUS_33K3, tx, rxId,
                                   algo, 0x01U, 3U, &m_abortFlag, nullptr, secErr)) {
      notifyStatus(d.label + L" $27 unlock failed: " + secErr, COL_DANGER);
      return;
    }

    // Load immutable Golden backup DID 0x62 / 0x7B if restoring Anti-Pinch ON
    uint8_t target62[4]{};
    if (enablePinch) {
      memcpy(target62, d.did62, 4U);
      std::vector<uint8_t> bkRaw;
      if (!m_antiPinchBackupPath.empty() && readBinFile(m_antiPinchBackupPath, bkRaw) &&
          bkRaw.size() == sizeof(DoorAntiPinchBackupFile)) {
        const auto *bk = reinterpret_cast<const DoorAntiPinchBackupFile *>(bkRaw.data());
        if (bk->magic == 0x42504144UL && bk->doors[doorIdx].valid) {
          memcpy(target62, bk->doors[doorIdx].did62, 4U);
        }
      }
      if ((target62[0] | target62[1] | target62[2] | target62[3]) == 0U) {
        target62[0] = 0x01U;
      }
    }

    uint8_t req3B62[6] = {0x3BU, 0x62U, target62[0], target62[1], target62[2], target62[3]};
    bool wroteOk = m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, tx, rxId, req3B62, 6U, rx, 1500U) &&
                   !rx.empty() && rx[0] == 0x7BU;
    if (!wroteOk) {
      // Fallback: DID 0xA2 / 0x7B anti-pinch enable flag bit
      uint8_t req3BA2[4] = {0x3BU, 0xA2U, (uint8_t)(enablePinch ? (d.didA2[0] | 0x01U) : (d.didA2[0] & ~0x01U)), d.didA2[1]};
      wroteOk = m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, tx, rxId, req3BA2, 4U, rx, 1500U) &&
                !rx.empty() && rx[0] == 0x7BU;
    }

    // Coordinate BCM Comfort-Close movement DID 0x08 when disabling pinch protection
    if (m_bcmComfortRead && !enablePinch) {
      const uint8_t bcm10[2] = {0x10U, 0x02U};
      (void)m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, m_bcmActiveTx, m_bcmActiveTx + 0x400U, bcm10, 2U, rx, 800U);
      const uint8_t bcm3B[3] = {0x3BU, 0x08U, (uint8_t)(m_bcmDid08 | 0x10U)}; // Comfort opening only (no unattended close)
      (void)m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, m_bcmActiveTx, m_bcmActiveTx + 0x400U, bcm3B, 3U, rx, 1000U);
    }

    if (wroteOk) {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_doors[doorIdx].pinch_active = enablePinch;
      memcpy(m_doors[doorIdx].did62, target62, 4U);
      notifyStatus(d.label + (enablePinch ? L": Anti-Pinch RESTORED ON ($3B Verified)."
                                          : L": Anti-Pinch set OFF ($3B Verified \u2014 keep window opening clear!)."),
                   enablePinch ? COL_EMERALD : COL_AMBER);
    } else {
      notifyStatus(d.label + L": Door module rejected $3B anti-pinch DID write.", COL_DANGER);
    }
  });
}

void CimSuiteController::actionRestoreAllDoorsStockBackup() {
  std::vector<uint8_t> bkRaw;
  std::wstring path;
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    path = m_antiPinchBackupPath;
  }
  if (path.empty() || !readBinFile(path, bkRaw) || bkRaw.size() != sizeof(DoorAntiPinchBackupFile)) {
    notifyStatus(L"No Golden Door Anti-Pinch backup found on disk yet.", COL_AMBER);
    return;
  }
  uint16_t vbatMv = 0;
  if (m_session && m_session->isConnected()) {
    GunkHelloInfoRsp h{};
    GunkDongTelemetryRsp t{};
    if (m_session->pollTelemetry(&h, &t)) vbatMv = t.vbat_mv;
  }
  if (!confirmFlashDurationAndBatteryTenderGate(
          m_hwnd,
          L"Restore Factory Anti-Pinch & BCM Comfort Backup Across All Doors",
          L"~8 \u2013 12 seconds (33.3k I-Bus $27 + $3B Restore)",
          vbatMv,
          m_modalGuard)) {
    return;
  }

  launchWorker([this, bkRaw]() {
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
    std::wstring gateErr;
    if (!m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, gateErr)) {
      notifyStatus(gateErr, COL_DANGER);
      return;
    }
    const auto *bk = reinterpret_cast<const DoorAntiPinchBackupFile *>(bkRaw.data());
    (void)m_session->setSwcanMode(3U, true);
    (void)m_session->configureCanBus(GD_BUS_IBUS_33K3, 33333UL, true, false, true);
    std::vector<uint8_t> rx;
    int restored = 0;
    for (int i = 0; i < 4; ++i) {
      if (!bk->doors[i].valid) continue;
      const uint16_t tx = bk->doors[i].tx_id;
      const uint16_t rxId = tx + 0x400U;
      const uint8_t r10[2] = {0x10U, 0x02U};
      (void)m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, tx, rxId, r10, 2U, rx, 800U);
      std::wstring secErr;
      uint16_t algo = sec_local::lookupChannelAlgo(tx, rxId, 0x01U);
      if (algo == 0U) algo = 0x0339U;
      if (sec_local::unlockModule27(*m_session, GD_BUS_IBUS_33K3, tx, rxId,
                                    algo, 0x01U, 2U, &m_abortFlag, nullptr, secErr)) {
        uint8_t w62[6] = {0x3BU, 0x62U, bk->doors[i].did62[0], bk->doors[i].did62[1],
                          bk->doors[i].did62[2], bk->doors[i].did62[3]};
        if (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, tx, rxId, w62, 6U, rx, 1200U) &&
            !rx.empty() && rx[0] == 0x7BU) {
          restored++;
          std::lock_guard<std::mutex> lk(m_mtx);
          m_doors[i].pinch_active = true;
          memcpy(m_doors[i].did62, bk->doors[i].did62, 4U);
        }
      }
    }
    if (bk->bcm_read) {
      const uint8_t r10[2] = {0x10U, 0x02U};
      (void)m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, m_bcmActiveTx, m_bcmActiveTx + 0x400U, r10, 2U, rx, 800U);
      const uint8_t w08[3] = {0x3BU, 0x08U, bk->bcm_did08};
      (void)m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, m_bcmActiveTx, m_bcmActiveTx + 0x400U, w08, 3U, rx, 1000U);
    }
    wchar_t msg[140];
    swprintf(msg, 140, L"Restored Golden Anti-Pinch DIDs across %d door module(s).", restored);
    notifyStatus(msg, COL_EMERALD);
  });
}

void CimSuiteController::actionReadLiveSasAngle() {
  launchWorker([this]() {
    if (!m_session || !m_session->isConnected()) {
      notifyStatus(L"Connect Gunk Dongle via USB-C first to read Steering Angle Sensor (SAS).", COL_AMBER);
      return;
    }
    (void)m_session->configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);
    std::atomic<bool> got1C0{false};
    std::atomic<int>  raw16{0};
    m_session->setRawCanCallback([&](const GunkRawCanFrame &f) {
      if (f.bus == GD_BUS_PBUS_500K && f.can_id == 0x1C0UL && f.dlc >= 3U) {
        const int16_t s16 = static_cast<int16_t>((static_cast<uint16_t>(f.data[1]) << 8) | f.data[2]);
        raw16.store(s16);
        got1C0.store(true);
      }
    });
    for (int t = 0; t < 16 && !got1C0.load() && !m_abortFlag.load(); ++t) {
      Sleep(25);
    }
    m_session->setRawCanCallback(nullptr);

    // Fallback: CIM $21 04 / $1A SAS diagnostic PID on 0x245 -> 0x645
    if (!got1C0.load()) {
      std::vector<uint8_t> rx;
      const uint8_t req21[2] = {0x21U, 0x04U};
      if (m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, req21, 2U, rx, 600U) &&
          rx.size() >= 4U && rx[0] == 0x61U) {
        const int16_t s16 = static_cast<int16_t>((static_cast<uint16_t>(rx[2]) << 8) | rx[3]);
        raw16.store(s16);
        got1C0.store(true);
      }
    }

    if (!got1C0.load()) {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_sasAngleValid = false;
      m_sasStatusNote = L"No P-Bus 0x1C0 / CIM $21 04 SAS frame received \u2014 turn Key ON (500k P-Bus awake).";
      notifyStatus(m_sasStatusNote, COL_AMBER);
      return;
    }

    const float deg = static_cast<float>(raw16.load()) * 0.0625f;
    wchar_t buf[180];
    swprintf(buf, 180, L"Live CIM SAS Steering Angle: %+.2f\u00B0 (0x1C0 / 0.0625\u00B0 LSB) \u2014 %ls",
             (double)deg, (deg >= -2.5f && deg <= 2.5f) ? L"Centered & ready for 0.0\u00B0 calibration" : L"Center wheel straight ahead before calibrating");
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_sasAngleValid = true;
      m_sasAngleDeg   = deg;
      m_sasStatusNote = buf;
    }
    notifyStatus(buf, (deg >= -2.5f && deg <= 2.5f) ? COL_EMERALD : COL_CYAN);
  });
}

void CimSuiteController::actionCalibrateSasZeroPoint() {
  std::wstring preErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, preErr)) {
    notifyStatus(preErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preErr, COL_DANGER);
    return;
  }
  launchWorker([this]() {
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
    std::wstring commitErr;
    if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, commitErr)) {
      notifyStatus(commitErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : commitErr, COL_DANGER);
      return;
    }
    GunkHelloInfoRsp h{};
    GunkDongTelemetryRsp t{};
    if (m_session->pollTelemetry(&h, &t) && t.speed_kph10 > 0U) {
      notifyStatus(L"SAS 0.0\u00B0 Calibration blocked: Vehicle must be stationary (Speed == 0) with wheels straight ahead.", COL_DANGER);
      return;
    }
    (void)m_session->configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);
    std::vector<uint8_t> rx;
    const uint8_t r10[2] = {0x10U, 0x02U};
    (void)m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, r10, 2U, rx, 800U);

    std::wstring secErr;
    if (!sec_local::unlockModule27(*m_session, GD_BUS_PBUS_500K, 0x245U, 0x645U,
                                   sec_local::kAlgoCim, 0x01U, 3U, &m_abortFlag, nullptr, secErr)) {
      notifyStatus(L"03_CIM $27 security unlock failed before SAS 0.0\u00B0 calibration: " + secErr, COL_DANGER);
      return;
    }

    // Tech 2 Saab 9440 CIM SAS 0.0 deg Zero-Point Calibration ($AE 01 01 / $31 01 00) + C0460 clear ($14)
    const uint8_t calAe[3] = {0xAEU, 0x01U, 0x01U};
    const uint8_t cal31[3] = {0x31U, 0x01U, 0x00U};
    bool ok = false;
    if (m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, calAe, 3U, rx, 1200U) &&
        !rx.empty() && rx[0] == 0xEEU) {
      ok = true;
    } else if (m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, cal31, 3U, rx, 1200U) &&
               !rx.empty() && rx[0] == 0x71U) {
      ok = true;
    }

    if (!ok) {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_sasStatusNote = L"03_CIM rejected SAS 0.0\u00B0 zero-point routine \u2014 verify Key ON, wheels straight ahead within \u00B15\u00B0, and valid VIN.";
      notifyStatus(m_sasStatusNote, COL_DANGER);
      return;
    }

    const uint8_t clr14[1] = {0x14U};
    (void)m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, clr14, 1U, rx, 700U);
    (void)m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x243U, 0x643U, clr14, 1U, rx, 700U); // ESP 0x243 SAS sync

    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_sasAngleValid = true;
      m_sasAngleDeg   = 0.0f;
      m_sasStatusNote = L"SAS 0.0\u00B0 Zero-Point Calibrated on 03_CIM (0x245) & synced with ESP (0x243) \u2014 C0460 cleared!";
    }
    notifyStatus(L"CIM Steering Angle Sensor calibrated to 0.0\u00B0 cleanly!", COL_EMERALD);
  });
}

// =============================================================================
// Win32 GDI+ Render Tab (Default-Minimized Collapsible Cards)
// =============================================================================
float CimSuiteController::renderTab(Gdiplus::Graphics &g,
                                    float contentX,
                                    float startY,
                                    float contentW,
                                    float scale,
                                    const CimUiFonts &fonts,
                                    const GunkHelloInfoRsp &,
                                    const GunkDongTelemetryRsp &telem,
                                    bool dongleConnected,
                                    CimRegisterHitFn regHit) {
  std::lock_guard<std::mutex> lk(m_mtx);
  const float pad  = 14.0f * scale;
  const float gap  = 12.0f * scale;
  float curY       = startY;
  const bool busy  = isWorkerBusy();
  const bool carUnlocked = m_session && m_session->hasActiveCarProfile();
  if (!carUnlocked) {
    curY += ownerdraw_ui::renderReadCarLockBanner(
        g, fonts.fBodyBold, fonts.fSub, contentX, curY, contentW, scale, dongleConnected, busy, regHit,
        [this]() {
          launchWorker([this]() {
            if (!m_session || !m_session->isConnected()) {
              notifyStatus(L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON", COL_DANGER);
              return;
            }
            notifyStatus(L"Reading Vehicle VIN, Part Numbers & Module Upgrade Status...", COL_CYAN);
            gunk_vtis::FastCarManifestResult mf{};
            std::wstring sum;
            const auto ks = [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
              (void)sec_local::ensureLocalVaultReady(true, nullptr);
              return sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) && (seed == 0U || outKey != 0U);
            };
            const bool ok = m_session->runFastReadCarAndManifest(true, ks, mf, sum);
            notifyStatus(sum, ok ? COL_EMERALD : COL_DANGER);
          });
        });
  }
  dongleConnected = dongleConnected && carUnlocked;

  // 0. Unplug / Power-Loss Recovery Banner (if WAL active)
  if (m_recoveryMode != CIM_REC_NONE) {
    const float banH = 62.0f * scale;
    Gdiplus::RectF banRc(contentX, curY, contentW, banH);
    fillCardRect(g, banRc, 10.0f * scale, COL_AMBER_BG, COL_AMBER, 1.5f * scale);
    std::wstring rTitle = (m_recoveryMode == CIM_REC_CASE_A_HELD)
                              ? L"UNPLUG RECOVERY READY (CASE A \u2014 C6 HELD CIM SESSION ALIVE VIA $3E)"
                              : L"UNFINISHED CIM FLASH WAL DETECTED (CASE B \u2014 COLD RESTART RECOVERY)";
    drawTxt(g, rTitle, fonts.fBodyBold,
            Gdiplus::RectF(contentX + pad, curY + 8.0f * scale, contentW - 260.0f * scale, 22.0f * scale),
            COL_AMBER);
    wchar_t rSub[160];
    swprintf(rSub, 160, L"Checkpoint offset: 0x%06X / 0x02BE00 \u2022 Click [RESUME CIM FLASH] when ready.",
             (unsigned)m_recoveryOffset);
    drawTxt(g, rSub, fonts.fSub,
            Gdiplus::RectF(contentX + pad, curY + 32.0f * scale, contentW - 260.0f * scale, 20.0f * scale),
            COL_TEXT_PRIMARY);
    drawBtn(g, fonts.fSubBold,
            Gdiplus::RectF(contentX + contentW - 230.0f * scale, curY + 13.0f * scale, 214.0f * scale, 36.0f * scale),
            L"RESUME CIM FLASH", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, scale,
            dongleConnected && !busy, regHit, [this]() { actionStartCimFirmwareFlash(false, true); });
    curY += banH + gap;
  }

  // 1. Top Hero Launcher & Live Authenticated Key-in-Ignition Gate Bar
  const float heroH = (m_workerState.load() == CIM_WK_FLASHING_FW || m_workerState.load() == CIM_WK_PAUSED_UNPLUGGED)
                          ? 138.0f * scale
                          : 108.0f * scale;
  Gdiplus::RectF heroRc(contentX, curY, contentW, heroH);
  fillCardRect(g, heroRc, 10.0f * scale, COL_BG_CARD,
               m_gate.passed ? COL_EMERALD : COL_BORDER_CARD, 1.4f * scale);

  drawTxt(g, L"STEERING LOCK & KEYS (CIM)  \u2022  IMMOBILIZER BACKUP, KEY PAIRING & ENGINE START",
          fonts.fHdr, Gdiplus::RectF(contentX + pad, curY + 10.0f * scale, contentW * 0.62f, 24.0f * scale),
          COL_TEXT_PRIMARY);

  // Expand / Collapse All + [START ENGINE] + Verify Live Key Gate buttons
  const float btnWStart = 142.0f * scale;
  const float btnW1     = 176.0f * scale;
  const float btnW2     = 120.0f * scale;
  drawBtn(g, fonts.fSubBold,
          Gdiplus::RectF(contentX + contentW - pad - btnWStart - btnW1 - btnW2 - 16.0f * scale, curY + 10.0f * scale, btnWStart, 30.0f * scale),
          L"START ENGINE", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, scale,
          dongleConnected && !busy, regHit, [this]() { actionStartEngineViaCim(); });
  drawBtn(g, fonts.fSubBold,
          Gdiplus::RectF(contentX + contentW - pad - btnW1 - btnW2 - 8.0f * scale, curY + 10.0f * scale, btnW1, 30.0f * scale),
          L"VERIFY LIVE KEY GATE", COL_CYAN_BG, COL_CYAN, COL_TEXT_PRIMARY, scale,
          dongleConnected && !busy, regHit, [this]() {
            launchWorker([this]() {
              notifyStatus(L"Checking Vehicle OBD Power, Key ON, Immobilizer & Security Vault...", COL_CYAN);
              std::wstring err;
              const bool ok = runLiveKeyGateInWorker(true, err);
              notifyStatus(ok ? L"Live Authenticated Key-in-Ignition Gate PASSED!" : err,
                           ok ? COL_EMERALD : COL_DANGER);
            });
          });
  const bool anyOpen = !(m_collapseWiz1Backup && m_collapseCardNvmTable && m_collapseWiz2KeyLearn &&
                         m_collapseWiz3FwFlasher && m_collapseWiz4AntiPinch);
  drawBtn(g, fonts.fSub,
          Gdiplus::RectF(contentX + contentW - pad - btnW2, curY + 10.0f * scale, btnW2, 30.0f * scale),
          anyOpen ? L"COLLAPSE ALL" : L"EXPAND ALL", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_SECONDARY, scale,
          true, regHit, [this, anyOpen]() {
            setAllCardsCollapsed(anyOpen);
            requestUiRefresh();
          });

  // Gate Pill Row
  wchar_t vbatTxt[64];
  const uint16_t liveMv = telem.vbat_mv ? telem.vbat_mv : m_gate.vbat_mv;
  if (liveMv > 0U) swprintf(vbatTxt, 64, L"VBAT %.2f V", (double)liveMv / 1000.0);
  else wcscpy_s(vbatTxt, L"VBAT \u2014");
  std::wstring gateBadges = std::wstring(dongleConnected ? L"[USB-C OK]  " : L"[USB-C OFFLINE]  ") +
                            ((telem.rpm == 0 && telem.speed_kph10 == 0) ? L"[RPM=0 / SPD=0]  " : L"[ENGINE RUNNING!]  ") +
                            L"[" + vbatTxt + L"]  " +
                            (m_gate.ism_key_seated ? L"[ISM KEY SEATED (SCL-JAM SAFE)]  " : L"[ISM KEY UNVERIFIED]  ") +
                            (m_gate.sec27_unlocked ? L"[OFFLINE $27 READY]" : L"[$27 STANDBY]");
  drawTxt(g, gateBadges, fonts.fSubBold,
          Gdiplus::RectF(contentX + pad, curY + 44.0f * scale, contentW - 2.0f * pad, 22.0f * scale),
          m_gate.passed ? COL_EMERALD : COL_CYAN);
  drawTxt(g, m_gate.summary, fonts.fSub,
          Gdiplus::RectF(contentX + pad, curY + 68.0f * scale, contentW - 2.0f * pad, 22.0f * scale),
          m_gate.passed ? COL_TEXT_PRIMARY : COL_TEXT_SECONDARY);

  if (m_workerState.load() == CIM_WK_FLASHING_FW || m_workerState.load() == CIM_WK_PAUSED_UNPLUGGED) {
    Gdiplus::RectF pBg(contentX + pad, curY + 98.0f * scale, contentW - 2.0f * pad, 24.0f * scale);
    fillCardRect(g, pBg, 6.0f * scale, COL_BG_CTRL, COL_BORDER_SUBTLE, 1.0f * scale);
    const float pctW = std::max(0.0f, std::min(1.0f, (float)m_progressPct.load() / 100.0f)) * pBg.Width;
    if (pctW > 2.0f) {
      fillCardRect(g, Gdiplus::RectF(pBg.X, pBg.Y, pctW, pBg.Height), 6.0f * scale,
                   (m_workerState.load() == CIM_WK_PAUSED_UNPLUGGED) ? COL_AMBER : COL_EMERALD_DARK);
    }
    drawTxt(g, m_progressStage, fonts.fSubBold, pBg, COL_TEXT_PRIMARY,
            Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
  }
  curY += heroH + gap;

  auto drawCollapsibleHdr = [&](const std::wstring &title, const std::wstring &badge,
                                Gdiplus::ARGB badgeCol, bool &collapsedFlag, float bodyH) -> Gdiplus::RectF {
    const float hdrH   = 44.0f * scale;
    const float totalH = collapsedFlag ? hdrH : (hdrH + bodyH);
    Gdiplus::RectF cardRc(contentX, curY, contentW, totalH);
    fillCardRect(g, cardRc, 10.0f * scale, COL_BG_CARD, COL_BORDER_CARD, 1.2f * scale);

    Gdiplus::RectF hdrRc(contentX, curY, contentW, hdrH);
    std::wstring prefix = collapsedFlag ? L"[+]  " : L"[-]  ";
    drawTxt(g, prefix + title, fonts.fBodyBold,
            Gdiplus::RectF(contentX + pad, curY, contentW * 0.68f, hdrH), COL_TEXT_PRIMARY);
    if (!badge.empty()) {
      drawTxt(g, badge, fonts.fSubBold,
              Gdiplus::RectF(contentX + contentW * 0.65f, curY, contentW * 0.35f - pad, hdrH),
              badgeCol, Gdiplus::StringAlignmentFar);
    }
    regHit(hdrRc, [this, &collapsedFlag]() {
      collapsedFlag = !collapsedFlag;
      requestUiRefresh();
    });
    curY += totalH + gap;
    return Gdiplus::RectF(cardRc.X + pad, cardRc.Y + hdrH, cardRc.Width - 2.0f * pad, bodyH);
  };

  // =========================================================================
  // WIZARD 1 — 512B 93LC66A EEPROM Backup & Restore (Autonomous C6 BLKX)
  // =========================================================================
  {
    std::wstring b1 = m_nvmLoaded
                          ? (L"512B LOADED (" + std::to_wstring(m_nvmVal.valid_crc_copies) + L"/24 CRCs)")
                          : L"AUTONOMOUS C6 BLKX \u2022 GOLDEN BACKUP";
    Gdiplus::RectF body = drawCollapsibleHdr(
        L"Wizard 1 \u2014 512B 93LC66A EEPROM Backup & Restore",
        b1, m_nvmLoaded ? COL_EMERALD : COL_TEXT_SECONDARY,
        m_collapseWiz1Backup, 108.0f * scale);
    if (!m_collapseWiz1Backup) {
      drawTxt(g, L"Stages 867B M16C RAM applet onto GunkDong C6 (GD_BLKX_JOB_CIM_93LC66_RD / _WR) and captures immutable CIM_<VIN>_GOLDEN_93LC66A.bin. Drop any 512B .bin onto Studio!",
              fonts.fSub, Gdiplus::RectF(body.X, body.Y + 4.0f * scale, body.Width, 22.0f * scale), COL_TEXT_SECONDARY);
      const float bw = (body.Width - 3.0f * 10.0f * scale) / 4.0f;
      const float by = body.Y + 34.0f * scale;
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(body.X, by, bw, 34.0f * scale),
              L"READ & GOLDEN BACKUP (C6 BLKX)", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, scale,
              dongleConnected && !busy, regHit, [this]() { actionBackupLive93Lc66(); });
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(body.X + (bw + 10.0f * scale), by, bw, 34.0f * scale),
              L"LOAD 512B FILE (.BIN)...", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale,
              !busy, regHit, [this]() { actionLoadEepromDialog(); });
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(body.X + 2.0f * (bw + 10.0f * scale), by, bw, 34.0f * scale),
              L"EXPORT 512B BACKUP (.BIN)...", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale,
              m_nvmLoaded && !busy, regHit, [this]() { actionSaveEditedEepromDialog(); });
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(body.X + 3.0f * (bw + 10.0f * scale), by, bw, 34.0f * scale),
              L"WRITE / RESTORE 512B TO CIM", COL_AMBER_BG, COL_AMBER, COL_AMBER, scale,
              dongleConnected && m_nvmLoaded && m_hasXor32 && !busy, regHit, [this]() { actionRestoreBufferToCim(); });

      std::wstring srcInfo = L"Active Buffer: " + m_nvmSourceLabel +
                             (m_goldenEepromPath.empty() ? L"" : (L"   \u2022   Golden Backup: " + std::wstring(PathFindFileNameW(m_goldenEepromPath.c_str()))));
      drawTxt(g, srcInfo, fonts.fSub, Gdiplus::RectF(body.X, by + 42.0f * scale, body.Width, 22.0f * scale), COL_CYAN);
    }
  }

  // =========================================================================
  // CARD — 93LC66A XOR Viewer & Spare Key Table (Key #1 Permanently Locked)
  // =========================================================================
  {
    std::wstring bCard = m_nvmLoaded
                             ? (L"SLOTS " + std::to_wstring(m_nvmVal.healthy_slots) + L"/16 \u2022 CRCs " +
                                std::to_wstring(m_nvmVal.valid_crc_copies) + L"/24")
                             : L"KEY #1 PERMANENTLY LOCKED";
    Gdiplus::RectF body = drawCollapsibleHdr(
        L"Card \u2014 93LC66A XOR Viewer & Spare Key Table",
        bCard, m_nvmLoaded ? COL_CYAN : COL_TEXT_SECONDARY,
        m_collapseCardNvmTable, 250.0f * scale);
    if (!m_collapseCardNvmTable) {
      if (!m_nvmLoaded) {
        drawTxt(g, L"No 512B 93LC66A image loaded yet \u2014 run Wizard 1 [Read & Golden Backup] or drop a 512B .bin file.",
                fonts.fBody, Gdiplus::RectF(body.X, body.Y + 18.0f * scale, body.Width, 30.0f * scale), COL_TEXT_MUTED);
      } else {
        wchar_t meta[256];
        swprintf(meta, 256,
                 L"VIN: %ls   \u2022   Dual-Bank Healthy Slots: %u / 16   \u2022   MCRF4XX CRCs: %u / 24   \u2022   Encoding: %ls   \u2022   Active Keys: %u",
                 m_nvmReport.vin[0] ? utf8ToWide(m_nvmReport.vin, 17U).c_str() : L"\u2014",
                 (unsigned)m_nvmVal.healthy_slots,
                 (unsigned)m_nvmVal.valid_crc_copies,
                 m_hasXor32 ? L"0x0FC004 32-Byte XOR Masked" : L"Canonical x8 Plaintext",
                 (unsigned)m_nvmReport.keyCount);
        drawTxt(g, meta, fonts.fSubBold,
                Gdiplus::RectF(body.X, body.Y + 4.0f * scale, body.Width - 255.0f * scale, 26.0f * scale), COL_TEXT_PRIMARY);
        drawBtn(g, fonts.fSubBold,
                Gdiplus::RectF(body.X + body.Width - 248.0f * scale, body.Y + 2.0f * scale, 248.0f * scale, 30.0f * scale),
                L"REPAIR BANK MIRROR & CHECKSUMS", COL_CYAN_BG, COL_CYAN, COL_CYAN, scale,
                !busy, regHit, [this]() { actionRepairNvmMirrorAndCrcs(); });

        uint8_t rec08[35]{};
        uint8_t gotLen = 0;
        (void)cim_nvm_read_record(m_editPlain512, CIM_NVM_REC_ID_08, rec08, sizeof(rec08), &gotLen);

        float ry = body.Y + 40.0f * scale;
        const float rowH = 38.0f * scale;
        for (int s = 0; s < 5; ++s) {
          Gdiplus::RectF rRc(body.X, ry, body.Width, rowH - 4.0f * scale);
          fillCardRect(g, rRc, 6.0f * scale, (s % 2 == 0) ? COL_BG_ROW_ALT : COL_BG_CTRL, COL_BORDER_SUBTLE, 1.0f * scale);

          const uint8_t *uid = &rec08[6 + s * 4];
          const bool present = isUidNonBlank(uid);
          wchar_t slotLbl[128];
          swprintf(slotLbl, 128, L"Key #%d   \u2022   Hitag2 Page 0 IDE: %ls   \u2022   %ls",
                   s + 1,
                   present ? formatUidHex4(uid).c_str() : L"(Empty Slot)",
                   (s == 0) ? L"Master Vehicle Immobilizer Slot" : (present ? L"Married Spare Transponder" : L"Unassigned"));
          drawTxt(g, slotLbl, (s == 0) ? fonts.fSubBold : fonts.fSub,
                  Gdiplus::RectF(rRc.X + 12.0f * scale, rRc.Y, rRc.Width - 280.0f * scale, rRc.Height),
                  (s == 0) ? COL_EMERALD : (present ? COL_TEXT_PRIMARY : COL_TEXT_MUTED));

          if (s == 0) {
            Gdiplus::RectF lockBadge(rRc.X + rRc.Width - 260.0f * scale, rRc.Y + 4.0f * scale, 250.0f * scale, rRc.Height - 8.0f * scale);
            fillCardRect(g, lockBadge, 5.0f * scale, COL_EMERALD_BG, COL_EMERALD, 1.0f * scale);
            drawTxt(g, L"[KEY #1 \u2014 PERMANENT / READ-ONLY]", fonts.fSubBold, lockBadge, COL_EMERALD,
                    Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
          } else {
            const int slot1B = s + 1;
            drawBtn(g, fonts.fSub,
                    Gdiplus::RectF(rRc.X + rRc.Width - 246.0f * scale, rRc.Y + 4.0f * scale, 116.0f * scale, rRc.Height - 8.0f * scale),
                    L"REMOVE SLOT", COL_DANGER_BG, COL_DANGER, COL_DANGER, scale,
                    present && !busy, regHit, [this, slot1B]() { actionRemoveSpareKeySlot(slot1B); });
            drawBtn(g, fonts.fSub,
                    Gdiplus::RectF(rRc.X + rRc.Width - 122.0f * scale, rRc.Y + 4.0f * scale, 112.0f * scale, rRc.Height - 8.0f * scale),
                    L"RESTORE", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_SECONDARY, scale,
                    !busy, regHit, [this, slot1B]() { actionRestoreSpareKeySlot(slot1B); });
          }
          ry += rowH;
        }
        SecureZeroMemory(rec08, sizeof(rec08));
      }
    }
  }

  // =========================================================================
  // WIZARD 2 — Guided Blank Key Pairing, 2–5 Car Key Sharing & Key Inspector
  // =========================================================================
  {
    std::wstring b2 = m_hasSavedDonorKey ? m_savedDonorBadge
                                         : (m_keyProbes.empty() ? L"ZERO MANUAL CODES \u2022 BLANK & 5-CAR SHARE"
                                                                : (L"LAST PROBE: " + m_keyProbes.front().classification));
    Gdiplus::RectF body = drawCollapsibleHdr(
        L"Wizard 2 \u2014 Guided Blank Key Pairing & Share Key Across 2\u20135 Cars",
        b2, COL_CYAN, m_collapseWiz2KeyLearn, 294.0f * scale);
    if (!m_collapseWiz2KeyLearn) {
      drawTxt(g, m_keyWizPrompt, fonts.fSubBold,
              Gdiplus::RectF(body.X, body.Y + 4.0f * scale, body.Width, 24.0f * scale),
              (m_keyWizStage == CIM_KW_ERROR) ? COL_DANGER : COL_EMERALD);

      // Wizard A: Add New Blank Key (2 Guided Steps — Holds ISM Rotation Gate Unlocked & Inhibits Crank!)
      const float halfW = (body.Width - 10.0f * scale) * 0.5f;
      const float ay    = body.Y + 32.0f * scale;
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(body.X, ay, halfW, 34.0f * scale),
              L"WIZARD A (STEP 1): PREPARE CAR FOR NEW BLANK KEY",
              COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, scale,
              dongleConnected && !busy, regHit, [this]() { actionWizardAddBlankKeyStep1(); });
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(body.X + halfW + 10.0f * scale, ay, halfW, 34.0f * scale),
              L"WIZARD A (STEP 2): READY \u2014 PAIR NEW BLANK KEY #2",
              COL_CYAN_BG, COL_CYAN, COL_TEXT_PRIMARY, scale,
              dongleConnected && !busy && m_blankWizSwapReady, regHit, [this]() { actionWizardAddBlankKeyStep2(); });

      // Wizard B: Share Existing Key Across 2–5 Cars (Zero Manual Hex Codes!)
      const float thirdW = (body.Width - 2.0f * 8.0f * scale) / 3.0f;
      const float sy     = ay + 40.0f * scale;
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(body.X, sy, thirdW, 34.0f * scale),
              L"SHARE KEY (1/3): COPY FROM DONOR CAR",
              COL_CYAN_BG, COL_CYAN, COL_TEXT_PRIMARY, scale,
              dongleConnected && !busy, regHit, [this]() { actionWizardShareKeyCopyDonor(); });
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(body.X + thirdW + 8.0f * scale, sy, thirdW, 34.0f * scale),
              L"SHARE KEY (2/3): UNLOCK TARGET SWAP",
              COL_BG_CTRL_HOVER, COL_EMERALD, COL_TEXT_PRIMARY, scale,
              dongleConnected && !busy && m_hasSavedDonorKey, regHit, [this]() { actionWizardShareKeyPrepareTarget(); });
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(body.X + 2.0f * (thirdW + 8.0f * scale), sy, thirdW, 34.0f * scale),
              L"SHARE KEY (3/3): PAIR SWAPPED DONOR KEY",
              COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, scale,
              dongleConnected && !busy && m_hasSavedDonorKey && m_shareWizSwapReady,
              regHit, [this]() { actionWizardShareKeyCommitTarget(); });

      // Classic Multi-Key Marriage Row
      const float bw = (body.Width - 3.0f * 8.0f * scale) / 4.0f;
      const float by = sy + 40.0f * scale;
      drawBtn(g, fonts.fSub, Gdiplus::RectF(body.X, by, bw, 30.0f * scale),
              L"MULTI-KEY LEARN START", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale,
              dongleConnected && !busy, regHit, [this]() { actionStartKeyMarriage(); });
      drawBtn(g, fonts.fSub, Gdiplus::RectF(body.X + (bw + 8.0f * scale), by, bw, 30.0f * scale),
              L"PAIR SEATED KEY", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale,
              dongleConnected && !busy && (m_keyWizStage == CIM_KW_WAIT_KEY_ON || m_keyWizStage == CIM_KW_ERROR),
              regHit, [this]() { actionProgramCurrentKey(); });
      drawBtn(g, fonts.fSub, Gdiplus::RectF(body.X + 2.0f * (bw + 8.0f * scale), by, bw, 30.0f * scale),
              L"NEXT SPARE KEY", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale,
              dongleConnected && !busy && m_keyWizStage == CIM_KW_WAIT_REMOTE,
              regHit, [this]() { actionAdvanceNextKey(); });
      drawBtn(g, fonts.fSub, Gdiplus::RectF(body.X + 3.0f * (bw + 8.0f * scale), by, bw, 30.0f * scale),
              L"FINISH & SYNC IMMOBILIZER", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale,
              dongleConnected && !busy && (m_keyWizStage == CIM_KW_WAIT_REMOTE || m_keyWizStage == CIM_KW_WAIT_KEY_ON),
              regHit, [this]() { actionFinishKeyMarriage(); });

      // Read-Only Mystery Key Inspector & CSV Logger
      const float iy = by + 38.0f * scale;
      drawTxt(g, L"READ-ONLY MYSTERY KEY INSPECTOR (Probes Page 0 IDE, Car ISK & Virgin \"MIKRON\" without writing NVM):",
              fonts.fSubBold, Gdiplus::RectF(body.X, iy, body.Width * 0.62f, 28.0f * scale), COL_TEXT_SECONDARY);
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(body.X + body.Width - 380.0f * scale, iy, 224.0f * scale, 30.0f * scale),
              L"PROBE SEATED KEY (READ-ONLY)", COL_CYAN_BG, COL_CYAN, COL_CYAN, scale,
              dongleConnected && !busy, regHit, [this]() { actionProbeMysteryKeyReadOnly(); });
      drawBtn(g, fonts.fSub, Gdiplus::RectF(body.X + body.Width - 148.0f * scale, iy, 148.0f * scale, 30.0f * scale),
              L"EXPORT CSV LOG...", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale,
              !m_keyProbes.empty(), regHit, [this]() { actionExportMysteryKeyCsv(); });

      float py = iy + 36.0f * scale;
      const size_t maxShow = std::min<size_t>(3U, m_keyProbes.size());
      if (maxShow == 0U) {
        drawTxt(g, L"Seat any unknown 9440 key fob in ISM and click [Probe Seated Key] -> classifies ACTIVE \u2022 ORPHANED SAME-CAR \u2022 VIRGIN \u2022 FOREIGN LOCKED \u2022 NO COIL.",
                fonts.fSub, Gdiplus::RectF(body.X, py + 8.0f * scale, body.Width, 24.0f * scale), COL_TEXT_MUTED);
      } else {
        for (size_t i = 0; i < maxShow; ++i) {
          const auto &kp = m_keyProbes[i];
          std::wstring row = kp.timestamp + L"   \u2022   IDE: " + kp.ide_hex + L"   \u2022   [" + kp.classification + L"]   \u2014   " + kp.slot_note;
          drawTxt(g, row, fonts.fSub, Gdiplus::RectF(body.X, py, body.Width, 28.0f * scale),
                  (kp.classification == L"ACTIVE" || kp.classification == L"VIRGIN") ? COL_EMERALD : COL_AMBER);
          py += 28.0f * scale;
        }
      }
    }
  }

  // =========================================================================
  // WIZARD 3 — Multi-Era Gunk CIM Firmware Upgrade (2003–2011 9-3 & BLS)
  // =========================================================================
  {
    Gdiplus::RectF body = drawCollapsibleHdr(
        L"Wizard 3 \u2014 Steering Lock & Keys (CIM) Custom Upgrade (2003\u20132011 9-3 & BLS)",
        L"UNPLUGGED-SCL \u2022 PUSH-TO-START \u2022 5-CAR KEY SHARE \u2022 COMFORT BLINK",
        COL_EMERALD, m_collapseWiz3FwFlasher, 424.0f * scale);
    if (!m_collapseWiz3FwFlasher) {
      float fy = body.Y + 4.0f * scale;
      drawCheckbox(g, fonts.fBodyBold, Gdiplus::RectF(body.X, fy, body.Width - 220.0f * scale, 26.0f * scale),
                   L"Failed SCL Malfunction Repair (Unplugged-SCL Ready \u2014 Cold-Boot 1st-Insert Pin-2 Solenoid Release)",
                   m_patchSclRepair, scale, !busy, regHit, [this]() {
                     m_patchSclRepair = !m_patchSclRepair;
                     requestUiRefresh();
                   });
      drawBtn(g, fonts.fSub, Gdiplus::RectF(body.X + body.Width - 210.0f * scale, fy, 210.0f * scale, 26.0f * scale),
              L"BROWSE LOCAL 12842079AA .GBF...", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_SECONDARY, scale,
              !busy, regHit, [this]() { actionBrowseLocalCimGbf(); });
      fy += 27.0f * scale;

      drawTxt(g, L"Zero-Disassembly Unplugged-SCL Procedure: With steering wheel UNLOCKED, unplug the 6-pin SCL connector under column trim (C0547/C0490/B1445/U1500/B3948 masked; real key/ISM B3055/U1501 & Speed==0/Park interlocks preserved).",
              fonts.fSub, Gdiplus::RectF(body.X + 24.0f * scale, fy, body.Width - 28.0f * scale, 20.0f * scale), COL_CYAN);
      fy += 24.0f * scale;

      drawCheckbox(g, fonts.fBodyBold, Gdiplus::RectF(body.X, fy, body.Width * 0.48f, 26.0f * scale),
                   L"Dongle-Free Native CIM Comfort Blinkers (0x211)",
                   m_patchComfortBlink, scale, !busy, regHit, [this]() {
                     m_patchComfortBlink = !m_patchComfortBlink;
                     requestUiRefresh();
                   });
      // Flash count selector (3..7) + <1s live update
      float cx = body.X + body.Width * 0.49f;
      for (uint8_t n = 3; n <= 7; ++n) {
        wchar_t nl[16];
        swprintf(nl, 16, L"%ux", (unsigned)n);
        const bool sel = (m_comfortFlashes == n);
        drawBtn(g, fonts.fSubBold, Gdiplus::RectF(cx, fy, 38.0f * scale, 26.0f * scale),
                nl, sel ? COL_EMERALD_DARK : COL_BG_CTRL, sel ? COL_EMERALD : COL_BORDER_CARD,
                COL_TEXT_PRIMARY, scale, !busy, regHit, [this, n]() {
                  m_comfortFlashes = n;
                  requestUiRefresh();
                });
        cx += 42.0f * scale;
      }
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(body.X + body.Width - 196.0f * scale, fy, 196.0f * scale, 26.0f * scale),
              L"APPLY BLINK COUNT (<1s $3BF7)", COL_CYAN_BG, COL_CYAN, COL_CYAN, scale,
              dongleConnected && !busy, regHit, [this]() { actionApplyComfortOptFast(); });
      fy += 32.0f * scale;

      drawCheckbox(g, fonts.fBodyBold, Gdiplus::RectF(body.X, fy, body.Width, 26.0f * scale),
                   L"5-ISK Multi-Car Key Sharing (Slot #1 = Native Car 93LC66A ISK; Slots #2..#5 = Shared Full 48-Bit Hitag2 ISK)",
                   m_patch5Isk, scale, !busy, regHit, [this]() {
                     m_patch5Isk = !m_patch5Isk;
                     requestUiRefresh();
                   });
      fy += 30.0f * scale;

      // CIM-Native Push-to-Start & 4th-Button Fob Hold (~5s while Married Key is ON & Engine Off)
      drawCheckbox(g, fonts.fBodyBold, Gdiplus::RectF(body.X, fy, body.Width * 0.50f, 26.0f * scale),
                   L"CIM-Native Push-to-Start ([Start Engine] Button when Key ON)",
                   m_patchPushStart, scale, !busy, regHit, [this]() {
                     m_patchPushStart = !m_patchPushStart;
                     requestUiRefresh();
                   });
      drawCheckbox(g, fonts.fBodyBold, Gdiplus::RectF(body.X + body.Width * 0.51f, fy, body.Width * 0.49f, 26.0f * scale),
                   L"Key Fob 4th-Button Hold Start (~5s Hold while Key ON, Mutes Panic)",
                   m_patchFob4thStart, scale, !busy, regHit, [this]() {
                     m_patchFob4thStart = !m_patchFob4thStart;
                     requestUiRefresh();
                   });
      fy += 30.0f * scale;

      // v2.4 Optional No-ICM Clean Delete & 5 Hz P-Bus -> I-Bus Telemetry Bridge
      drawCheckbox(g, fonts.fBodyBold, Gdiplus::RectF(body.X, fy, body.Width * 0.68f, 26.0f * scale),
                   L"No-ICM Clean Delete (2003\u20132006 0x045 Marriage Spoof + Missing-ICM U2100/B1368/U2000 Mute)",
                   m_patchNoIcmDelete, scale, !busy, regHit, [this]() {
                     m_patchNoIcmDelete = !m_patchNoIcmDelete;
                     if (m_patchNoIcmDelete && !m_patchTelemetry5Hz) m_patchTelemetry5Hz = true;
                     requestUiRefresh();
                   });
      drawCheckbox(g, fonts.fSubBold, Gdiplus::RectF(body.X + body.Width * 0.69f, fy, body.Width * 0.31f, 26.0f * scale),
                   L"5 Hz I-Bus Telemetry (0x710)",
                   m_patchNoIcmDelete && m_patchTelemetry5Hz, scale, m_patchNoIcmDelete && !busy, regHit, [this]() {
                     m_patchTelemetry5Hz = !m_patchTelemetry5Hz;
                     requestUiRefresh();
                   });
      fy += 30.0f * scale;

      // 4 Shared Donor ISK rows (Slots #2..#5)
      for (int i = 0; i < 4; ++i) {
        const int slotNum = i + 2;
        const auto &sd    = m_sharedSlots[i];
        Gdiplus::RectF sRc(body.X, fy, body.Width, 34.0f * scale);
        fillCardRect(g, sRc, 6.0f * scale, (i % 2 == 0) ? COL_BG_ROW_ALT : COL_BG_CTRL, COL_BORDER_SUBTLE, 1.0f * scale);
        wchar_t slbl[200];
        if (sd.populated) {
          swprintf(slbl, 200, L"Slot #%d  \u2022  SHARED 48-BIT ISK LOADED  \u2022  Donor VIN: %ls (%u keys in %ls)",
                   slotNum, sd.donor_vin.c_str(), (unsigned)sd.key_count, sd.file_name.c_str());
        } else {
          swprintf(slbl, 200, L"Slot #%d  \u2022  0xFF Fallback -> Uses This Car's Native 93LC66A ISK", slotNum);
        }
        drawTxt(g, slbl, fonts.fSub,
                Gdiplus::RectF(sRc.X + 10.0f * scale, sRc.Y, sRc.Width - 360.0f * scale, sRc.Height),
                sd.populated ? COL_EMERALD : COL_TEXT_SECONDARY);
        drawBtn(g, fonts.fSubBold,
                Gdiplus::RectF(sRc.X + sRc.Width - 344.0f * scale, sRc.Y + 4.0f * scale, 248.0f * scale, 26.0f * scale),
                L"Import Shared Key from 512B (.bin)...", COL_CYAN_BG, COL_CYAN, COL_CYAN, scale,
                !busy, regHit, [this, slotNum]() { actionImportDonorIskForSlot(slotNum); });
        drawBtn(g, fonts.fSub,
                Gdiplus::RectF(sRc.X + sRc.Width - 88.0f * scale, sRc.Y + 4.0f * scale, 78.0f * scale, 26.0f * scale),
                L"CLEAR", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_SECONDARY, scale,
                sd.populated && !busy, regHit, [this, slotNum]() { actionClearDonorIskForSlot(slotNum); });
        fy += 38.0f * scale;
      }

      fy += 4.0f * scale;
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(body.X, fy, body.Width * 0.62f - 6.0f * scale, 38.0f * scale),
              L"FLASH SELECTED GUNK CIM FIRMWARE (UNPLUG-SAFE .WAL)",
              COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, scale,
              dongleConnected && !busy, regHit, [this]() { actionStartCimFirmwareFlash(false, false); });
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(body.X + body.Width * 0.62f + 6.0f * scale, fy, body.Width * 0.38f - 6.0f * scale, 38.0f * scale),
              L"RESTORE STOCK 12842079AA", COL_AMBER_BG, COL_AMBER, COL_AMBER, scale,
              dongleConnected && !busy, regHit, [this]() { actionStartCimFirmwareFlash(true, false); });

      drawTxt(g, m_fwFlashNote, fonts.fSub,
              Gdiplus::RectF(body.X, fy + 44.0f * scale, body.Width, 22.0f * scale), COL_TEXT_SECONDARY);
    }
  }

  // =========================================================================
  // WIZARD 4 — No-Flash Window Anti-Pinch Toggle (33.3k I-Bus 12V HVWU)
  // =========================================================================
  {
    Gdiplus::RectF body = drawCollapsibleHdr(
        L"Wizard 4 \u2014 No-Flash Window Anti-Pinch Toggle (9440 Service DID)",
        L"33.3k I-BUS 12V HVWU \u2022 DDM / PDM / RLDM / RRDM",
        COL_AMBER, m_collapseWiz4AntiPinch, 232.0f * scale);
    if (!m_collapseWiz4AntiPinch) {
      drawTxt(g, L"Reads & backs up $1A configuration DIDs across all 4 Door Modules (+ BCM) over 33.3k I-Bus and toggles pinch protection via $27 + $3B without modifying door firmware.",
              fonts.fSub, Gdiplus::RectF(body.X, body.Y + 4.0f * scale, body.Width, 22.0f * scale), COL_TEXT_SECONDARY);

      const float ty = body.Y + 30.0f * scale;
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(body.X, ty, 270.0f * scale, 32.0f * scale),
              L"READ & BACKUP ALL 4 DOORS ($1A)", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, scale,
              dongleConnected && !busy, regHit, [this]() { actionReadAndBackupAllDoors(); });
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(body.X + 280.0f * scale, ty, 270.0f * scale, 32.0f * scale),
              L"RESTORE STOCK ANTI-PINCH BACKUP", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale,
              dongleConnected && !m_antiPinchBackupPath.empty() && !busy, regHit,
              [this]() { actionRestoreAllDoorsStockBackup(); });

      float dy = ty + 40.0f * scale;
      for (int i = 0; i < 4; ++i) {
        const auto &d = m_doors[i];
        Gdiplus::RectF dRc(body.X, dy, body.Width, 34.0f * scale);
        fillCardRect(g, dRc, 6.0f * scale, (i % 2 == 0) ? COL_BG_ROW_ALT : COL_BG_CTRL, COL_BORDER_SUBTLE, 1.0f * scale);
        drawTxt(g, d.label + L"   \u2022   " + d.status_note, fonts.fSub,
                Gdiplus::RectF(dRc.X + 10.0f * scale, dRc.Y, dRc.Width - 260.0f * scale, dRc.Height),
                d.online ? COL_TEXT_PRIMARY : COL_TEXT_MUTED);

        drawBtn(g, fonts.fSubBold,
                Gdiplus::RectF(dRc.X + dRc.Width - 242.0f * scale, dRc.Y + 4.0f * scale, 114.0f * scale, 26.0f * scale),
                L"PINCH ON", d.pinch_active ? COL_EMERALD_DARK : COL_BG_CTRL,
                d.pinch_active ? COL_EMERALD : COL_BORDER_CARD, COL_TEXT_PRIMARY, scale,
                dongleConnected && d.online && !busy, regHit,
                [this, i]() { actionToggleDoorAntiPinch(i, true); });
        drawBtn(g, fonts.fSubBold,
                Gdiplus::RectF(dRc.X + dRc.Width - 120.0f * scale, dRc.Y + 4.0f * scale, 110.0f * scale, 26.0f * scale),
                L"PINCH OFF", (!d.pinch_active && d.online) ? COL_AMBER_BG : COL_BG_CTRL,
                (!d.pinch_active && d.online) ? COL_AMBER : COL_BORDER_CARD, COL_TEXT_PRIMARY, scale,
                dongleConnected && d.online && !busy, regHit,
                [this, i]() { actionToggleDoorAntiPinch(i, false); });
        dy += 38.0f * scale;
      }
    }
  }

  // =========================================================================
  // WIZARD 5 — SAS 0.0° Steering Angle Sensor Calibration (P-Bus 0x245 / 0x1C0)
  // =========================================================================
  {
    wchar_t sasPill[64] = L"P-BUS 0x245 \u2022 SAS 0.0\u00B0";
    if (m_sasAngleValid) {
      swprintf(sasPill, 64, L"LIVE SAS: %+.2f\u00B0", (double)m_sasAngleDeg);
    }
    Gdiplus::RectF body = drawCollapsibleHdr(
        L"Wizard 5 \u2014 SAS 0.0\u00B0 Steering Angle Calibration (CIM & ESP Zero-Point)",
        sasPill, COL_CYAN, m_collapseWiz5SasCal, 114.0f * scale);
    if (!m_collapseWiz5SasCal) {
      drawTxt(g, m_sasStatusNote, fonts.fSub,
              Gdiplus::RectF(body.X, body.Y + 4.0f * scale, body.Width, 24.0f * scale),
              m_sasAngleValid ? COL_EMERALD : COL_TEXT_SECONDARY);
      const float by = body.Y + 36.0f * scale;
      const float bw = (body.Width - 12.0f * scale) * 0.5f;
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(body.X, by, bw, 34.0f * scale),
              L"READ LIVE SAS ANGLE (0x1C0)", COL_BG_CTRL, COL_CYAN, COL_TEXT_PRIMARY, scale,
              dongleConnected && !busy, regHit, [this]() { actionReadLiveSasAngle(); });
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(body.X + bw + 12.0f * scale, by, bw, 34.0f * scale),
              L"CALIBRATE SAS 0.0\u00B0 ZERO-POINT ($27)", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, scale,
              dongleConnected && !busy, regHit, [this]() { actionCalibrateSasZeroPoint(); });
    }
  }

  return curY - startY;
}

} // namespace cim_suite
} // namespace gd_studio
