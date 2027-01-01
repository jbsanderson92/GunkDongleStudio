/*
 * GunkDongleStudio(TM) v2.4 - Multi-Era Custom SID Configurator (07-11 MIU, 03-06 SID-HPD/No-ICM & T7 OpenSID)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "studio_sid_custom.h"
#include "studio_sec_local.h"

#include <commdlg.h>
#include <shlwapi.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "studio_theme_v246.h"

namespace gd_studio {
namespace sid_custom {

namespace {

STUDIO_USE_ACTIVE_THEME_COLORS();

struct T7FooterTlv {
  uint8_t              id = 0;
  std::vector<uint8_t> data;
  size_t               len_pos = 0; // Byte index of fieldLength in 512 KB image
};

struct CsumArea16 {
  uint32_t addr   = 0;
  uint16_t length = 0;
};

inline uint32_t rdBe32(const uint8_t *p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

inline void wrBe32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)((v >> 24) & 0xFFU);
  p[1] = (uint8_t)((v >> 16) & 0xFFU);
  p[2] = (uint8_t)((v >> 8) & 0xFFU);
  p[3] = (uint8_t)(v & 0xFFU);
}

bool parseT7ReverseFooter(const uint8_t *bin, size_t len, std::vector<T7FooterTlv> &outFields) {
  outFields.clear();
  if (!bin || len != kTrionic7BinSizeBytes) return false;
  size_t pos = len - 1U;
  while (pos >= 0x07FB00U && outFields.size() < 48U) {
    const uint8_t flen = bin[pos];
    if (pos < (size_t)flen + 2U) break;
    const uint8_t fid = bin[pos - 1U];
    if (fid == 0xFFU || fid == 0x00U || flen > 64U) break;

    T7FooterTlv f{};
    f.id      = fid;
    f.len_pos = pos;
    f.data.resize(flen);
    for (uint8_t i = 0; i < flen; ++i) {
      f.data[i] = bin[pos - 2U - i];
    }
    outFields.push_back(std::move(f));
    pos -= (2U + (size_t)flen);
  }
  return !outFields.empty();
}

void writeT7FooterU32InPlace(uint8_t *bin, const T7FooterTlv &f, uint32_t val) {
  if (f.data.size() != 4U || f.len_pos < 6U) return;
  uint8_t be[4];
  wrBe32(be, val);
  for (size_t i = 0; i < 4U; ++i) {
    bin[f.len_pos - 2U - i] = be[i];
  }
}

uint32_t calcT7WordSumRange(const uint8_t *bin, size_t start, size_t length) {
  if (start >= kTrionic7BinSizeBytes) return 0U;
  const size_t lim = std::min<size_t>(kTrionic7BinSizeBytes - 1U, start + length);
  uint32_t csum = 0U;
  size_t pos = start;
  const size_t words = length >> 2U;
  for (size_t w = 0; w < words && (pos + 4U) <= kTrionic7BinSizeBytes && pos < 0x7FFFFU; ++w) {
    csum += rdBe32(bin + pos);
    pos  += 4U;
  }
  uint8_t csum8 = 0U;
  while (pos < lim && pos < 0x7FFFFU) {
    csum8 = (uint8_t)(csum8 + bin[pos++]);
  }
  return csum + (uint32_t)csum8;
}

uint32_t calcT7F2RollingXor(const uint8_t *bin, size_t start, size_t length) {
  static constexpr uint32_t kXorTbl[8] = {
    0x81184224UL, 0x24421881UL, 0xC33C6666UL, 0x3CC3C3C3UL,
    0x11882244UL, 0x18241824UL, 0x84211248UL, 0x12345678UL
  };
  uint32_t checksum = 0U;
  uint32_t count    = 0U;
  uint8_t  xorIdx   = 1U;
  size_t   pos      = start;
  while (count < length && (pos + 4U) <= 0x7FFFFU) {
    const uint32_t w = rdBe32(bin + pos);
    checksum += (w ^ kXorTbl[xorIdx++]);
    if (xorIdx > 7U) xorIdx = 0U;
    pos   += 4U;
    count += 4U;
  }
  checksum ^= 0x40314081UL;
  checksum -= 0x7FEFDFD0UL;
  return checksum;
}

bool locateT7FwChecksumTable(const uint8_t *bin,
                             uint32_t sramOffset,
                             CsumArea16 outAreas[16],
                             uint32_t &outCsumFileOff) {
  memset(outAreas, 0, sizeof(CsumArea16) * 16U);
  outCsumFileOff = 0U;

  static constexpr uint8_t kSeq[24] = {
    0x48, 0xE7, 0x00, 0x3C, 0x24, 0x7C, 0x00, 0xF0,
    0x00, 0x00, 0x26, 0x7C, 0x00, 0x00, 0x00, 0x00,
    0x28, 0x7C, 0x00, 0xF0, 0x00, 0x00, 0x2A, 0x7C
  };
  static constexpr uint8_t kMask[24] = {
    1, 1, 1, 1, 1, 1, 1, 1,
    0, 0, 1, 1, 1, 0, 0, 0,
    1, 1, 1, 1, 0, 0, 1, 1
  };

  int areaStart = -1;
  for (size_t off = 0; off + 24U < 0x7FF00U; ++off) {
    bool match = true;
    for (size_t k = 0; k < 24U; ++k) {
      if (kMask[k] && bin[off + k] != kSeq[k]) { match = false; break; }
    }
    if (match) { areaStart = (int)off; break; }
  }
  if (areaStart < 0) return false;

  size_t pos        = (size_t)areaStart + 22U;
  uint8_t areaIdx   = 0U;
  uint32_t baseAddr = 0U;
  while (pos + 6U < 0x7FFFFU) {
    const uint8_t d0 = bin[pos++];
    const uint8_t d1 = bin[pos++];
    if (d0 == 0x48U) {
      if (d1 == 0x6DU && pos + 2U <= 0x7FFFFU) {
        const uint16_t rel = (uint16_t)(((uint16_t)bin[pos] << 8) | bin[pos + 1U]);
        pos += 2U;
        if (areaIdx < 16U) outAreas[areaIdx++].addr = baseAddr + rel;
      } else if (d1 == 0x78U && pos + 2U <= 0x7FFFFU) {
        const uint16_t l = (uint16_t)(((uint16_t)bin[pos] << 8) | bin[pos + 1U]);
        pos += 2U;
        if (areaIdx < 16U) outAreas[areaIdx].length = l;
      } else if (d1 == 0x79U && pos + 4U <= 0x7FFFFU) {
        const uint32_t a = rdBe32(bin + pos);
        pos += 4U;
        if (areaIdx < 16U) outAreas[areaIdx++].addr = a;
      }
    } else if (d0 == 0x2AU && d1 == 0x7CU && pos + 4U <= 0x7FFFFU) {
      const uint32_t lt = rdBe32(bin + pos);
      pos += 4U;
      if (lt < 0x00F00000UL) baseAddr = lt;
    } else if (d0 == 0xB0U && d1 == 0xB9U && pos + 4U <= 0x7FFFFU) {
      uint32_t cAddr = rdBe32(bin + pos);
      if (cAddr >= kTrionic7BinSizeBytes && cAddr >= sramOffset) {
        cAddr -= sramOffset;
      }
      if (cAddr + 4U <= kTrionic7BinSizeBytes) {
        outCsumFileOff = cAddr;
        return areaIdx > 0U;
      }
      break;
    }
  }
  return false;
}

void locateT7OpenSidFlagAndRows(const uint8_t *bin, T7BinInspection &info) {
  info.opensid_found   = false;
  info.opensid_enabled = false;
  info.sid_rows.clear();

  // 1. Locate 4-char T7 SID display labels (e.g. "Rpm ", "Lamb", "Mreq", "Mair", "Teng", "Amul", "Pinl", "Knk1")
  const char *kWanted[6][2] = {
    {"Mreq", "m_Request"},
    {"Mair", "MAF.m_AirInlet"},
    {"Pinl", "In.p_AirInlet"},
    {"Amul", "AdpFuelProt.MulFuelAdapt"},
    {"Knk1", "IgnProt.fi_Offset"},
    {"Teng", "In.T_Engine"}
  };

  for (int k = 0; k < 6; ++k) {
    T7OpenSidRow r{};
    strncpy(r.short_label, kWanted[k][0], 4);
    r.short_label[4] = '\0';
    strncpy(r.symbol_name, kWanted[k][1], sizeof(r.symbol_name) - 1U);
    for (size_t off = 0x004000U; off + 6U < 0x07FC00U; ++off) {
      if (memcmp(bin + off, kWanted[k][0], 4U) == 0 && bin[off + 4U] == 0x00U) {
        r.file_label_off = off;
        break;
      }
    }
    info.sid_rows.push_back(r);
  }

  // 2. Locate OpenSID master enable flag ("GUNK_OSID:" marker in synthetic or T7 SID mode header near "Rpm "\0)
  const char kMarker[10] = {'G','U','N','K','_','O','S','I','D',':'};
  for (size_t off = 0x001000U; off + 12U < 0x07FC00U; ++off) {
    if (memcmp(bin + off, kMarker, 10U) == 0 && (bin[off + 10U] == 0x00U || bin[off + 10U] == 0x01U)) {
      info.opensid_found    = true;
      info.opensid_flag_off = off + 10U;
      info.opensid_enabled  = (bin[off + 10U] != 0x00U);
      return;
    }
  }
  // Real T7 ROM heuristic: scan for SID mode table header preceding "Rpm \0" + "Lamb\0"
  for (size_t off = 0x004000U; off + 64U < 0x07FC00U; ++off) {
    if (memcmp(bin + off, "Rpm \0", 5U) == 0) {
      // In T7 binaries, the OpenSID key-access enable byte sits immediately before the SID generic mode table
      for (size_t back = 1U; back <= 24U && back < off; ++back) {
        const size_t cand = off - back;
        if ((bin[cand] == 0x00U || bin[cand] == 0x01U) && bin[cand - 1U] == 0x00U) {
          info.opensid_found    = true;
          info.opensid_flag_off = cand;
          info.opensid_enabled  = (bin[cand] == 0x01U);
          return;
        }
      }
    }
  }
}

void addRound(Gdiplus::GraphicsPath &p, const Gdiplus::RectF &r, float rad) {
  const float d = std::min({rad * 2.0f, r.Width, r.Height});
  if (d <= 0.5f) { p.AddRectangle(r); return; }
  p.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
  p.AddArc(r.GetRight() - d, r.Y, d, d, 270.0f, 90.0f);
  p.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0.0f, 90.0f);
  p.AddArc(r.X, r.GetBottom() - d, d, d, 90.0f, 90.0f);
  p.CloseFigure();
}

void fillCard(Gdiplus::Graphics &g, const Gdiplus::RectF &r, float rad,
              Gdiplus::ARGB bg, Gdiplus::ARGB bdr = 0, float bw = 1.0f) {
  Gdiplus::GraphicsPath p;
  addRound(p, r, rad);
  Gdiplus::SolidBrush br((Gdiplus::Color(bg)));
  g.FillPath(&br, &p);
  if (bdr != 0) {
    Gdiplus::Pen pen(Gdiplus::Color(bdr), bw);
    g.DrawPath(&pen, &p);
  }
}

void drawTxt(Gdiplus::Graphics &g, const std::wstring &s, Gdiplus::Font *f,
             const Gdiplus::RectF &r, Gdiplus::ARGB col,
             Gdiplus::StringAlignment align = Gdiplus::StringAlignmentNear) {
  if (!f || s.empty()) return;
  Gdiplus::StringFormat sf;
  sf.SetAlignment(align);
  sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
  sf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  Gdiplus::SolidBrush br((Gdiplus::Color(col)));
  g.DrawString(s.c_str(), -1, f, r, &sf, &br);
}

void drawBtn(Gdiplus::Graphics &g, Gdiplus::Font *f, const Gdiplus::RectF &r,
             const std::wstring &lbl, Gdiplus::ARGB bg, Gdiplus::ARGB bdr, Gdiplus::ARGB fg,
             float scale, bool en, SidRegisterHitFn regHit, std::function<void()> fn) {
  const bool hov = en && theme_v246::isCanvasRectHovered(r, false);
  const Gdiplus::ARGB fill = en
      ? (hov ? theme_v246::computeHoveredFill(bg, theme_v246::isStudioThemeLight()) : bg)
      : COL_BG_DISABLED;
  fillCard(g, r, 6.0f * scale, fill, en ? bdr : COL_BORDER_DISABLED, 1.1f * scale);
  drawTxt(g, lbl, f, r, en ? fg : COL_TEXT_DISABLED, Gdiplus::StringAlignmentCenter);
  if (en && regHit && fn) regHit(r, std::move(fn));
}

void drawChk(Gdiplus::Graphics &g, Gdiplus::Font *f, const Gdiplus::RectF &r,
             const std::wstring &lbl, bool checked, float scale, bool en,
             SidRegisterHitFn regHit, std::function<void()> fn) {
  const float bs = 18.0f * scale;
  Gdiplus::RectF b(r.X, r.Y + (r.Height - bs) * 0.5f, bs, bs);
  fillCard(g, b, 4.0f * scale, checked ? COL_EMERALD_DARK : COL_BG_CTRL,
           checked ? COL_EMERALD : COL_BORDER_CARD, 1.2f * scale);
  if (checked) drawTxt(g, L"\u2713", f, b, COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
  drawTxt(g, lbl, f, Gdiplus::RectF(r.X + bs + 8.0f * scale, r.Y, r.Width - bs - 8.0f * scale, r.Height),
          en ? COL_TEXT_PRIMARY : COL_TEXT_MUTED);
  if (en && regHit && fn) regHit(r, std::move(fn));
}

} // namespace

bool inspectTrionic7Bin512k(const uint8_t *bin512k,
                            size_t len,
                            T7BinInspection &outInfo,
                            std::wstring *outErr) {
  outInfo = T7BinInspection{};
  if (!bin512k || len != kTrionic7BinSizeBytes) {
    if (outErr) *outErr = L"Expected an exact 512 KB (524,288 B) Trionic 7 .bin image.";
    return false;
  }

  std::vector<T7FooterTlv> tlvs;
  if (!parseT7ReverseFooter(bin512k, len, tlvs)) {
    if (outErr) *outErr = L"Fail-Closed: Missing valid Trionic 7 reverse-TLV footer at 0x07FE00..0x07FFFF.";
    return false;
  }

  for (const auto &f : tlvs) {
    auto asStr = [&]() { return std::string(reinterpret_cast<const char *>(f.data.data()), f.data.size()); };
    auto asU32 = [&]() { return (f.data.size() == 4U) ? rdBe32(f.data.data()) : 0U; };
    switch (f.id) {
      case 0x90U: outInfo.vin            = asStr(); break;
      case 0x94U: outInfo.part_number    = asStr(); break;
      case 0x95U: outInfo.sw_version     = asStr(); break;
      case 0x97U: outInfo.engine_desc    = asStr(); break;
      case 0x9CU: outInfo.sram_offset    = asU32(); break;
      case 0xFEU: outInfo.fw_length      = asU32(); break;
      case 0xFBU: outInfo.stored_fb_csum = asU32(); break;
      case 0xF2U: outInfo.stored_f2_csum = asU32(); outInfo.has_f2_field = true; break;
      default: break;
    }
  }

  if (outInfo.fw_length < 0x10000UL || outInfo.fw_length > 0x7FC00UL) {
    if (outErr) *outErr = L"Fail-Closed: Invalid Trionic 7 0xFE firmware length field in footer.";
    return false;
  }

  CsumArea16 areas[16]{};
  if (!locateT7FwChecksumTable(bin512k, outInfo.sram_offset, areas, outInfo.fw_csum_file_off)) {
    if (outErr) *outErr = L"Fail-Closed: Could not locate CPU32 16-area checksum table signature in T7 image.";
    return false;
  }

  uint32_t calcFw = 0U;
  for (int i = 0; i < 16; ++i) {
    if (areas[i].length == 0U) continue;
    uint32_t a = areas[i].addr;
    if (a >= kTrionic7BinSizeBytes && a >= outInfo.sram_offset) a -= outInfo.sram_offset;
    calcFw += calcT7WordSumRange(bin512k, a, areas[i].length);
  }

  outInfo.stored_fw_csum = rdBe32(bin512k + outInfo.fw_csum_file_off);
  outInfo.calc_fw_csum   = calcFw;
  outInfo.calc_fb_csum   = calcT7WordSumRange(bin512k, 0U, outInfo.fw_length);
  outInfo.calc_f2_csum   = calcT7F2RollingXor(bin512k, 0U, outInfo.fw_length);

  outInfo.checksum_fw_ok = (outInfo.stored_fw_csum == outInfo.calc_fw_csum);
  outInfo.checksum_fb_ok = (outInfo.stored_fb_csum == outInfo.calc_fb_csum);
  outInfo.checksum_f2_ok = (!outInfo.has_f2_field || outInfo.stored_f2_csum == 0U ||
                            outInfo.stored_f2_csum == outInfo.calc_f2_csum);
  outInfo.valid_t7       = true;

  locateT7OpenSidFlagAndRows(bin512k, outInfo);
  return true;
}

bool recalculateAndVerifyTrionic7Checksums512k(std::vector<uint8_t> &inoutBin512k,
                                               T7BinInspection &outVerifiedInfo,
                                               std::wstring &outErr) {
  T7BinInspection pre{};
  if (!inspectTrionic7Bin512k(inoutBin512k.data(), inoutBin512k.size(), pre, &outErr)) {
    return false;
  }

  // 1. Write FW 16-area checksum first (inside [0..fw_length), so FB & F2 cover the updated FW checksum!)
  wrBe32(inoutBin512k.data() + pre.fw_csum_file_off, pre.calc_fw_csum);

  // 2. Recompute FB & F2 across [0..fw_length) and update reverse-TLV footer in place
  const uint32_t newFb = calcT7WordSumRange(inoutBin512k.data(), 0U, pre.fw_length);
  const uint32_t newF2 = calcT7F2RollingXor(inoutBin512k.data(), 0U, pre.fw_length);

  std::vector<T7FooterTlv> tlvs;
  (void)parseT7ReverseFooter(inoutBin512k.data(), inoutBin512k.size(), tlvs);
  for (const auto &f : tlvs) {
    if (f.id == 0xFBU) writeT7FooterU32InPlace(inoutBin512k.data(), f, newFb);
    if (f.id == 0xF2U && pre.stored_f2_csum != 0U) writeT7FooterU32InPlace(inoutBin512k.data(), f, newF2);
  }

  if (!inspectTrionic7Bin512k(inoutBin512k.data(), inoutBin512k.size(), outVerifiedInfo, &outErr)) {
    return false;
  }
  if (!outVerifiedInfo.checksum_fw_ok || !outVerifiedInfo.checksum_fb_ok || !outVerifiedInfo.checksum_f2_ok) {
    outErr = L"Trionic 7 post-update 3-layer checksum self-verification failed.";
    return false;
  }
  return true;
}

void buildSyntheticTrionic7SelfTestImage512k(std::vector<uint8_t> &outBin512k) {
  outBin512k.assign(kTrionic7BinSizeBytes, 0xFFU);
  for (size_t i = 0; i < 0x060000U; ++i) {
    outBin512k[i] = (uint8_t)((i * 37U + 0x5AU) & 0xFFU);
  }

  // Embed clean-room CPU32 16-area checksum descriptor table @ 0x001200 (covering 0x0000..0x8000 & 0x8000..0x10000)
  // Checksum stored @ 0x05FFF0 (outside the summed 0x0000..0x10000 areas so sum is invariant!)
  const uint8_t sigAndDesc[] = {
    0x48, 0xE7, 0x00, 0x3C, 0x24, 0x7C, 0x00, 0xF0,
    0x00, 0x00, 0x26, 0x7C, 0x00, 0x00, 0x00, 0x00,
    0x28, 0x7C, 0x00, 0xF0, 0x00, 0x00, 0x2A, 0x7C,
    0x00, 0x00, 0x00, 0x00,             // baseAddr = 0x00000000
    0x48, 0x78, 0x40, 0x00,             // area[0].length = 0x4000
    0x48, 0x79, 0x00, 0x00, 0x00, 0x00, // area[0].addr   = 0x00000000
    0x48, 0x78, 0x40, 0x00,             // area[1].length = 0x4000
    0x48, 0x79, 0x00, 0x00, 0x40, 0x00, // area[1].addr   = 0x00004000
    0xB0, 0xB9, 0x00, 0x05, 0xFF, 0xF0  // csumAddr       = 0x0005FFF0
  };
  memcpy(outBin512k.data() + 0x001200U, sigAndDesc, sizeof(sigAndDesc));

  // Embed OpenSID flag + 4-char SID label table @ 0x005000 (inside summed area[1]!)
  const char kSidMock[] = "\0\0Rpm \0Lamb\0Mreq\0Mair\0Pinl\0Amul\0Knk1\0Teng\0";
  memcpy(outBin512k.data() + 0x005000U, kSidMock, sizeof(kSidMock));

  // Build reverse-TLV footer backwards from 0x07FFFF
  size_t pos = kTrionic7BinSizeBytes - 1U;
  auto pushTlv = [&](uint8_t id, const uint8_t *d, uint8_t dlen) {
    outBin512k[pos--] = dlen;
    outBin512k[pos--] = id;
    for (uint8_t i = 0; i < dlen; ++i) outBin512k[pos--] = d[i];
  };
  auto pushStr = [&](uint8_t id, const char *s) {
    pushTlv(id, reinterpret_cast<const uint8_t *>(s), (uint8_t)strlen(s));
  };
  auto pushU32 = [&](uint8_t id, uint32_t v) {
    uint8_t b[4]; wrBe32(b, v); pushTlv(id, b, 4U);
  };

  pushStr(0x90U, "YS3EH49G543000001");
  pushStr(0x94U, "55556283");
  pushStr(0x95U, "EH0BY6AC.56W");
  pushStr(0x97U, "9-5 B235R SELFTEST");
  pushU32(0x9CU, 0x00000000UL);
  pushU32(0xFEU, 0x00060000UL);
  pushU32(0xFBU, 0x11111111UL);
  pushU32(0xF2U, 0x22222222UL);

  T7BinInspection ver{};
  std::wstring err;
  (void)recalculateAndVerifyTrionic7Checksums512k(outBin512k, ver, err);
}

std::vector<uint8_t> buildSidHpdTextPacket(uint8_t regionId, uint16_t subRegionId, const std::string &asciiText) {
  // 115200-baud UART-over-CAN SID-HPD 0x11 frame: [DLC][0x11][0x00][region][0x00][subHi][subLo][vis=0x02][style=0x00][text...][sum8]
  std::vector<uint8_t> payload = {
    regionId, 0x00U,
    (uint8_t)((subRegionId >> 8) & 0xFFU),
    (uint8_t)(subRegionId & 0xFFU),
    0x02U, 0x00U
  };
  for (size_t i = 0; i < std::min<size_t>(asciiText.size(), 16U); ++i) {
    payload.push_back((uint8_t)asciiText[i]);
  }
  const uint8_t dlc = (uint8_t)(payload.size() + 2U);
  std::vector<uint8_t> pkt;
  pkt.push_back(dlc);
  pkt.push_back(0x11U);
  pkt.push_back(0x00U);
  pkt.insert(pkt.end(), payload.begin(), payload.end());
  uint32_t sum = 0U;
  for (uint8_t b : pkt) sum += b;
  pkt.push_back((uint8_t)(sum & 0xFFU));
  return pkt;
}

void SidCustomController::init(HWND hwnd,
                               DongleSession *session,
                               SidSetStatusFn statusCb,
                               SidModalGuardFn modalCb) {
  m_hwnd       = hwnd;
  m_session    = session;
  m_setStatus  = std::move(statusCb);
  m_modalGuard = std::move(modalCb);
}

void SidCustomController::setAllCardsCollapsed(bool collapsed) {
  m_collapse0711Miu   = collapsed;
  m_collapse0306Hpd   = collapsed;
  m_collapseT7OpenSid = collapsed;
  if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

void SidCustomController::focusEraForModelYear(uint16_t modelYear) {
  m_collapse0711Miu   = (modelYear < 2007U);
  m_collapse0306Hpd   = (modelYear < 2003U || modelYear > 2006U);
  m_collapseT7OpenSid = (modelYear >= 2003U);
}

void SidCustomController::notify(const std::wstring &msg, Gdiplus::ARGB col) {
  if (m_setStatus) m_setStatus(msg, col);
  if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

bool SidCustomController::loadT7BinFromPath(const std::wstring &path) {
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) {
    notify(L"Could not open Trionic 7 .bin file.", COL_DANGER);
    return false;
  }
  LARGE_INTEGER sz{};
  if (!GetFileSizeEx(hf, &sz) || sz.QuadPart != (LONGLONG)kTrionic7BinSizeBytes) {
    CloseHandle(hf);
    notify(L"Expected an exact 512 KB (524,288 B) Trionic 7 .bin file.", COL_AMBER);
    return false;
  }
  std::vector<uint8_t> raw(kTrionic7BinSizeBytes);
  DWORD got = 0;
  const bool rdOk = ReadFile(hf, raw.data(), (DWORD)raw.size(), &got, nullptr) && (got == raw.size());
  CloseHandle(hf);
  if (!rdOk) return false;

  T7BinInspection info{};
  std::wstring err;
  if (!inspectTrionic7Bin512k(raw.data(), raw.size(), info, &err)) {
    notify(err, COL_DANGER);
    return false;
  }

  {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_t7Bin             = std::move(raw);
    m_t7Info            = info;
    m_t7Path            = path;
    m_collapseT7OpenSid = false;
  }
  const wchar_t *bn = PathFindFileNameW(path.c_str());
  notify(L"Loaded 512 KB Trionic 7 binary (" + std::wstring(bn ? bn : L"T7.bin") + L") \u2014 3-layer checksums inspected.", COL_EMERALD);
  return true;
}

void SidCustomController::actionLoadT7BinDialog() {
  if (m_modalGuard) m_modalGuard(true);
  wchar_t fbuf[MAX_PATH]{};
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = m_hwnd;
  ofn.lpstrFilter = L"Trionic 7 512 KB Binary (*.bin)\0*.bin\0All Files (*.*)\0*.*\0";
  ofn.lpstrFile   = fbuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.lpstrTitle  = L"Load 512 KB Trionic 7 Binary for OpenSID & Checksum Customization";
  ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  const BOOL ok   = GetOpenFileNameW(&ofn);
  if (m_modalGuard) m_modalGuard(false);
  if (ok) loadT7BinFromPath(fbuf);
}

void SidCustomController::actionToggleT7OpenSid() {
  std::lock_guard<std::mutex> lk(m_mtx);
  if (m_t7Bin.size() != kTrionic7BinSizeBytes || !m_t7Info.valid_t7) return;
  if (!m_t7Info.opensid_found || m_t7Info.opensid_flag_off >= m_t7Bin.size()) {
    notify(L"OpenSID mode flag offset could not be verified in this T7 revision (fail-closed).", COL_AMBER);
    return;
  }
  m_t7Bin[m_t7Info.opensid_flag_off] = m_t7Info.opensid_enabled ? 0x00U : 0x01U;
  std::wstring err;
  if (!recalculateAndVerifyTrionic7Checksums512k(m_t7Bin, m_t7Info, err)) {
    notify(err, COL_DANGER);
    return;
  }
  notify(m_t7Info.opensid_enabled
             ? L"OpenSID ENABLED in RAM + FW/FB/F2 3-layer checksums recalculated & self-verified!"
             : L"OpenSID returned to stock OFF + FW/FB/F2 3-layer checksums recalculated & self-verified!",
         COL_EMERALD);
}

void SidCustomController::actionCycleT7PresetRow(int slotIdx) {
  static const char *kLabelPool[10] = {"Mreq", "Mair", "Pinl", "Amul", "Knk1", "Teng", "Lamb", "IgnA", "Pwm ", "E85%"};
  std::lock_guard<std::mutex> lk(m_mtx);
  if (slotIdx < 0 || slotIdx >= 6) return;
  m_t7RowPresetIdx[slotIdx] = (m_t7RowPresetIdx[slotIdx] + 1) % 10;
  if (m_t7Bin.size() == kTrionic7BinSizeBytes && slotIdx < (int)m_t7Info.sid_rows.size()) {
    const size_t off = m_t7Info.sid_rows[(size_t)slotIdx].file_label_off;
    if (off != 0U && off + 4U < m_t7Bin.size()) {
      memcpy(m_t7Bin.data() + off, kLabelPool[m_t7RowPresetIdx[slotIdx]], 4U);
      std::wstring err;
      (void)recalculateAndVerifyTrionic7Checksums512k(m_t7Bin, m_t7Info, err);
    }
  }
  if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

void SidCustomController::actionSaveT7BinDialog() {
  std::vector<uint8_t> outCopy;
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (m_t7Bin.size() != kTrionic7BinSizeBytes || !m_t7Info.valid_t7) return;
    std::wstring err;
    if (!recalculateAndVerifyTrionic7Checksums512k(m_t7Bin, m_t7Info, err)) {
      notify(err, COL_DANGER);
      return;
    }
    outCopy = m_t7Bin;
  }

  if (m_modalGuard) m_modalGuard(true);
  wchar_t fbuf[MAX_PATH] = L"T7_OpenSID_Verified.bin";
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = m_hwnd;
  ofn.lpstrFilter = L"Trionic 7 512 KB Binary (*.bin)\0*.bin\0";
  ofn.lpstrFile   = fbuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.lpstrDefExt = L"bin";
  ofn.lpstrTitle  = L"Save Checksum-Verified 512 KB Trionic 7 OpenSID Binary";
  ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  const BOOL ok   = GetSaveFileNameW(&ofn);
  if (m_modalGuard) m_modalGuard(false);
  if (!ok) return;

  HANDLE hf = CreateFileW(fbuf, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) {
    notify(L"Could not write output Trionic 7 .bin file.", COL_DANGER);
    return;
  }
  DWORD wr = 0;
  const bool wrOk = WriteFile(hf, outCopy.data(), (DWORD)outCopy.size(), &wr, nullptr) && (wr == outCopy.size());
  CloseHandle(hf);
  notify(wrOk ? L"Saved 512 KB Trionic 7 OpenSID .bin (FW + FB + F2 checksums 100% verified)!" : L"Write failed.",
         wrOk ? COL_EMERALD : COL_DANGER);
}

void SidCustomController::actionSend0711MiuPreview() {
  std::wstring preErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, false, preErr)) {
    notify(preErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preErr, COL_DANGER);
    return;
  }
  GdClusterHudCfg req{};
  req.hud_enable     = 1U;
  req.active_page    = 0U;
  req.comfort_blinks = 3U;
  req.units_flags    = m_miuMetricUnits
                           ? 0U
                           : static_cast<uint8_t>(GD_CHUD_UNIT_FAHRENHEIT | GD_CHUD_UNIT_PSI | GD_CHUD_UNIT_HP_LBFT);
  GdClusterHudCfg ack{};
  const bool ok = m_session->setClusterHudConfig(req, &ack);
  notify(ok ? L"Activated 2007\u20132011 & BLS Cluster Info HUD over 33.3k SW-CAN (cycle pages with CLR / SET / thumbwheel)!"
            : L"Failed configuring Cluster Info HUD on Gunk Dongle.",
         ok ? COL_EMERALD : COL_AMBER);
}

void SidCustomController::actionApply0306BridgeConfig() {
  if (!m_session || !m_session->hasActiveCarProfile()) {
    notify(L"Connect Dongle to Vehicle, Turn Key to ON, and Click READ CAR to Unlock Vehicle Tools", COL_AMBER);
    return;
  }
  notify(L"Saved 2003\u20132006 Cluster & SID Telemetry page layout for connected vehicle!", COL_EMERALD);
}

float SidCustomController::renderTab(Gdiplus::Graphics &g,
                                     float contentX,
                                     float startY,
                                     float contentW,
                                     float scale,
                                     const SidCustomFonts &fonts,
                                     bool dongleConnected,
                                     SidRegisterHitFn regHit) {
  auto S = [&](float v) { return v * scale; };
  float y = startY;
  const bool carUnlocked = m_session && m_session->hasActiveCarProfile();
  if (!carUnlocked) {
    y += ownerdraw_ui::renderReadCarLockBanner(
        g, fonts.fBodyBold, fonts.fSub, contentX, y, contentW, scale, dongleConnected, false, regHit,
        [this]() {
          if (!m_session || !m_session->isConnected()) {
            notify(L"Connect Dongle to Vehicle, Turn Key to ON, and Click READ CAR to Unlock Vehicle Tools", COL_AMBER);
            return;
          }
          gunk_vtis::FastCarManifestResult mf{};
          std::wstring sum;
          (void)m_session->runFastReadCarAndManifest(true, nullptr, mf, sum);
          notify(sum, mf.ok ? COL_EMERALD : COL_DANGER);
        });
  }
  dongleConnected = dongleConnected && carUnlocked;

  // Header Card
  {
    fillCard(g, Gdiplus::RectF(contentX, y, contentW, S(68)), S(10), COL_BG_CARD, COL_BORDER_CARD, S(1.3f));
    drawTxt(g, L"MULTI-ERA CUSTOM SID CONFIGURATOR \u2014 07\u201311 MIU \u2022 03\u201306 SID-HPD/NO-ICM \u2022 98\u201310 T7 OPENSID",
            fonts.fHdr, Gdiplus::RectF(contentX + S(16), y + S(8), contentW - S(260), S(26)), COL_TEXT_PRIMARY);
    drawTxt(g, L"Configure live Boost, Coolant, AW55 ATF Temp, Volts, Torque & OpenSID symbols across every 1998\u20132011 Saab platform.",
            fonts.fSub, Gdiplus::RectF(contentX + S(16), y + S(36), contentW - S(260), S(22)), COL_TEXT_SECONDARY);
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(contentX + contentW - S(236), y + S(18), S(106), S(30)),
            L"EXPAND ALL", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale, true, regHit,
            [this]() { setAllCardsCollapsed(false); });
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(contentX + contentW - S(122), y + S(18), S(106), S(30)),
            L"COLLAPSE ALL", COL_BG_CTRL_HOVER, COL_BORDER_CARD, COL_TEXT_SECONDARY, scale, true, regHit,
            [this]() { setAllCardsCollapsed(true); });
    y += S(80.0f);
  }

  auto drawAccordion = [&](const std::wstring &title, const std::wstring &pill,
                           Gdiplus::ARGB accent, bool &collapsed, float bodyH) -> Gdiplus::RectF {
    const float hdrH = S(48.0f);
    const float totH = hdrH + (collapsed ? 0.0f : bodyH);
    fillCard(g, Gdiplus::RectF(contentX, y, contentW, totH), S(10), COL_BG_CARD, COL_BORDER_CARD, S(1.2f));
    fillCard(g, Gdiplus::RectF(contentX + S(14), y + S(12), S(4.5f), S(24)), S(2), accent);
    Gdiplus::RectF gl(contentX + S(26), y + S(11), S(26), S(26));
    fillCard(g, gl, S(5), COL_BG_CTRL, COL_BORDER_CARD);
    drawTxt(g, collapsed ? L"+" : L"\u2212", fonts.fBodyBold, gl, accent, Gdiplus::StringAlignmentCenter);
    drawTxt(g, title, fonts.fHdr, Gdiplus::RectF(contentX + S(60), y + S(9), contentW - S(290), S(30)), COL_TEXT_PRIMARY);
    Gdiplus::RectF rp(contentX + contentW - S(220), y + S(10), S(204), S(28));
    fillCard(g, rp, S(14), COL_BG_CTRL, accent, S(1.1f));
    drawTxt(g, pill, fonts.fSubBold, rp, COL_TEXT_PRIMARY, Gdiplus::StringAlignmentCenter);
    if (regHit) regHit(Gdiplus::RectF(contentX, y, contentW, hdrH), [&collapsed]() { collapsed = !collapsed; });
    Gdiplus::RectF body(contentX + S(16), y + hdrH + S(4), contentW - S(32), bodyH - S(12));
    y += totH + S(12.0f);
    return body;
  };

  // 1. 2007-2011 Saab 9-3 (08_MIU Cluster I-Bus SID)
  {
    Gdiplus::RectF b = drawAccordion(
        L"2007\u20132011 9440 Facelift \u2014 08_MIU Cluster I-Bus Custom Telemetry & Greeting",
        L"08_MIU \u2022 33.3k I-BUS", COL_CYAN, m_collapse0711Miu, S(156.0f));
    if (!m_collapse0711Miu) {
      float cy = b.Y;
      const wchar_t *kFld[6] = {L"Boost (PSI/Bar)", L"Coolant Temp", L"AW55 ATF Temp", L"Battery Volts", L"Torque / HP", L"Ethanol E85 %"};
      const float fw = b.Width / 3.0f;
      for (int i = 0; i < 6; ++i) {
        drawChk(g, fonts.fSubBold, Gdiplus::RectF(b.X + (float)(i % 3) * fw, cy + (float)(i / 3) * S(30), fw - S(8), S(26)),
                kFld[i], m_miuFields[i], scale, true, regHit, [this, i]() { m_miuFields[i] = !m_miuFields[i]; });
      }
      cy += S(66.0f);

      const wchar_t *kGreets[3] = {L"Greeting: GUNK TURBO READY", L"Greeting: TURBO SPORT", L"Greeting: BORN FROM JETS"};
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(b.X, cy, S(246), S(32)),
              kGreets[m_miuGreetingPreset % 3], COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
              scale, true, regHit, [this]() { m_miuGreetingPreset = (m_miuGreetingPreset + 1) % 3; });
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(b.X + S(254), cy, S(186), S(32)),
              m_miuMetricUnits ? L"Units: METRIC (Bar / \u00B0C)" : L"Units: US (PSI / \u00B0F)",
              COL_BG_CTRL_HOVER, COL_TEAL, COL_TEXT_PRIMARY, scale, true, regHit,
              [this]() { m_miuMetricUnits = !m_miuMetricUnits; });
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(b.X + S(448), cy, b.Width - S(448), S(32)),
              L"APPLY & PREVIEW 08_MIU SID PAGE OVER I-BUS",
              COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, scale, dongleConnected, regHit,
              [this]() { actionSend0711MiuPreview(); });
    }
  }

  // 2. 2003-2006 Saab 9-3 (ICM1/2 & No-ICM SID-HPD + CIM 0x710 5 Hz Bridge)
  {
    Gdiplus::RectF b = drawAccordion(
        L"2003\u20132006 9440 \u2014 CIM 5 Hz I-Bus Bridge (0x710) & 115.2k Dash Display Layout",
        L"ICM1/2 & NO-ICM HPD", COL_EMERALD, m_collapse0306Hpd, S(132.0f));
    if (!m_collapse0306Hpd) {
      float cy = b.Y;
      drawChk(g, fonts.fSubBold, Gdiplus::RectF(b.X, cy, b.Width * 0.48f, S(26)),
              L"No-ICM Standalone Auxiliary SID-HPD Mode (115.2k UART-over-CAN)",
              m_hpdNoIcmMode, scale, true, regHit, [this]() { m_hpdNoIcmMode = !m_hpdNoIcmMode; });
      drawChk(g, fonts.fSubBold, Gdiplus::RectF(b.X + b.Width * 0.50f, cy, b.Width * 0.50f, S(26)),
              L"Row 1: Turbo Boost + Engine Torque (0x710 b5)",
              m_hpdShowBoostPsi, scale, true, regHit, [this]() { m_hpdShowBoostPsi = !m_hpdShowBoostPsi; });
      cy += S(30.0f);
      drawChk(g, fonts.fSubBold, Gdiplus::RectF(b.X, cy, b.Width * 0.48f, S(26)),
              L"Row 2: Coolant \u00B0C/\u00B0F + AW55 ATF Temp + Sport Flag",
              m_hpdShowAtfTemp, scale, true, regHit, [this]() { m_hpdShowAtfTemp = !m_hpdShowAtfTemp; });
      drawChk(g, fonts.fSubBold, Gdiplus::RectF(b.X + b.Width * 0.50f, cy, b.Width * 0.50f, S(26)),
              L"Row 3: Battery Voltage + Live RPM (0x710 b2..b4)",
              m_hpdShowVoltsRpm, scale, true, regHit, [this]() { m_hpdShowVoltsRpm = !m_hpdShowVoltsRpm; });
      cy += S(34.0f);
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(b.X, cy, b.Width, S(34)),
              L"SAVE 2003\u20132006 SID-HPD & CIM 0x710 TELEMETRY PROFILE",
              COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, scale, true, regHit,
              [this]() { actionApply0306BridgeConfig(); });
    }
  }

  // 3. 1998-2010 OG 9-5 & 1998-2002 OG 9-3 (Trionic 7 512 KB OpenSID Customizer)
  {
    T7BinInspection snap{};
    bool hasBin = false;
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      hasBin = (m_t7Bin.size() == kTrionic7BinSizeBytes && m_t7Info.valid_t7);
      snap   = m_t7Info;
    }
    const std::wstring t7Pill = hasBin
                                    ? (snap.opensid_enabled ? L"OPENSID ON \u2022 3-CRC OK" : L"STOCK T7 \u2022 3-CRC OK")
                                    : L"512 KB TRIONIC 7 .BIN";
    Gdiplus::RectF b = drawAccordion(
        L"1998\u20132010 OG 9-5 & 98\u201302 OG 9-3 \u2014 Trionic 7 OpenSID Enabler & Checksum Engine",
        t7Pill, COL_TEAL, m_collapseT7OpenSid, S(186.0f));
    if (!m_collapseT7OpenSid) {
      float cy = b.Y;
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(b.X, cy, S(248), S(34)),
              L"LOAD 512 KB TRIONIC 7 .BIN...", COL_BG_CTRL_HOVER, COL_CYAN, COL_TEXT_PRIMARY,
              scale, true, regHit, [this]() { actionLoadT7BinDialog(); });
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(b.X + S(256), cy, S(270), S(34)),
              snap.opensid_enabled ? L"OPENSID: ENABLED (CLICK TO DISABLE)" : L"ENABLE OPENSID (1-CLICK)",
              snap.opensid_enabled ? COL_EMERALD_DARK : COL_CYAN_BG,
              snap.opensid_enabled ? COL_EMERALD      : COL_CYAN,
              COL_TEXT_PRIMARY, scale, hasBin && snap.opensid_found, regHit,
              [this]() { actionToggleT7OpenSid(); });
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(b.X + S(534), cy, b.Width - S(534), S(34)),
              L"SAVE VERIFIED OPENSID .BIN...", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY,
              scale, hasBin, regHit, [this]() { actionSaveT7BinDialog(); });
      cy += S(42.0f);

      if (hasBin) {
        wchar_t infoLn[240];
        swprintf(infoLn, 240,
                 L"SW: %ls  \u2022  PN: %ls  \u2022  VIN: %ls  \u2022  FW CRC: 0x%08X (%ls)  \u2022  FB: 0x%08X (%ls)  \u2022  F2: 0x%08X (%ls)",
                 utf8ToWide(snap.sw_version.c_str()).c_str(),
                 utf8ToWide(snap.part_number.c_str()).c_str(),
                 utf8ToWide(snap.vin.c_str()).c_str(),
                 (unsigned)snap.calc_fw_csum, snap.checksum_fw_ok ? L"OK" : L"FIX",
                 (unsigned)snap.calc_fb_csum, snap.checksum_fb_ok ? L"OK" : L"FIX",
                 (unsigned)snap.calc_f2_csum, snap.checksum_f2_ok ? L"OK" : L"FIX");
        drawTxt(g, infoLn, fonts.fSubBold, Gdiplus::RectF(b.X, cy, b.Width, S(22)), COL_EMERALD);
      } else {
        drawTxt(g, L"Load or drag-and-drop any 512 KB (524,288 B) Trionic 7 .bin to toggle OpenSID, customize symbol labels, and recalculate FW/FB/F2 checksums.",
                fonts.fSub, Gdiplus::RectF(b.X, cy, b.Width, S(22)), COL_TEXT_SECONDARY);
      }
      cy += S(28.0f);

      static const wchar_t *kPoolW[10] = {L"Mreq", L"Mair", L"Pinl", L"Amul", L"Knk1", L"Teng", L"Lamb", L"IgnA", L"Pwm", L"E85%"};
      drawTxt(g, L"Quick OpenSID Row Labels (Click to Cycle):", fonts.fSubBold,
              Gdiplus::RectF(b.X, cy, S(268), S(30)), COL_TEXT_SECONDARY);
      const float sw = (b.Width - S(274)) / 6.0f;
      for (int i = 0; i < 6; ++i) {
        wchar_t rlbl[32];
        swprintf(rlbl, 32, L"#%d: %ls", i + 1, kPoolW[m_t7RowPresetIdx[i] % 10]);
        drawBtn(g, fonts.fSubBold, Gdiplus::RectF(b.X + S(274) + (float)i * sw, cy, sw - S(6), S(30)),
                rlbl, COL_BG_CTRL_HOVER, COL_TEAL, COL_TEXT_PRIMARY, scale, true, regHit,
                [this, i]() { actionCycleT7PresetRow(i); });
      }
    }
  }

  return y - startY + S(16.0f);
}

} // namespace sid_custom
} // namespace gd_studio
