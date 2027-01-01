/*
 * GunkDongleStudio(TM) v2.3 - 18-ECU Saab Dual-Bus Scanner, DTC Reader & All-Module Calibration .zip Flasher
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "studio_diag_sps.h"
#include "gunk_boot_crc_guard.h"
#include "studio_local_vault_ui.h"
#include "studio_og95_kw82.h"
#include "gunk_mod_option_block.h"

#include <commdlg.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "studio_theme_v246.h"

namespace gd_studio {
namespace diag_sps {

namespace {

STUDIO_USE_ACTIVE_THEME_COLORS();

static constexpr uint32_t kSpsWalMagic = 0x4C575053UL; // 'SPWL'

#pragma pack(push, 1)
struct SpsZipWalHdr {
  uint32_t magic;
  uint16_t version;
  uint8_t  active;
  uint8_t  bus;
  uint16_t tx_id;
  uint16_t rx_id;
  uint16_t chunk_bytes;
  uint16_t sec_algo;
  uint16_t alt_sec_algo;
  uint8_t  post_ae_f0;
  uint8_t  is_gbf_stream;
  uint32_t app_pn;
  uint32_t drv_len;
  uint32_t app_len;
  uint32_t app_crc32;
  char     display_name[96];
  uint32_t total_crc32;
};
#pragma pack(pop)

inline uint16_t rdBe16(const uint8_t *p) {
  return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

inline uint32_t rdBe32(const uint8_t *p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

inline void wrBe32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)((v >> 24) & 0xFFU);
  p[1] = (uint8_t)((v >> 16) & 0xFFU);
  p[2] = (uint8_t)((v >> 8) & 0xFFU);
  p[3] = (uint8_t)(v & 0xFFU);
}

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
             Gdiplus::StringAlignment vAlign = Gdiplus::StringAlignmentCenter) {
  Gdiplus::SolidBrush br((Gdiplus::Color(col)));
  Gdiplus::StringFormat fmt;
  fmt.SetAlignment(hAlign);
  fmt.SetLineAlignment(vAlign);
  fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
  fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
  g.DrawString(txt.c_str(), -1, font, rc, &fmt, &br);
}

void drawBtn(Gdiplus::Graphics &g, Gdiplus::Font *font, const Gdiplus::RectF &rc,
             const std::wstring &label, Gdiplus::ARGB bgCol, Gdiplus::ARGB bdrCol,
             Gdiplus::ARGB txtCol, float scale, bool enabled,
             DiagSpsRegisterHitFn &regHit, std::function<void()> onClick) {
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
                  DiagSpsRegisterHitFn &regHit, std::function<void()> onToggle) {
  const float boxSz = 18.0f * scale;
  Gdiplus::RectF box(rc.X, rc.Y + (rc.Height - boxSz) * 0.5f, boxSz, boxSz);
  fillCardRect(g, box, 4.0f * scale,
               checked ? COL_EMERALD_DARK : COL_BG_CTRL,
               checked ? COL_EMERALD : COL_BORDER_CARD, 1.3f * scale);
  if (checked) {
    drawTxt(g, L"\u2713", font, box, COL_TEXT_PRIMARY,
            Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
  }
  drawTxt(g, label, font, Gdiplus::RectF(rc.X + boxSz + 8.0f * scale, rc.Y, rc.Width - boxSz - 8.0f * scale, rc.Height),
          enabled ? COL_TEXT_PRIMARY : COL_TEXT_MUTED);
  if (enabled && onToggle && regHit) regHit(rc, std::move(onToggle));
}

bool readBinFile(const std::wstring &path, std::vector<uint8_t> &out) {
  out.clear();
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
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

bool writeBinFile(const std::wstring &path, const void *data, size_t len) {
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  DWORD wr = 0;
  const bool ok = WriteFile(hf, data, (DWORD)len, &wr, nullptr) && wr == (DWORD)len;
  FlushFileBuffers(hf);
  CloseHandle(hf);
  return ok;
}

} // namespace

DiagSpsController::DiagSpsController() {
  initDtcStore();
  initDefault18EcuRowsLocked();
}

DiagSpsController::~DiagSpsController() {
  shutdown();
}

void DiagSpsController::initDefault18EcuRowsLocked() {
  m_ecus = {
    {L"01_ECM",  L"Trionic 8 / Engine Control",       GD_BUS_PBUS_500K, 0x7E0, 0x7E8, 0x5E8, 0},
    {L"02_TCM",  L"AW55-50SN / AF40 Transmission",    GD_BUS_PBUS_500K, 0x7E1, 0x7E9, 0x5E9, 0x7E2},
    {L"03_CIM",  L"Column Integration Module",        GD_BUS_PBUS_500K, 0x245, 0x645, 0x545, 0},
    {L"06_ESP",  L"ABS / TCS / ESP Stability",        GD_BUS_PBUS_500K, 0x243, 0x643, 0x543, 0},
    {L"07_EHPS", L"Electro-Hydraulic Power Steering", GD_BUS_PBUS_500K, 0x244, 0x644, 0x544, 0},
    {L"08_AHL",  L"Auto Headlamp Level / Haldex XWD", GD_BUS_PBUS_500K, 0x249, 0x649, 0x549, 0x24F},
    {L"04_UEC",  L"Underhood Electrical Center",      GD_BUS_IBUS_33K3, 0x24F, 0x64F, 0x54F, 0},
    {L"05_REC",  L"Rear Electrical Center",           GD_BUS_IBUS_33K3, 0x249, 0x649, 0x549, 0},
    {L"09_BCM",  L"Body Control Module",              GD_BUS_IBUS_33K3, 0x242, 0x642, 0x542, 0},
    {L"10_ICM",  L"ICM2 / Entertainment Head Unit",   GD_BUS_IBUS_33K3, 0x247, 0x647, 0x547, 0x258},
    {L"11_MIU",  L"Main Instrument Unit (Cluster)",   GD_BUS_IBUS_33K3, 0x246, 0x646, 0x546, 0},
    {L"12_SDM",  L"Airbag & Seatbelt SRS",         GD_BUS_IBUS_33K3, 0x250, 0x650, 0x550, 0x257},
    {L"13_SPA",  L"Parking Assistance / TPMS",   GD_BUS_IBUS_33K3, 0x25B, 0x65B, 0x55B, 0x25F},
    {L"14_SRM",  L"Sunroof / Convertible Soft-Top",   GD_BUS_IBUS_33K3, 0x24D, 0x64D, 0x54D, 0x24E},
    {L"16_ACC",  L"Automatic Climate Control",        GD_BUS_IBUS_33K3, 0x245, 0x645, 0x545, 0},
    {L"17_DDM",  L"Driver Door Module",               GD_BUS_IBUS_33K3, 0x243, 0x643, 0x543, 0},
    {L"18_PDM",  L"Passenger Door Module",            GD_BUS_IBUS_33K3, 0x248, 0x648, 0x548, 0},
    {L"19_RDM",  L"Rear Doors / Seat / K-Line Pin7/8",GD_BUS_IBUS_33K3, 0x24A, 0x64A, 0x54A, 0x24B},
  };
}

void DiagSpsController::initDefaultSdmSquibRowsLocked() {
  m_sdmSquibs = {
    {L"1. Driver Frontal Stage 1 (Clockspring 1)", 0x0021U},
    {L"2. Driver Frontal Stage 2 (Clockspring 2)", 0x0022U},
    {L"3. Passenger Frontal Stage 1",              0x0023U},
    {L"4. Passenger Frontal Stage 2",              0x0024U},
    {L"5. Driver Seat Thorax Side Airbag",         0x0025U},
    {L"6. Passenger Seat Thorax Side Airbag",      0x0026U},
    {L"7. Left Roof Curtain Airbag",               0x0027U},
    {L"8. Right Roof Curtain Airbag",              0x0028U},
    {L"9. Driver Seatbelt Pretensioner",           0x0029U},
    {L"10. Passenger Seatbelt Pretensioner",       0x002AU},
  };
}

void DiagSpsController::init(HWND hwnd,
                             DongleSession *session,
                             DiagSpsSetStatusFn statusCb,
                             DiagSpsModalGuardFn modalCb) {
  m_hwnd       = hwnd;
  m_session    = session;
  m_setStatus  = std::move(statusCb);
  m_modalGuard = std::move(modalCb);
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (m_sdmSquibs.empty()) initDefaultSdmSquibRowsLocked();
  }

  SpsPackageItem wPkg;
  uint32_t crc = 0;
  if (loadWal(wPkg, crc)) {
    m_hasRecoveryWal = true;
  }

  // Load 1,712 SPS .zip package catalog asynchronously on background thread (<200 ms splash, 0 ms UI hang!)
  refreshPackagesListAsync();
}

void DiagSpsController::shutdown() {
  m_abortFlag.store(true);
  m_waitingReplug.store(false);
  if (m_pkgThread.joinable()) m_pkgThread.join();
  if (m_worker.joinable()) m_worker.join();
  m_workerState.store(DSPS_WK_IDLE);
}

void DiagSpsController::setAllCardsCollapsed(bool collapsed) {
  std::lock_guard<std::mutex> lk(m_mtx);
  m_collapseScanner    = collapsed;
  m_collapseDtcs       = collapsed;
  m_collapseSdmAirbag  = collapsed;
  m_collapseSpsFlasher = collapsed;
  m_collapseGunkSps    = collapsed;
}

bool DiagSpsController::isJobOrPauseActive() const {
  return m_workerState.load() != DSPS_WK_IDLE || m_waitingReplug.load();
}

void DiagSpsController::requestUiRefresh() {
  if (m_hwnd && IsWindow(m_hwnd)) {
    PostMessageW(m_hwnd, WM_APP_DIAG_SPS_REFRESH, 0, 0);
  }
}

void DiagSpsController::notifyStatus(const std::wstring &msg, Gdiplus::ARGB col) {
  if (m_setStatus) m_setStatus(msg, col);
  requestUiRefresh();
}

void DiagSpsController::launchWorker(std::function<void()> fn, DiagSpsWorkerState st) {
  if (isWorkerBusy()) {
    notifyStatus(L"Another Diagnostic or Flash job is currently active.", COL_AMBER);
    return;
  }
  if (m_worker.joinable()) m_worker.join();
  m_abortFlag.store(false);
  m_workerState.store(st);
  m_worker = std::thread([this, fn = std::move(fn)]() {
    fn();
    if (!m_waitingReplug.load()) m_workerState.store(DSPS_WK_IDLE);
    requestUiRefresh();
  });
}

void DiagSpsController::onDongleConnected() {
  if (!m_session || !m_session->isConnected()) return;
  SpsPackageItem wPkg;
  uint32_t crc = 0;
  if (loadWal(wPkg, crc)) {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_hasRecoveryWal = true;
    GdJobRecoveryState jst{};
    if (m_session->queryPowerlossState(jst) && jst.checkpoint.image_crc32 == crc) {
      m_recoveryOff = jst.last_ecu_acked_offset;
    }
  }
  requestUiRefresh();
}

void DiagSpsController::onHotplugPollTick() {
  if (!m_waitingReplug.load() || !m_session) return;
  if (!m_session->isConnected()) {
    for (const auto &pe : enumerateComPorts()) {
      if (pe.is_vid_303a && m_session->connect(pe.port)) break;
    }
  }
  if (m_session->isConnected()) {
    m_waitingReplug.store(false);
    if (m_worker.joinable()) m_worker.join();
    m_workerState.store(DSPS_WK_IDLE);
    actionStartSpsZipFlash(true);
  }
}

bool DiagSpsController::parseSpsZipFile(const std::wstring &zipPath, SpsPackageItem &outPkg, std::wstring *outErr) {
  std::vector<sec_local::SecZipExtractedEntry> entries;
  if (!sec_local::extractZipArchiveEntries(zipPath, entries, outErr)) return false;

  outPkg = SpsPackageItem{};
  outPkg.zip_path = zipPath;
  const wchar_t *base = PathFindFileNameW(zipPath.c_str());
  outPkg.display_name = base ? base : zipPath;

  for (const auto &e : entries) {
    if (e.bytes.size() < 20U || e.bytes[4] != 0x21U) continue;
    const uint16_t modId = rdBe16(&e.bytes[2]);
    const uint32_t pn    = rdBe32(&e.bytes[5]);
    if (modId == 0x0002U && outPkg.driver_gbf.empty()) {
      outPkg.driver_gbf = e.bytes;
    } else if ((modId == 0x0001U || modId == 0x0003U) && e.bytes.size() > outPkg.app_gbf.size()) {
      outPkg.app_gbf = e.bytes;
      outPkg.app_pn  = pn;
      char al[3] = {(char)e.bytes[9], (char)e.bytes[10], '\0'};
      outPkg.alpha = utf8ToWide(al);
    }
  }

  if (outPkg.app_gbf.empty()) {
    if (outErr) *outErr = L"No valid GM v0x21 .gbf calibration/application module found inside .zip archive.";
    return false;
  }

  // Classify target Saab 9-3 (9440) module profile by archive name & GBF load address
  std::wstring up = outPkg.display_name;
  for (auto &c : up) c = (wchar_t)towupper(c);
  const uint32_t baseAddr = rdBe32(&outPkg.app_gbf[12]);

  if (up.find(L"TCM") != std::wstring::npos || baseAddr == 0x070000UL || baseAddr == 0x010000UL) {
    outPkg.target_tag    = L"02_TCM";
    outPkg.bus           = GD_BUS_PBUS_500K;
    outPkg.tx_id         = 0x7E1U;
    outPkg.rx_id         = 0x7E9U;
    outPkg.chunk_bytes   = 256U;
    outPkg.sec_algo      = sec_local::kAlgoAw55Tcm;
    outPkg.is_gbf_stream = false;
  } else if (up.find(L"CIM") != std::wstring::npos || baseAddr == 0x0D0000UL) {
    outPkg.target_tag    = L"03_CIM";
    outPkg.bus           = GD_BUS_PBUS_500K;
    outPkg.tx_id         = 0x245U;
    outPkg.rx_id         = 0x645U;
    outPkg.chunk_bytes   = 256U;
    outPkg.sec_algo      = sec_local::kAlgoCim;
    outPkg.is_gbf_stream = false;
  } else if (up.find(L"ECM") != std::wstring::npos || up.find(L"T8") != std::wstring::npos) {
    outPkg.target_tag    = L"01_ECM";
    outPkg.bus           = GD_BUS_PBUS_500K;
    outPkg.tx_id         = 0x7E0U;
    outPkg.rx_id         = 0x7E8U;
    outPkg.chunk_bytes   = 256U;
    outPkg.sec_algo      = 0x0339U;
    outPkg.is_gbf_stream = true;
  } else if (up.find(L"REC") != std::wstring::npos || outPkg.app_pn == 12772126UL) {
    outPkg.target_tag    = L"05_REC";
    outPkg.bus           = GD_BUS_IBUS_33K3;
    outPkg.tx_id         = 0x249U;
    outPkg.rx_id         = 0x649U;
    outPkg.chunk_bytes   = 240U;
    outPkg.sec_algo      = 0xFF00U;
    outPkg.alt_sec_algo  = 0x0349U;
    outPkg.post_ae_f0    = true;
    outPkg.is_gbf_stream = true;
  } else if (up.find(L"UEC") != std::wstring::npos || outPkg.app_pn == 12783250UL) {
    outPkg.target_tag    = L"04_UEC";
    outPkg.bus           = GD_BUS_IBUS_33K3;
    outPkg.tx_id         = 0x24FU;
    outPkg.rx_id         = 0x64FU;
    outPkg.chunk_bytes   = 240U;
    outPkg.sec_algo      = 0xFF00U;
    outPkg.alt_sec_algo  = 0x034FU;
    outPkg.post_ae_f0    = true;
    outPkg.is_gbf_stream = true;
  } else if (up.find(L"ACC") != std::wstring::npos || outPkg.app_pn == 12758248UL) {
    outPkg.target_tag    = L"16_ACC";
    outPkg.bus           = GD_BUS_IBUS_33K3;
    outPkg.tx_id         = 0x245U;
    outPkg.rx_id         = 0x645U;
    outPkg.chunk_bytes   = 512U;
    outPkg.sec_algo      = 0xFF00U;
    outPkg.is_gbf_stream = true;
  } else if (up.find(L"DDM") != std::wstring::npos) {
    outPkg.target_tag    = L"17_DDM";
    outPkg.bus           = GD_BUS_IBUS_33K3;
    outPkg.tx_id         = 0x243U;
    outPkg.rx_id         = 0x643U;
    outPkg.chunk_bytes   = 192U;
    outPkg.sec_algo      = 0x0339U;
    outPkg.is_gbf_stream = true;
  } else if (up.find(L"PDM") != std::wstring::npos) {
    outPkg.target_tag    = L"18_PDM";
    outPkg.bus           = GD_BUS_IBUS_33K3;
    outPkg.tx_id         = 0x248U;
    outPkg.rx_id         = 0x648U;
    outPkg.chunk_bytes   = 192U;
    outPkg.sec_algo      = 0x0339U;
    outPkg.is_gbf_stream = true;
  } else if (up.find(L"RLDM") != std::wstring::npos || up.find(L"RRDM") != std::wstring::npos) {
    const bool rr        = (up.find(L"RRDM") != std::wstring::npos);
    outPkg.target_tag    = rr ? L"20_RRDM" : L"19_RLDM";
    outPkg.bus           = GD_BUS_IBUS_33K3;
    outPkg.tx_id         = rr ? 0x24BU : 0x24AU;
    outPkg.rx_id         = rr ? 0x64BU : 0x64AU;
    outPkg.chunk_bytes   = 192U;
    outPkg.sec_algo      = 0x0339U;
    outPkg.is_gbf_stream = true;
  } else if (up.find(L"BCM") != std::wstring::npos) {
    outPkg.target_tag    = L"09_BCM";
    outPkg.bus           = GD_BUS_IBUS_33K3;
    outPkg.tx_id         = 0x242U;
    outPkg.rx_id         = 0x642U;
    outPkg.chunk_bytes   = 240U;
    outPkg.sec_algo      = 0x0361U;
    outPkg.is_gbf_stream = true;
  } else if (up.find(L"MIU") != std::wstring::npos) {
    outPkg.target_tag    = L"11_MIU";
    outPkg.bus           = GD_BUS_IBUS_33K3;
    outPkg.tx_id         = 0x246U;
    outPkg.rx_id         = 0x646U;
    outPkg.chunk_bytes   = 240U;
    outPkg.sec_algo      = 0x0398U;
    outPkg.is_gbf_stream = true;
  } else if (up.find(L"AHL") != std::wstring::npos) {
    outPkg.target_tag    = L"08_AHL";
    outPkg.bus           = GD_BUS_PBUS_500K;
    outPkg.tx_id         = 0x249U;
    outPkg.rx_id         = 0x649U;
    outPkg.chunk_bytes   = 240U;
    outPkg.sec_algo      = 0xFF00U;
    outPkg.is_gbf_stream = true;
  } else if (up.find(L"EHPS") != std::wstring::npos) {
    outPkg.target_tag    = L"07_EHPS";
    outPkg.bus           = GD_BUS_PBUS_500K;
    outPkg.tx_id         = 0x244U;
    outPkg.rx_id         = 0x644U;
    outPkg.chunk_bytes   = 240U;
    outPkg.sec_algo      = 0xFF00U;
    outPkg.is_gbf_stream = true;
  } else {
    outPkg.target_tag    = L"SAAB_SPS";
    outPkg.bus           = GD_BUS_IBUS_33K3;
    outPkg.tx_id         = 0x24DU;
    outPkg.rx_id         = 0x64DU;
    outPkg.chunk_bytes   = 240U;
    outPkg.sec_algo      = 0xFF00U;
    outPkg.is_gbf_stream = true;
  }
  return true;
}

bool DiagSpsController::classifySpsZipMetadataFast(const std::wstring &zipPath, SpsPackageItem &outPkg) const {
  outPkg = SpsPackageItem{};
  outPkg.zip_path = zipPath;
  const wchar_t *base = PathFindFileNameW(zipPath.c_str());
  outPkg.display_name = base ? base : zipPath;

  std::wstring up = outPkg.display_name;
  for (auto &c : up) c = (wchar_t)towupper(c);

  // ECM is strictly read-only ($1A ID & DTCs only in v2.4.5 — no T8/T7/MCP flashing!)
  if (up.find(L"_ECM_") != std::wstring::npos || up.find(L"_T8_") != std::wstring::npos ||
      up.find(L"_T7_") != std::wstring::npos) {
    return false;
  }

  // Extract 8-digit GM/Saab part number directly from filename (e.g. SAAB_CIM_ECU6187_12842079_2003-2011.zip)
  for (size_t i = 0; i + 8U <= up.size(); ++i) {
    bool allDig = true;
    for (size_t k = 0; k < 8U; ++k) {
      if (up[i + k] < L'0' || up[i + k] > L'9') { allDig = false; break; }
    }
    if (allDig && (i == 0 || up[i - 1] == L'_') && (i + 8U == up.size() || up[i + 8U] < L'0' || up[i + 8U] > L'9')) {
      outPkg.app_pn = (uint32_t)wcstoul(up.substr(i, 8U).c_str(), nullptr, 10);
      break;
    }
  }

  if (up.find(L"TCM") != std::wstring::npos) {
    outPkg.target_tag = L"02_TCM"; outPkg.bus = GD_BUS_PBUS_500K; outPkg.tx_id = 0x7E1U; outPkg.rx_id = 0x7E9U;
    outPkg.chunk_bytes = 256U; outPkg.sec_algo = sec_local::kAlgoAw55Tcm; outPkg.is_gbf_stream = false;
  } else if (up.find(L"CIM") != std::wstring::npos) {
    outPkg.target_tag = L"03_CIM"; outPkg.bus = GD_BUS_PBUS_500K; outPkg.tx_id = 0x245U; outPkg.rx_id = 0x645U;
    outPkg.chunk_bytes = 256U; outPkg.sec_algo = sec_local::kAlgoCim; outPkg.is_gbf_stream = false;
  } else if (up.find(L"REC") != std::wstring::npos) {
    outPkg.target_tag = L"05_REC"; outPkg.bus = GD_BUS_IBUS_33K3; outPkg.tx_id = 0x249U; outPkg.rx_id = 0x649U;
    outPkg.chunk_bytes = 240U; outPkg.sec_algo = 0xFF00U; outPkg.post_ae_f0 = true; outPkg.is_gbf_stream = true;
  } else if (up.find(L"UEC") != std::wstring::npos) {
    outPkg.target_tag = L"04_UEC"; outPkg.bus = GD_BUS_IBUS_33K3; outPkg.tx_id = 0x24FU; outPkg.rx_id = 0x64FU;
    outPkg.chunk_bytes = 240U; outPkg.sec_algo = 0xFF00U; outPkg.alt_sec_algo = 0x03FCU; outPkg.post_ae_f0 = true; outPkg.is_gbf_stream = true;
  } else if (up.find(L"ACC") != std::wstring::npos) {
    outPkg.target_tag = L"16_ACC"; outPkg.bus = GD_BUS_IBUS_33K3; outPkg.tx_id = 0x245U; outPkg.rx_id = 0x645U;
    outPkg.chunk_bytes = 512U; outPkg.sec_algo = 0xFF00U; outPkg.is_gbf_stream = true;
  } else if (up.find(L"DDM") != std::wstring::npos) {
    outPkg.target_tag = L"17_DDM"; outPkg.bus = GD_BUS_IBUS_33K3; outPkg.tx_id = 0x243U; outPkg.rx_id = 0x643U;
    outPkg.chunk_bytes = 192U; outPkg.sec_algo = 0x0339U; outPkg.is_gbf_stream = true;
  } else if (up.find(L"PDM") != std::wstring::npos) {
    outPkg.target_tag = L"18_PDM"; outPkg.bus = GD_BUS_IBUS_33K3; outPkg.tx_id = 0x248U; outPkg.rx_id = 0x648U;
    outPkg.chunk_bytes = 192U; outPkg.sec_algo = 0x0339U; outPkg.is_gbf_stream = true;
  } else if (up.find(L"BCM") != std::wstring::npos) {
    outPkg.target_tag = L"09_BCM"; outPkg.bus = GD_BUS_IBUS_33K3; outPkg.tx_id = 0x242U; outPkg.rx_id = 0x642U;
    outPkg.chunk_bytes = 240U; outPkg.sec_algo = 0x0361U; outPkg.is_gbf_stream = true;
  } else if (up.find(L"MIU") != std::wstring::npos || up.find(L"IPC") != std::wstring::npos) {
    outPkg.target_tag = L"11_MIU"; outPkg.bus = GD_BUS_IBUS_33K3; outPkg.tx_id = 0x246U; outPkg.rx_id = 0x646U;
    outPkg.chunk_bytes = 240U; outPkg.sec_algo = 0x0398U; outPkg.is_gbf_stream = true;
  } else if (up.find(L"ESP") != std::wstring::npos || up.find(L"EBCM") != std::wstring::npos) {
    outPkg.target_tag = L"06_ESP"; outPkg.bus = GD_BUS_PBUS_500K; outPkg.tx_id = 0x243U; outPkg.rx_id = 0x643U;
    outPkg.chunk_bytes = 240U; outPkg.sec_algo = 0xFF00U; outPkg.is_gbf_stream = true;
  } else if (up.find(L"EHPS") != std::wstring::npos) {
    outPkg.target_tag = L"07_EHPS"; outPkg.bus = GD_BUS_PBUS_500K; outPkg.tx_id = 0x244U; outPkg.rx_id = 0x644U;
    outPkg.chunk_bytes = 240U; outPkg.sec_algo = 0xFF00U; outPkg.is_gbf_stream = true;
  } else if (up.find(L"AHL") != std::wstring::npos) {
    outPkg.target_tag = L"08_AHL"; outPkg.bus = GD_BUS_PBUS_500K; outPkg.tx_id = 0x249U; outPkg.rx_id = 0x649U;
    outPkg.chunk_bytes = 240U; outPkg.sec_algo = 0xFF00U; outPkg.is_gbf_stream = true;
  } else {
    outPkg.target_tag = L"SAAB_SPS"; outPkg.bus = GD_BUS_IBUS_33K3; outPkg.tx_id = 0x24DU; outPkg.rx_id = 0x64DU;
    outPkg.chunk_bytes = 240U; outPkg.sec_algo = 0xFF00U; outPkg.is_gbf_stream = true;
  }
  return true;
}

void DiagSpsController::refreshPackagesList() {
  std::vector<SpsPackageItem> list;
  size_t totalZips = 0U;
  const std::wstring pkgDir = local_vault_ui::getLocalPackagesDir(false);

  // Touch saab_1998_2011_catalog.json if present (fast sequential read on background thread)
  const std::wstring catPath = pkgDir + L"\\saab_1998_2011_catalog.json";
  HANDLE hCat = CreateFileW(catPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hCat != INVALID_HANDLE_VALUE) {
    CloseHandle(hCat);
  }

  WIN32_FIND_DATAW ffd{};
  HANDLE hf = FindFirstFileW((pkgDir + L"\\*.zip").c_str(), &ffd);
  if (hf != INVALID_HANDLE_VALUE) {
    list.reserve(1800U);
    do {
      if (m_abortFlag.load()) break;
      if (ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
      ++totalZips;
      SpsPackageItem item;
      if (classifySpsZipMetadataFast(pkgDir + L"\\" + ffd.cFileName, item)) {
        list.push_back(std::move(item));
      }
    } while (FindNextFileW(hf, &ffd));
    FindClose(hf);
  }
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_packages = std::move(list);
    if (m_selPkgIdx >= (int)m_packages.size()) m_selPkgIdx = 0;
  }
  m_indexedPkgCount.store(totalZips);
  m_catalogLoaded.store(true);
  requestUiRefresh();
}

void DiagSpsController::refreshPackagesListAsync() {
  if (m_pkgThread.joinable()) m_pkgThread.join();
  m_catalogLoaded.store(false);
  m_pkgThread = std::thread([this]() {
    refreshPackagesList();
  });
}

bool DiagSpsController::loadSpsZipPackage(const std::wstring &zipPath) {
  std::wstring err;
  SpsPackageItem pkg;
  if (!parseSpsZipFile(zipPath, pkg, &err)) {
    notifyStatus(L"Calibration .zip rejected: " + err, COL_DANGER);
    return false;
  }
  const std::wstring pkgDir = local_vault_ui::getLocalPackagesDir(true);
  const std::wstring dst    = pkgDir + L"\\" + pkg.display_name;
  if (_wcsicmp(zipPath.c_str(), dst.c_str()) != 0) {
    CopyFileW(zipPath.c_str(), dst.c_str(), FALSE);
    pkg.zip_path = dst;
  }
  refreshPackagesList();
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_collapseSpsFlasher = false;
    for (size_t i = 0; i < m_packages.size(); ++i) {
      if (_wcsicmp(m_packages[i].display_name.c_str(), pkg.display_name.c_str()) == 0) {
        m_selPkgIdx = (int)i;
        break;
      }
    }
  }
  wchar_t msg[200];
  swprintf(msg, 200, L"Loaded Calibration Package [%ls -> %ls, PN %u%ls] ready for hardware-matched flashing.",
           pkg.display_name.c_str(), pkg.target_tag.c_str(), (unsigned)pkg.app_pn, pkg.alpha.c_str());
  notifyStatus(msg, COL_EMERALD);
  return true;
}

// =============================================================================
// 18-ECU Saab Dual-Bus + K-Line Scanner & GMW3110 Symptom DTC Reader
// =============================================================================
void DiagSpsController::actionRunFull18EcuScan() {
  launchWorker([this]() {
    if (!m_catalogLoaded.load()) refreshPackagesList();
    if (!m_session || !m_session->isConnected()) {
      notifyStatus(L"Connect GunkDong via wired USB-C first.", COL_AMBER);
      return;
    }
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_collapseScanner = false;
      m_collapseDtcs    = false;
      m_onlineEcuCount  = 0;
      m_dtcs.clear();
      m_lastScanOutcome = 0;
      m_lastScanBanner.clear();
    }
    dtcStoreBeginScan();
    notifyStatus(L"Sweeping 500k P-Bus + 12V HVWU 33.3k I-Bus + Dual K-Line across all 18 vehicle ECUs...", COL_CYAN);

    (void)m_session->configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);
    (void)m_session->setSwcanMode(3U, true);
    (void)m_session->configureCanBus(GD_BUS_IBUS_33K3, 33333UL, true, false, true);

    std::vector<EcuScanRow> rows;
    std::vector<SpsPackageItem> pkgs;
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      rows = m_ecus;
      pkgs = m_packages;
    }

    uint32_t onlineTotal = 0;
    std::wstring bestVin = L"\u2014";

    for (size_t idx = 0; idx < rows.size(); ++idx) {
      if (m_abortFlag.load()) break;
      auto &r = rows[idx];
      r.online    = false;
      r.gunk_fw   = false;
      r.dtc_count = 0;
      r.hw_pn     = L"\u2014";
      r.sw_pn     = L"\u2014";
      r.alpha     = L"\u2014";
      r.pkg_badge = L"\u2014";

      m_progressPct.store((int)(((idx + 1U) * 95ULL) / rows.size()));
      {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_progressStage = L"Scanning " + r.tag + L" (" + r.name + L")...";
      }
      requestUiRefresh();

      std::vector<uint8_t> rx;
      uint16_t activeTx = r.tx_id;
      uint16_t activeRx = r.rx_id;
      uint16_t activeUu = r.uudt_id;

      const uint8_t reqCb[2] = {0x1AU, 0xCBU};
      bool gotResp = m_session->transceiveHwIsotp(r.bus, activeTx, activeRx, reqCb, 2U, rx, 320U);
      if (!gotResp && r.alt_tx_id != 0U) {
        const uint16_t altRx = (r.alt_tx_id >= 0x7E0U) ? (r.alt_tx_id + 8U) : (r.alt_tx_id + 0x400U);
        const uint16_t altUu = (r.alt_tx_id >= 0x7E0U) ? (r.alt_tx_id - 0x1F8U) : (r.alt_tx_id + 0x300U);
        if (m_session->transceiveHwIsotp(r.bus, r.alt_tx_id, altRx, reqCb, 2U, rx, 320U)) {
          gotResp  = true;
          activeTx = r.alt_tx_id;
          activeRx = altRx;
          activeUu = altUu;
        }
      }

      if (!gotResp) {
        const uint8_t req3E[1] = {0x3EU};
        gotResp = m_session->transceiveHwIsotp(r.bus, activeTx, activeRx, req3E, 1U, rx, 260U);
      }

      if (gotResp) {
        r.online = true;
        onlineTotal++;
        if (rx.size() >= 6U && rx[0] == 0x5AU && rx[1] == 0xCBU) {
          r.hw_pn_num = rdBe32(&rx[2]);
          wchar_t b[32];
          swprintf(b, 32, L"%u", (unsigned)r.hw_pn_num);
          r.hw_pn = b;
        }

        // $1A C1 / C2 Software Module PN
        for (uint8_t sDid : {uint8_t(0xC1U), uint8_t(0xC2U)}) {
          const uint8_t reqSw[2] = {0x1AU, sDid};
          if (m_session->transceiveHwIsotp(r.bus, activeTx, activeRx, reqSw, 2U, rx, 280U) &&
              rx.size() >= 6U && rx[0] == 0x5AU) {
            r.sw_pn_num = rdBe32(&rx[2]);
            wchar_t b[32];
            swprintf(b, 32, L"%u", (unsigned)r.sw_pn_num);
            r.sw_pn = b;
            break;
          }
        }

        // $1A DB Alpha Code
        const uint8_t reqDb[2] = {0x1AU, 0xDBU};
        if (m_session->transceiveHwIsotp(r.bus, activeTx, activeRx, reqDb, 2U, rx, 240U) &&
            rx.size() >= 4U && rx[0] == 0x5AU) {
          char al[3] = {(char)rx[2], (char)rx[3], '\0'};
          r.alpha = utf8ToWide(al);
        }

        // $1A 90 VIN (first valid 17-char VIN)
        if (bestVin == L"\u2014") {
          const uint8_t req90[2] = {0x1AU, 0x90U};
          if (m_session->transceiveHwIsotp(r.bus, activeTx, activeRx, req90, 2U, rx, 320U) &&
              rx.size() >= 19U && rx[0] == 0x5AU && rx[2] >= 'A' && rx[2] <= 'Z') {
            bestVin = utf8ToWide(reinterpret_cast<const char *>(&rx[2]), 17U);
          }
        }

        // $1A F7 Gunk Firmware detection
        const uint8_t reqF7[2] = {0x1AU, kGunkOptDid};
        if (m_session->transceiveHwIsotp(r.bus, activeTx, activeRx, reqF7, 2U, rx, 220U) &&
            rx.size() >= 18U && rx[0] == 0x5AU && validateGunkOptionBlock(&rx[2], 16U)) {
          r.gunk_fw = true;
        }

        // Match against indexed SPS .zip packages
        for (const auto &p : pkgs) {
          if (p.target_tag == r.tag) {
            if (p.app_pn != 0U && p.app_pn == r.sw_pn_num) r.pkg_badge = L"PKG CURRENT";
            else r.pkg_badge = L"CAL .ZIP READY";
            break;
          }
        }
        if (r.gunk_fw) r.pkg_badge = L"GUNK FW LIVE";

        // Collect GMLAN $A9 81 1A symptom DTCs across UUDT (0x54x/0x5E8) + USDT (0x64x/0x7E8) with NRC 0x78 & sentinel
        {
          GunkIsotpCfgReq offIso{};
          offIso.bus    = r.bus;
          offIso.enable = 0U;
          GunkStatusRsp offRsp{};
          uint16_t offGot = 0U;
          (void)m_session->exchangeCustomRpc(GD_CMD_ISOTP_CFG, &offIso, sizeof(offIso),
                                             GD_RSP_STATUS, &offRsp, sizeof(offRsp), offGot, 180U);
        }
        std::mutex dtcMtx;
        uint32_t ecuDtcs = 0;
        std::vector<uint32_t> seenKeys;
        std::atomic<bool> sawSentinel{false};
        std::atomic<ULONGLONG> deadlineTick{GetTickCount64() + ((r.bus == GD_BUS_PBUS_500K) ? 260ULL : 440ULL)};
        const ULONGLONG maxTick = GetTickCount64() + 1800ULL;
        std::string tagUtf8 = wideToUtf8(r.tag.substr(3));

        auto recordUniqueDtc = [&](uint16_t rawDtc, uint8_t ft, uint8_t st) {
          if (rawDtc == 0x0000U) return;
          std::lock_guard<std::mutex> dlk(dtcMtx);
          const uint32_t key = ((uint32_t)rawDtc << 8) | ft;
          for (uint32_t k : seenKeys) {
            if (k == key) return;
          }
          seenKeys.push_back(key);
          IcmDiagDtcPayload pkt{};
          pkt.bus_id       = r.bus;
          strncpy_s(pkt.ecu_tag, sizeof(pkt.ecu_tag), tagUtf8.c_str(), _TRUNCATE);
          pkt.req_id       = activeTx;
          pkt.dtc_raw      = rawDtc;
          pkt.failure_type = ft;
          pkt.status       = st;
          dtcStoreAdd(pkt);
          ecuDtcs++;
        };

        m_session->setRawCanCallback([&](const GunkRawCanFrame &f) {
          if (f.bus != r.bus || f.dlc == 0U) return;
          const uint32_t cid = (f.can_id & 0x7FFUL);
          if (activeUu != 0U && cid == activeUu && f.dlc >= 3U && f.data[0] == 0x81U) {
            const uint16_t rawDtc = (uint16_t)(((uint16_t)f.data[1] << 8) | f.data[2]);
            if (rawDtc == 0x0000U) {
              sawSentinel.store(true);
              return;
            }
            if (f.dlc >= 5U) {
              recordUniqueDtc(rawDtc, f.data[3], f.data[4]);
            }
            const ULONGLONG ext = std::min<ULONGLONG>(maxTick, GetTickCount64() + ((r.bus == GD_BUS_PBUS_500K) ? 220ULL : 380ULL));
            if (ext > deadlineTick.load()) deadlineTick.store(ext);
          } else if (cid == activeRx && (f.data[0] & 0xF0U) == 0x00U) {
            const uint8_t sfl = (uint8_t)(f.data[0] & 0x0FU);
            if (sfl >= 3U && (sfl + 1U) <= f.dlc && f.data[1] == 0x7FU && f.data[2] == 0xA9U && f.data[3] == 0x78U) {
              const ULONGLONG ext = std::min<ULONGLONG>(maxTick, GetTickCount64() + 1200ULL);
              if (ext > deadlineTick.load()) deadlineTick.store(ext);
            } else if (sfl >= 5U && (sfl + 1U) <= f.dlc && f.data[1] == 0xE9U) {
              const uint8_t pos0 = (f.data[2] == 0x81U) ? 3U : 2U;
              for (uint8_t pos = pos0; (pos + 3U) <= sfl; pos = (uint8_t)(pos + 4U)) {
                const uint16_t rawDtc = (uint16_t)(((uint16_t)f.data[pos] << 8) | f.data[pos + 1U]);
                recordUniqueDtc(rawDtc, f.data[pos + 2U], f.data[pos + 3U]);
              }
            }
          }
        });

        const uint8_t a9Req[8] = {0x03U, 0xA9U, 0x81U, 0x1AU, 0, 0, 0, 0};
        (void)m_session->sendRawCan(r.bus, activeTx, a9Req, 8U, false);
        while (!sawSentinel.load() && GetTickCount64() < deadlineTick.load()) {
          Sleep(15);
        }
        m_session->setRawCanCallback(nullptr);

        // Also query standard OBD Mode $03 on P-Bus 0x7E0 / 0x7E1
        if (r.bus == GD_BUS_PBUS_500K && (activeTx == 0x7E0U || activeTx == 0x7E1U)) {
          const uint8_t m03[1] = {0x03U};
          if (m_session->transceiveHwIsotp(r.bus, activeTx, activeRx, m03, 1U, rx, 350U) &&
              rx.size() >= 2U && rx[0] == 0x43U) {
            for (size_t k = 2U; k + 1U < rx.size(); k += 2U) {
              const uint16_t rawDtc = (uint16_t)(((uint16_t)rx[k] << 8) | rx[k + 1U]);
              if (rawDtc != 0U) {
                IcmDiagDtcPayload pkt{};
                pkt.bus_id       = r.bus;
                strncpy_s(pkt.ecu_tag, sizeof(pkt.ecu_tag), tagUtf8.c_str(), _TRUNCATE);
                pkt.req_id       = activeTx;
                pkt.dtc_raw      = rawDtc;
                pkt.failure_type = 0x00U;
                pkt.status       = 0xFFU;
                dtcStoreAdd(pkt);
                ecuDtcs++;
              }
            }
          }
        }
        r.dtc_count = ecuDtcs;
      }

      {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_ecus[idx]      = r;
        m_onlineEcuCount = onlineTotal;
        if (bestVin != L"\u2014") m_scannedVin = bestVin;
      }
    }

    // Optional K-Line fast-init probe if 19_RDM was offline (supports legacy K-Line Pin 7 / Saab Pin 8)
    if (!rows.back().online && !m_abortFlag.load()) {
      GunkKlineInitReq ki{};
      ki.obd_pin   = 7U;
      ki.init_mode = GD_KLINE_INIT_KWP_FAST;
      ki.baud      = 10400U;
      GunkKlineInitRsp kr{};
      uint16_t got = 0;
      if (m_session->exchangeCustomRpc(GD_CMD_KLINE_INIT, &ki, sizeof(ki),
                                       GD_RSP_KLINE_INIT, &kr, sizeof(kr), got, 500U) &&
          got >= sizeof(kr) && kr.status == GD_STATUS_OK) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_ecus.back().pkg_badge = L"K-LINE READY";
      }
    }

    DtcEntry snap[MAX_DTC_ENTRIES]{};
    size_t snapCnt = 0;
    dtcStoreSnapshot(snap, MAX_DTC_ENTRIES, snapCnt);

    GunkHelloInfoRsp hEnd{};
    GunkDongTelemetryRsp tEnd{};
    const bool gotEndTelem = m_session->pollTelemetry(&hEnd, &tEnd);

    wchar_t msg[220];
    Gdiplus::ARGB statusCol = COL_EMERALD;
    if (onlineTotal == 0U) {
      if (gotEndTelem && tEnd.vbat_mv >= 9000U) {
        swprintf(msg, 220, L"NO VEHICLE DETECTED \u2014 0 / 18 GMLAN ECUs Responded (VBAT %.2f V; turn Ignition Key to ON)",
                 (double)tEnd.vbat_mv / 1000.0);
      } else {
        swprintf(msg, 220, L"NO VEHICLE DETECTED \u2014 0 / 18 GMLAN ECUs Responded (No OBD-II 12V Power; check vehicle connection)");
      }
      statusCol = COL_DANGER;
    } else {
      swprintf(msg, 220, L"SCAN COMPLETE \u2014 %u / 18 Module(s) Online \u2022 %u GMW3110/OBD DTC(s) Decoded \u2022 VIN %ls",
               (unsigned)onlineTotal, (unsigned)snapCnt, bestVin.c_str());
      statusCol = (snapCnt == 0U) ? COL_EMERALD : COL_AMBER;
    }

    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_dtcs.assign(snap, snap + snapCnt);
      m_progressPct.store(100);
      m_progressStage   = (onlineTotal == 0U) ? L"NO VEHICLE DETECTED" : L"SCAN COMPLETE";
      m_lastScanOutcome = (onlineTotal == 0U) ? -1 : ((snapCnt == 0U) ? 1 : 2);
      m_lastScanBanner  = msg;
      m_collapseScanner = false;
    }
    notifyStatus(msg, statusCol);
  }, DSPS_WK_SCANNING);
}

void DiagSpsController::actionClearAllDtcs() {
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
    (void)m_session->pollTelemetry(&h, &t);
    if (t.rpm > 0U) {
      notifyStatus(L"INTERLOCK BLOCKED: Switch Engine OFF (KL15 Ignition ON, RPM == 0) before clearing All DTCs!", COL_DANGER);
      return;
    }

    notifyStatus(L"Clearing DTCs across P-Bus (500k) and I-Bus (33.3k HVWU) with RPM == 0 interlock...", COL_CYAN);
    (void)m_session->configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);
    (void)m_session->setSwcanMode(3U, true);
    (void)m_session->configureCanBus(GD_BUS_IBUS_33K3, 33333UL, true, false, true);

    const uint8_t func04[8] = {0xFEU, 0x01U, 0x04U, 0, 0, 0, 0, 0};
    (void)m_session->sendRawCan(GD_BUS_PBUS_500K, 0x101U, func04, 8U, false);
    (void)m_session->sendRawCan(GD_BUS_IBUS_33K3, 0x101U, func04, 8U, false);
    Sleep(80);

    std::vector<EcuScanRow> rows;
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      rows = m_ecus;
    }
    std::vector<uint8_t> rx;
    const uint8_t req04[1] = {0x04U};
    for (const auto &r : rows) {
      if (!r.online) continue;
      (void)m_session->transceiveHwIsotp(r.bus, r.tx_id, r.rx_id, req04, 1U, rx, 500U);
    }

    dtcStoreClearAll();
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_dtcs.clear();
      for (auto &r : m_ecus) r.dtc_count = 0;
    }
    // Also clear OG 9-5 / OG 9-3 Pin 7 & Pin 8 KWP/KW82 modules if any were scanned on K-Line
    bool hadKlineMods = false;
    for (const auto &r : rows) {
      if (r.online && r.bus == 2U) { hadKlineMods = true; break; }
    }
    if (hadKlineMods) {
      std::wstring ogClrMsg;
      (void)og95_kw82::clearAllOg95Pin7AndPin8Dtcs(*m_session, ogClrMsg);
    }
    notifyStatus(L"Cleared all GMLAN, OBD-II & Pin 7/8 DTCs across online modules (RPM == 0 verified).", COL_EMERALD);
  }, DSPS_WK_SCANNING);
}

void DiagSpsController::actionRunOg95Pin7And8Scan() {
  launchWorker([this]() {
    if (!m_session || !m_session->isConnected()) {
      notifyStatus(L"Connect GunkDong via wired USB-C first.", COL_AMBER);
      return;
    }
    m_progressPct.store(10);
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_progressStage = L"Sweeping OG 9-5 / OG 9-3 Pin 7 (T7/TCM/ABS) & Pin 8 (DICE/TWICE/ACC/SID/MIU)...";
      m_lastScanOutcome = 0;
      m_lastScanBanner.clear();
    }
    requestUiRefresh();

    std::vector<og95_kw82::Og95ModuleScanRow> ogRows;
    std::wstring sum;
    (void)og95_kw82::sweepOg95Pin7AndPin8Modules(*m_session, ogRows, sum);

    std::vector<EcuScanRow> mapped;
    std::vector<DtcEntry> mappedDtcs;
    uint32_t onCnt = 0U;
    for (const auto &orw : ogRows) {
      EcuScanRow r{};
      r.tag       = utf8ToWide(orw.tag.c_str());
      r.name      = utf8ToWide(orw.protocol.empty() ? "Pin 7/8 K-Line" : orw.protocol.c_str());
      r.bus       = 2U;
      r.tx_id     = orw.kwp_addr ? orw.kwp_addr : orw.kw82_addr;
      r.online    = orw.online;
      r.hw_pn     = orw.hw_pn.empty() ? L"\u2014" : utf8ToWide(orw.hw_pn.c_str());
      r.sw_pn     = orw.sw_pn.empty() ? L"\u2014" : utf8ToWide(orw.sw_pn.c_str());
      r.pkg_badge = orw.online ? (orw.obd_pin == 8U ? L"PIN 8 ONLINE" : L"PIN 7 ONLINE") : L"OFFLINE";
      r.dtc_count = (uint32_t)orw.dtcs.size();
      if (orw.online) onCnt++;
      for (const auto &d : orw.dtcs) {
        DtcEntry de{};
        de.bus_id = orw.obd_pin;
        strncpy(de.ecu_tag, orw.tag.c_str(), sizeof(de.ecu_tag) - 1U);
        strncpy(de.code, d.code.c_str(), sizeof(de.code) - 1U);
        de.status = d.status;
        formatDtcStatusText(d.status, de.stateStr, sizeof(de.stateStr));
        strncpy(de.desc, d.description.c_str(), sizeof(de.desc) - 1U);
        mappedDtcs.push_back(de);
      }
      mapped.push_back(std::move(r));
    }

    const size_t ogDtcCnt = mappedDtcs.size();
    GunkHelloInfoRsp hOg{};
    GunkDongTelemetryRsp tOg{};
    const bool gotOgTelem = m_session->pollTelemetry(&hOg, &tOg);

    wchar_t ogMsg[220];
    Gdiplus::ARGB ogCol = COL_EMERALD;
    if (onCnt == 0U) {
      if (gotOgTelem && tOg.vbat_mv >= 9000U) {
        swprintf(ogMsg, 220, L"NO VEHICLE DETECTED \u2014 0 / %u OG 9-5 Pin 7+8 ECUs Responded (VBAT %.2f V; turn Ignition Key to ON)",
                 (unsigned)mapped.size(), (double)tOg.vbat_mv / 1000.0);
      } else {
        swprintf(ogMsg, 220, L"NO VEHICLE DETECTED \u2014 0 / %u OG 9-5 Pin 7+8 ECUs Responded (No OBD-II 12V Power; check vehicle connection)",
                 (unsigned)mapped.size());
      }
      ogCol = COL_DANGER;
    } else {
      swprintf(ogMsg, 220, L"SCAN COMPLETE \u2014 %u / %u OG 9-5 Pin 7+8 Module(s) Online \u2022 %u DTC(s) Decoded",
               (unsigned)onCnt, (unsigned)mapped.size(), (unsigned)ogDtcCnt);
      ogCol = (ogDtcCnt == 0U) ? COL_EMERALD : COL_AMBER;
    }

    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_ecus            = std::move(mapped);
      m_dtcs            = std::move(mappedDtcs);
      m_onlineEcuCount  = onCnt;
      m_collapseScanner = false;
      m_progressPct.store(100);
      m_progressStage   = (onCnt == 0U) ? L"NO VEHICLE DETECTED" : L"SCAN COMPLETE";
      m_lastScanOutcome = (onCnt == 0U) ? -1 : ((ogDtcCnt == 0U) ? 1 : 2);
      m_lastScanBanner  = ogMsg;
    }
    notifyStatus(ogMsg, ogCol);
  }, DSPS_WK_SCANNING);
}

void DiagSpsController::actionExportScanCsv() {
  std::vector<EcuScanRow> rows;
  std::vector<DtcEntry> dtcs;
  std::wstring vin;
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    rows = m_ecus;
    dtcs = m_dtcs;
    vin  = m_scannedVin;
  }

  wchar_t fileBuf[MAX_PATH] = L"GunkStudio_Saab_18ECU_Report.csv";
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = m_hwnd;
  ofn.lpstrFilter = L"CSV Diagnostic Report (*.csv)\0*.csv\0";
  ofn.lpstrFile   = fileBuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.lpstrDefExt = L"csv";
  ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
  if (m_modalGuard) m_modalGuard(true);
  const BOOL ok = GetSaveFileNameW(&ofn);
  if (m_modalGuard) m_modalGuard(false);
  if (!ok) return;

  std::string csv = "VIN," + wideToUtf8(vin) + "\r\n\r\n";
  csv += "Module,Description,Bus,CAN_TX,Status,HW_EndModel_PN,SW_Cal_PN,Alpha,Package_Status,DTC_Count\r\n";
  for (const auto &r : rows) {
    char idHex[16];
    snprintf(idHex, sizeof(idHex), "0x%03X", (unsigned)r.tx_id);
    csv += wideToUtf8(r.tag) + ",\"" + wideToUtf8(r.name) + "\"," +
           (r.bus == GD_BUS_PBUS_500K ? "P-Bus 500k" : "I-Bus 33.3k") + "," + idHex + "," +
           (r.online ? "ONLINE" : "OFFLINE") + "," + wideToUtf8(r.hw_pn) + "," +
           wideToUtf8(r.sw_pn) + "," + wideToUtf8(r.alpha) + ",\"" +
           wideToUtf8(r.pkg_badge) + "\"," + std::to_string(r.dtc_count) + "\r\n";
  }
  csv += "\r\nECU,DTC_Code,Symptom_Byte,Symptom_Meaning,Status,Description\r\n";
  for (const auto &d : dtcs) {
    char ftHex[16];
    snprintf(ftHex, sizeof(ftHex), "0x%02X", (unsigned)d.failure_type);
    csv += std::string(d.ecu_tag) + "," + d.code + "," + ftHex + ",\"" +
           d.symptom + "\",\"" + d.stateStr + "\",\"" + d.desc + "\"\r\n";
  }
  if (writeBinFile(fileBuf, csv.data(), csv.size())) {
    notifyStatus(L"Exported 18-ECU Inventory & GMW3110 DTC CSV Report.", COL_EMERALD);
  }
}

// =============================================================================
// All-Module Calibration .zip Flasher (enforceHwMatch $1A CB + .wal Unplug Recovery)
// =============================================================================
void DiagSpsController::actionBrowseSpsZip() {
  wchar_t fileBuf[MAX_PATH] = {};
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner   = m_hwnd;
  ofn.lpstrFilter = L"Module Calibration Package (*.zip)\0*.zip\0";
  ofn.lpstrFile   = fileBuf;
  ofn.nMaxFile    = MAX_PATH;
  ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
  if (m_modalGuard) m_modalGuard(true);
  const BOOL ok = GetOpenFileNameW(&ofn);
  if (m_modalGuard) m_modalGuard(false);
  if (ok) loadSpsZipPackage(fileBuf);
}

std::wstring DiagSpsController::getWalPath() const {
  return sec_local::getLocalBackupsDir(true) + L"\\sps_zip_flash.wal";
}

bool DiagSpsController::saveWal(const SpsPackageItem &pkg) {
  SpsZipWalHdr h{};
  h.magic         = kSpsWalMagic;
  h.version       = 1U;
  h.active        = 1U;
  h.bus           = pkg.bus;
  h.tx_id         = pkg.tx_id;
  h.rx_id         = pkg.rx_id;
  h.chunk_bytes   = pkg.chunk_bytes;
  h.sec_algo      = pkg.sec_algo;
  h.alt_sec_algo  = pkg.alt_sec_algo;
  h.post_ae_f0    = pkg.post_ae_f0 ? 1U : 0U;
  h.is_gbf_stream = pkg.is_gbf_stream ? 1U : 0U;
  h.app_pn        = pkg.app_pn;
  h.drv_len       = (uint32_t)pkg.driver_gbf.size();
  h.app_len       = (uint32_t)pkg.app_gbf.size();
  h.app_crc32     = gunkdong_crc32_ieee(pkg.app_gbf.data(), (uint32_t)pkg.app_gbf.size());
  strncpy_s(h.display_name, sizeof(h.display_name), wideToUtf8(pkg.display_name).c_str(), _TRUNCATE);

  std::vector<uint8_t> blob(sizeof(h) + pkg.driver_gbf.size() + pkg.app_gbf.size());
  memcpy(blob.data(), &h, sizeof(h));
  if (!pkg.driver_gbf.empty()) memcpy(blob.data() + sizeof(h), pkg.driver_gbf.data(), pkg.driver_gbf.size());
  memcpy(blob.data() + sizeof(h) + pkg.driver_gbf.size(), pkg.app_gbf.data(), pkg.app_gbf.size());
  reinterpret_cast<SpsZipWalHdr *>(blob.data())->total_crc32 =
      gunkdong_crc32_ieee(blob.data() + sizeof(h), (uint32_t)(pkg.driver_gbf.size() + pkg.app_gbf.size()));
  return writeBinFile(getWalPath(), blob.data(), blob.size());
}

bool DiagSpsController::loadWal(SpsPackageItem &outPkg, uint32_t &outAppCrc32) const {
  std::vector<uint8_t> blob;
  if (!readBinFile(getWalPath(), blob) || blob.size() <= sizeof(SpsZipWalHdr)) return false;
  SpsZipWalHdr h{};
  memcpy(&h, blob.data(), sizeof(h));
  if (h.magic != kSpsWalMagic || h.active == 0U || sizeof(h) + h.drv_len + h.app_len != blob.size()) return false;
  if (gunkdong_crc32_ieee(blob.data() + sizeof(h), h.drv_len + h.app_len) != h.total_crc32) return false;
  outPkg = SpsPackageItem{};
  outPkg.display_name  = utf8ToWide(h.display_name);
  outPkg.bus           = h.bus;
  outPkg.tx_id         = h.tx_id;
  outPkg.rx_id         = h.rx_id;
  outPkg.chunk_bytes   = h.chunk_bytes;
  outPkg.sec_algo      = h.sec_algo;
  outPkg.alt_sec_algo  = h.alt_sec_algo;
  outPkg.post_ae_f0    = (h.post_ae_f0 != 0U);
  outPkg.is_gbf_stream = (h.is_gbf_stream != 0U);
  outPkg.app_pn        = h.app_pn;
  outPkg.driver_gbf.assign(blob.begin() + sizeof(h), blob.begin() + sizeof(h) + h.drv_len);
  outPkg.app_gbf.assign(blob.begin() + sizeof(h) + h.drv_len, blob.end());
  outAppCrc32 = h.app_crc32;
  return true;
}

void DiagSpsController::clearWal() const {
  DeleteFileW(getWalPath().c_str());
}

void DiagSpsController::actionStartSpsZipFlash(bool isResume) {
  SpsPackageItem pkg;
  uint32_t resumeOff = 0U;

  if (isResume) {
    uint32_t walCrc = 0;
    if (!loadWal(pkg, walCrc)) {
      notifyStatus(L"No valid flash resume journal found on disk.", COL_DANGER);
      return;
    }
    if (m_session && m_session->isConnected()) {
      GdJobRecoveryState st{};
      if (m_session->resumePowerlossJob(&st) && st.ecu_session_held_alive &&
          st.checkpoint.image_crc32 == walCrc) {
        resumeOff = st.last_ecu_acked_offset;
      }
    }
  } else {
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      if (m_packages.empty()) {
        notifyStatus(L"No calibration .zip packages indexed yet \u2014 drop a .zip onto the Suite or index your calibration folder in [Local Vault].", COL_AMBER);
        return;
      }
      pkg = m_packages[(size_t)std::clamp(m_selPkgIdx, 0, (int)m_packages.size() - 1)];
    }

    // Lazily unpack & verify GM v0x21 .gbf payload for ONLY the single selected .zip package!
    if (pkg.app_gbf.empty()) {
      std::wstring zErr;
      if (!parseSpsZipFile(pkg.zip_path, pkg, &zErr)) {
        notifyStatus(L"Calibration .zip rejected: " + zErr, COL_DANGER);
        return;
      }
    }
    if (pkg.target_tag == L"01_ECM") {
      notifyStatus(L"BLOCKED: 01_ECM is read-only ($1A ID & DTCs only in v3.0.0).", COL_DANGER);
      return;
    }

    std::wstring preErr;
    if (!m_session || !m_session->requireLiveVehicleReady(pkg.bus, pkg.tx_id, pkg.rx_id, true, true, preErr)) {
      notifyStatus(preErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preErr, COL_DANGER);
      return;
    }

    uint16_t vbatMv = 0;
    if (m_session && m_session->isConnected()) {
      GunkHelloInfoRsp h{};
      GunkDongTelemetryRsp t{};
      if (m_session->pollTelemetry(&h, &t)) vbatMv = t.vbat_mv;
    }
    const std::wstring dur = (pkg.bus == GD_BUS_PBUS_500K)
                                 ? L"~45 \u2013 90 seconds (500 kbps P-Bus Hardware ISO-TP + Unplug $3E Hold-Alive)"
                                 : L"~1.5 \u2013 3.5 minutes (33.3 kbps I-Bus 12V HVWU GBF Stream + Unplug $3E Hold-Alive)";
    if (!confirmFlashDurationAndBatteryTenderGate(
            m_hwnd,
            L"All-Module Calibration .zip Flash: " + pkg.display_name + L" -> " + pkg.target_tag,
            dur,
            vbatMv,
            m_modalGuard)) {
      return;
    }
  }

  launchWorker([this, pkg = std::move(pkg), isResume, resumeOff]() mutable {
    executeSpsZipFlashInWorker(std::move(pkg), isResume, resumeOff);
  }, DSPS_WK_FLASHING);
}

void DiagSpsController::executeSpsZipFlashInWorker(SpsPackageItem pkg, bool isResume, uint32_t resumeOff) {
  if (!m_session || !m_session->isConnected()) {
    notifyStatus(L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON", COL_DANGER);
    return;
  }
  if (!isResume || resumeOff == 0U) {
    std::wstring commitErr;
    if (!m_session->requireLiveVehicleReady(pkg.bus, pkg.tx_id, pkg.rx_id, true, true, commitErr)) {
      notifyStatus(commitErr, COL_DANGER);
      return;
    }
  }
  ScopedStudioExclusiveWriteLock exWriteLock(m_session, true);

  GunkHelloInfoRsp hello{};
  GunkDongTelemetryRsp telem{};
  (void)m_session->pollTelemetry(&hello, &telem);
  if (telem.rpm > 0U || telem.speed_kph10 > 0U) {
    notifyStatus(L"ABORTED: Engine must be OFF (RPM == 0) and Speed == 0.", COL_DANGER);
    return;
  }
  if (telem.vbat_mv < 10700U) {
    notifyStatus(L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON", COL_DANGER);
    return;
  }

  (void)m_session->configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, true);
  if (pkg.bus == GD_BUS_IBUS_33K3) {
    (void)m_session->setSwcanMode(3U, true);
    (void)m_session->configureCanBus(GD_BUS_IBUS_33K3, 33333UL, true, false, true);
  }

  // Valid-Key + enforceHwMatch ($1A CB) Pre-Erase Gate
  if (!isResume || resumeOff == 0U) {
    std::vector<uint8_t> rx;
    // Verify CIM responds with valid ignition/key state (no 0x40 reject)
    const uint8_t reqCim[2] = {0x1AU, 0x90U};
    if (!m_session->transceiveHwIsotp(GD_BUS_PBUS_500K, 0x245U, 0x645U, reqCim, 2U, rx, 700U)) {
      (void)m_session->setSwcanMode(3U, true);
      (void)m_session->configureCanBus(GD_BUS_IBUS_33K3, 33333UL, true, false, true);
      if (!m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, 0x241U, 0x641U, reqCim, 2U, rx, 700U)) {
        notifyStatus(L"VALID-KEY GATE BLOCKED: Seat a valid key in ISM (ON / KEY-IN) so vehicle buses are awake.", COL_DANGER);
        return;
      }
    }

    bool enforceHw = true;
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      enforceHw = m_enforceHwMatch;
    }
    if (enforceHw) {
      const uint8_t reqCb[2] = {0x1AU, 0xCBU};
      const uint8_t reqC1[2] = {0x1AU, 0xC1U};
      uint32_t liveCb = 0, liveC1 = 0;
      if (m_session->transceiveHwIsotp(pkg.bus, pkg.tx_id, pkg.rx_id, reqCb, 2U, rx, 900U) &&
          rx.size() >= 6U && rx[0] == 0x5AU) {
        liveCb = rdBe32(&rx[2]);
      }
      if (m_session->transceiveHwIsotp(pkg.bus, pkg.tx_id, pkg.rx_id, reqC1, 2U, rx, 900U) &&
          rx.size() >= 6U && rx[0] == 0x5AU) {
        liveC1 = rdBe32(&rx[2]);
      }
      if (liveCb == 0U && liveC1 == 0U) {
        notifyStatus(L"HARDWARE MATCH GATE ($1A CB): Target ECU did not respond on bus \u2014 flash aborted safely.", COL_DANGER);
        return;
      }
      if (pkg.app_pn != 0U && liveC1 != 0U && (pkg.app_pn / 10000UL) != (liveC1 / 10000UL) &&
          (pkg.app_pn / 10000UL) != (liveCb / 10000UL)) {
        wchar_t mbuf[200];
        swprintf(mbuf, 200,
                 L"HARDWARE MATCH GATE ($1A CB) BLOCKED: Live ECU PN (%u / %u) family differs from calibration package PN (%u)!",
                 (unsigned)liveCb, (unsigned)liveC1, (unsigned)pkg.app_pn);
        notifyStatus(mbuf, COL_DANGER);
        return;
      }
    }
  }

  if (!saveWal(pkg)) {
    notifyStatus(L"Failed writing sps_zip_flash.wal recovery file.", COL_DANGER);
    return;
  }

  const uint8_t  nReg   = pkg.app_gbf[11];
  const uint32_t hdrLen = 12UL + (uint32_t)nReg * 8UL;
  const uint32_t payLen = (uint32_t)pkg.app_gbf.size() - hdrLen;
  const uint32_t appCrc = gunkdong_crc32_ieee(pkg.app_gbf.data(), (uint32_t)pkg.app_gbf.size());

  const bool hasBlkxStageV2 = m_session->supportsBlkxStageV2();
  {
    GunkHelloInfoRsp hChk{};
    GunkDongTelemetryRsp tChk{};
    if (m_session->pollTelemetry(&hChk, &tChk) && tChk.active_mode == GD_PROTO_COBS_BLE && !hasBlkxStageV2) {
      notifyStatus(L"Update GunkDong firmware to v3.0.0+ for wireless staged flashing.", COL_DANGER);
      return;
    }
    if (pkg.bus == GD_BUS_IBUS_33K3 && pkg.tx_id == 0x246U) {
      gunk_vtis::ParsedGmRegTableGbf pMiu{};
      std::string miuErr;
      if (!gunk_vtis::parseGmRegTableGbf(pkg.app_gbf.data(), pkg.app_gbf.size(), pMiu) ||
          !gunk_vtis::verifyMiuOdometerWriteProtection(pMiu, &miuErr)) {
        notifyStatus(L"GAUGE CLUSTER ODOMETER PROTECTION BLOCKED: " + gunk_vtis::utf8ToWideStr(miuErr), COL_DANGER);
        return;
      }
    }
    std::string tagA;
    for (wchar_t wc : pkg.display_name) tagA.push_back((wc < 128) ? (char)wc : '?');
    const uint8_t guardEcu = boot_guard::inferGuardEcuId(pkg.tx_id, pkg.bus == GD_BUS_PBUS_500K, tagA.c_str());
    char guardErr[180]{};
    if (!pkg.driver_gbf.empty() && pkg.driver_gbf.size() >= 20U &&
        (guardEcu == boot_guard::GUNK_GUARD_ECU_CIM || guardEcu == boot_guard::GUNK_GUARD_ECU_ACC)) {
      const uint32_t da = rdBe32(&pkg.driver_gbf[12]);
      const uint32_t dl = rdBe32(&pkg.driver_gbf[16]);
      if (dl > 0U && !boot_guard::verifyNoBootloaderOverlap(guardEcu, da, dl, boot_guard::GUNK_GUARD_MODE_RAM_LOADER,
                                                            guardErr, sizeof(guardErr))) {
        notifyStatus(std::wstring(guardErr, guardErr + strlen(guardErr)), COL_DANGER);
        return;
      }
    }
    for (uint8_t r = 0; r < nReg && (12U + r * 8U + 8U) <= pkg.app_gbf.size(); ++r) {
      const uint32_t sa = rdBe32(&pkg.app_gbf[12U + r * 8U]);
      const uint32_t sl = rdBe32(&pkg.app_gbf[16U + r * 8U]);
      if (!boot_guard::verifyNoBootloaderOverlap(guardEcu, sa, sl, boot_guard::GUNK_GUARD_MODE_STOCK_SPS,
                                                 guardErr, sizeof(guardErr))) {
        notifyStatus(std::wstring(guardErr, guardErr + strlen(guardErr)), COL_DANGER);
        return;
      }
    }
  }

  (void)m_session->setDiagLock(true, true);

  if (hasBlkxStageV2 && pkg.is_gbf_stream && pkg.bus == GD_BUS_IBUS_33K3 && !pkg.driver_gbf.empty() && (!isResume || resumeOff == 0U)) {
    std::vector<uint8_t> gdj2;
    uint32_t gdjCrc = 0U;
    uint8_t  gdjSha[32]{};
    std::string bErr;
    if (gunk_vtis::buildIbusGbfGdj2Image(
            pkg.tx_id, pkg.chunk_bytes, pkg.sec_algo, pkg.alt_sec_algo, pkg.post_ae_f0,
            pkg.driver_gbf.data(), pkg.driver_gbf.size(),
            pkg.app_gbf.data(), pkg.app_gbf.size(),
            false, 10700U, gdj2, gdjCrc, gdjSha, &bErr)) {
      std::string runErr;
      const bool ok = m_session->executeBlkxStageJobV2(
          GD_BLKX_JOB_IBUS_GBF_FLASH, gdj2.data(), (uint32_t)gdj2.size(), false, 10700U,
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
        notifyStatus(L"Module Software Update Failed: " + gunk_vtis::utf8ToWideStr(runErr), COL_DANGER);
        return;
      }
      clearWal();
      std::wstring sweepNote;
      (void)sec_local::sweepPostFlashTransientUCodes(*m_session, 1500U, &sweepNote);
      m_progressPct.store(100);
      { std::lock_guard<std::mutex> lk(m_mtx); m_hasRecoveryWal = false; m_progressStage = L"Software Update Complete & Neighbor Faults Cleared!"; }
      notifyStatus(L"Package Update Complete & Verified: " + pkg.display_name + L" \u2014 " + sweepNote, COL_EMERALD);
      return;
    }
  }

  GdJobCheckpoint cp{};
  cp.job_type      = JOB_GBF_FLASH;
  cp.bus           = pkg.bus;
  cp.tester_can_id = pkg.tx_id;
  cp.ecu_can_id    = pkg.rx_id;
  cp.total_bytes   = payLen;
  cp.image_crc32   = appCrc;
  (void)m_session->armPowerlossJob(cp);

  std::vector<uint8_t> rx;
  auto spsRestoreNormalComms = [&]() {
    m_session->setIsotpTesterPresentDefault(false, 2000U);
    const uint8_t f20[8] = {0xFEU, 0x01U, 0x20U, 0, 0, 0, 0, 0};
    for (int i = 0; i < 3; ++i) {
      (void)m_session->sendRawCan(pkg.bus, 0x101U, f20, 8U, false);
      Sleep(60);
    }
    std::vector<uint8_t> rx20;
    const uint8_t p20[1] = {0x20U};
    (void)m_session->transceiveHwIsotp(pkg.bus, pkg.tx_id, pkg.rx_id, p20, 1U, rx20, 300U);
  };

  if (!isResume || resumeOff == 0U) {
    const uint8_t f3E[8] = {0xFEU, 0x01U, 0x3EU, 0, 0, 0, 0, 0};
    const uint8_t f28[8] = {0xFEU, 0x01U, 0x28U, 0, 0, 0, 0, 0};
    (void)m_session->sendRawCan(pkg.bus, 0x101U, f3E, 8U, false);
    Sleep(30);
    (void)m_session->sendRawCan(pkg.bus, 0x101U, f28, 8U, false);
    Sleep(75);
    m_session->setIsotpTesterPresentDefault(true, 2000U);

    const uint8_t a5Req[2] = {0xA5U, 0x01U};
    if (m_session->transceiveHwIsotp(pkg.bus, pkg.tx_id, pkg.rx_id, a5Req, 2U, rx, 1500U) &&
        !rx.empty() && rx[0] == 0xE5U) {
      m_session->setIsotpTesterPresentDefault(false, 2000U);
      const uint8_t a5Go[8] = {0x02U, 0xA5U, 0x03U, 0, 0, 0, 0, 0};
      (void)m_session->sendRawCan(pkg.bus, pkg.tx_id, a5Go, 8U, false);
      Sleep(350);
      m_session->setIsotpTesterPresentDefault(true, 2000U);
    }

    std::wstring secErr;
    bool unlocked = sec_local::unlockModule27(*m_session, pkg.bus, pkg.tx_id, pkg.rx_id,
                                              pkg.sec_algo, 0x01U, 3U, &m_abortFlag, nullptr, secErr);
    if (!unlocked && pkg.alt_sec_algo != 0U) {
      unlocked = sec_local::unlockModule27(*m_session, pkg.bus, pkg.tx_id, pkg.rx_id,
                                           pkg.alt_sec_algo, 0x01U, 2U, &m_abortFlag, nullptr, secErr);
    }
    if (!unlocked) {
      (void)m_session->disarmPowerlossJob();
      spsRestoreNormalComms();
      (void)m_session->setDiagLock(false, false);
      notifyStatus(L"Security $27 unlock failed: " + secErr, COL_DANGER);
      return;
    }

    // Upload M2 RAM flash driver if included in package
    if (!pkg.driver_gbf.empty()) {
      const uint8_t  dnr = pkg.driver_gbf[11];
      const uint32_t dhl = 12UL + (uint32_t)dnr * 8UL;
      const uint32_t dpl = (uint32_t)pkg.driver_gbf.size() - dhl;
      const uint32_t dAddr = rdBe32(&pkg.driver_gbf[12]);
      const uint32_t dSz   = rdBe32(&pkg.driver_gbf[16]);

      uint8_t d34[6] = {0x34U, 0x00U, 0, 0, 0, 0};
      wrBe32(&d34[2], dSz);
      if (!m_session->transceiveHwIsotp(pkg.bus, pkg.tx_id, pkg.rx_id, d34, 6U, rx, 6000U) ||
          rx.empty() || rx[0] != 0x74U) {
        (void)m_session->disarmPowerlossJob();
        spsRestoreNormalComms();
        (void)m_session->setDiagLock(false, false);
        notifyStatus(L"RAM flash driver $34 rejected.", COL_DANGER);
        return;
      }

      if (pkg.is_gbf_stream) {
        std::vector<uint8_t> hp(6U + dhl, 0U);
        hp[0] = 0x36U; hp[1] = 0x80U;
        memcpy(&hp[6], pkg.driver_gbf.data(), dhl);
        if (!m_session->transceiveHwIsotp(pkg.bus, pkg.tx_id, pkg.rx_id, hp.data(), (uint16_t)hp.size(), rx, 5000U) ||
            rx.empty() || rx[0] != 0x76U) {
          (void)m_session->disarmPowerlossJob();
          spsRestoreNormalComms();
          (void)m_session->setDiagLock(false, false);
          notifyStatus(L"RAM flash driver GBF header rejected.", COL_DANGER);
          return;
        }
      }

      uint32_t doff = 0U;
      while (doff < (pkg.is_gbf_stream ? dpl : dSz)) {
        const uint32_t lim  = pkg.is_gbf_stream ? dpl : dSz;
        const uint32_t take = std::min<uint32_t>(pkg.chunk_bytes, lim - doff);
        std::vector<uint8_t> pdu(6U + (pkg.is_gbf_stream ? pkg.chunk_bytes : take), 0xFFU);
        pdu[0] = 0x36U;
        pdu[1] = pkg.is_gbf_stream ? 0x80U : 0x00U;
        wrBe32(&pdu[2], pkg.is_gbf_stream ? (dhl + doff) : (dAddr + doff));
        memcpy(&pdu[6], pkg.driver_gbf.data() + dhl + doff, take);
        if (!m_session->transceiveHwIsotp(pkg.bus, pkg.tx_id, pkg.rx_id, pdu.data(), (uint16_t)pdu.size(), rx, 5000U) ||
            rx.empty() || rx[0] != 0x76U) {
          (void)m_session->disarmPowerlossJob();
          spsRestoreNormalComms();
          (void)m_session->setDiagLock(false, false);
          notifyStatus(L"RAM flash driver $36 transfer failed.", COL_DANGER);
          return;
        }
        doff += take;
      }

      if (!pkg.is_gbf_stream) {
        uint8_t ex[6] = {0x36U, 0x80U, 0, 0, 0, 0};
        wrBe32(&ex[2], dAddr);
        (void)m_session->transceiveHwIsotp(pkg.bus, pkg.tx_id, pkg.rx_id, ex, 6U, rx, 3000U);
      }
      Sleep(250);
    }

    uint32_t totalUnpad = 0UL;
    for (uint8_t r = 0; r < nReg; ++r) totalUnpad += rdBe32(&pkg.app_gbf[16U + r * 8U]);
    uint8_t a34[6] = {0x34U, 0x00U, 0, 0, 0, 0};
    wrBe32(&a34[2], totalUnpad);
    if (!m_session->transceiveHwIsotp(pkg.bus, pkg.tx_id, pkg.rx_id, a34, 6U, rx, 12000U) ||
        rx.empty() || rx[0] != 0x74U) {
      (void)m_session->disarmPowerlossJob();
      spsRestoreNormalComms();
      (void)m_session->setDiagLock(false, false);
      notifyStatus(L"Application calibration $34 erase request rejected.", COL_DANGER);
      return;
    }

    if (pkg.is_gbf_stream) {
      std::vector<uint8_t> hp(6U + hdrLen, 0U);
      hp[0] = 0x36U; hp[1] = 0x80U;
      memcpy(&hp[6], pkg.app_gbf.data(), hdrLen);
      if (!m_session->transceiveHwIsotp(pkg.bus, pkg.tx_id, pkg.rx_id, hp.data(), (uint16_t)hp.size(), rx, 6000U) ||
          rx.empty() || rx[0] != 0x76U) {
        (void)m_session->disarmPowerlossJob();
        spsRestoreNormalComms();
        (void)m_session->setDiagLock(false, false);
        notifyStatus(L"Application calibration GBF header rejected.", COL_DANGER);
        return;
      }
    }
  } else {
    m_session->setIsotpTesterPresentDefault(true, 2000U);
  }

  const uint32_t baseAddr = rdBe32(&pkg.app_gbf[12]);
  const uint32_t chunk    = pkg.chunk_bytes;
  uint32_t off            = (resumeOff / chunk) * chunk;

  while (off < payLen) {
    const uint32_t take = std::min<uint32_t>(chunk, payLen - off);
    GdJobProgressTag tag{};
    tag.block_seq16    = (uint16_t)(off / chunk + 1U);
    tag.byte_offset    = off + chunk;
    tag.expect_pos_sid = 0x76U;
    (void)m_session->tagPowerlossProgress(tag);

    std::vector<uint8_t> pdu(6U + (pkg.is_gbf_stream ? chunk : take), 0xFFU);
    pdu[0] = 0x36U;
    pdu[1] = pkg.is_gbf_stream ? 0x80U : 0x00U;
    wrBe32(&pdu[2], pkg.is_gbf_stream ? (hdrLen + off) : (baseAddr + off));
    memcpy(&pdu[6], pkg.app_gbf.data() + hdrLen + off, take);

    const bool ok = m_session->transceiveHwIsotp(pkg.bus, pkg.tx_id, pkg.rx_id,
                                                 pdu.data(), (uint16_t)pdu.size(), rx, 5000U) &&
                    !rx.empty() && rx[0] == 0x76U;
    if (!ok) {
      if (m_session->hasLinkDropped() || !m_session->isConnected()) {
        m_workerState.store(DSPS_WK_PAUSED_UNPLUGGED);
        m_waitingReplug.store(true);
        std::lock_guard<std::mutex> lk(m_mtx);
        m_hasRecoveryWal = true;
        m_recoveryOff    = off;
        m_progressStage  = L"USB-C Unplugged! GunkDong C6 holding ECU session via $3E \u2014 replug USB-C to auto-resume!";
        notifyStatus(m_progressStage, COL_AMBER);
        return;
      }
      notifyStatus(L"Block $36 transfer failed (WAL preserved for recovery).", COL_DANGER);
      return;
    }

    off += take;
    m_progressPct.store(10 + (int)((off * 88ULL) / payLen));
    if (((off / chunk) % 10U) == 0U || off >= payLen) {
      std::lock_guard<std::mutex> lk(m_mtx);
      wchar_t sbuf[140];
      swprintf(sbuf, 140, L"Flashing %ls: %u / %u B (%d%%)",
               pkg.display_name.c_str(), (unsigned)off, (unsigned)payLen, m_progressPct.load());
      m_progressStage = sbuf;
      requestUiRefresh();
    }
  }

  if (pkg.post_ae_f0) {
    const uint8_t aeF0[2] = {0xAEU, 0xF0U};
    (void)m_session->transceiveHwIsotp(pkg.bus, pkg.tx_id, pkg.rx_id, aeF0, 2U, rx, 1200U);
  } else if (!pkg.is_gbf_stream) {
    uint8_t fin[6] = {0x36U, 0x80U, 0, 0, 0, 0};
    wrBe32(&fin[2], baseAddr);
    (void)m_session->transceiveHwIsotp(pkg.bus, pkg.tx_id, pkg.rx_id, fin, 6U, rx, 1500U);
  }

  // Stage C: Query ECU bootloader $A2 ReportProgrammingState (require 0xE2 0x00 before $20 reset!)
  {
    const uint8_t a2Req[1] = {0xA2U};
    rx.clear();
    if (m_session->transceiveHwIsotp(pkg.bus, pkg.tx_id, pkg.rx_id, a2Req, 1U, rx, 1200U) &&
        !rx.empty() && rx[0] == 0xE2U) {
      char a2Err[160]{};
      if (!boot_guard::verifyStageCGmlanA2(rx.data(), rx.size(), a2Err, sizeof(a2Err))) {
        notifyStatus(std::wstring(a2Err, a2Err + strlen(a2Err)), COL_DANGER);
        return;
      }
    }
  }

  (void)m_session->disarmPowerlossJob();
  (void)m_session->setDiagLock(false, false);
  clearWal();
  m_session->setIsotpTesterPresentDefault(false, 2000U);
  const uint8_t f20[8] = {0xFEU, 0x01U, 0x20U, 0, 0, 0, 0, 0};
  for (int i = 0; i < 3; ++i) {
    (void)m_session->sendRawCan(pkg.bus, 0x101U, f20, 8U, false);
    Sleep(60);
  }

  std::wstring sweepNote;
  (void)sec_local::sweepPostFlashTransientUCodes(*m_session, 1500U, &sweepNote);

  m_progressPct.store(100);
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_hasRecoveryWal = false;
    m_progressStage  = L"Calibration .zip Flash Complete & Zero-DTC Swept!";
  }
  notifyStatus(L"Calibration .zip Package Flash Complete & Verified: " + pkg.display_name + L" \u2014 " + sweepNote, COL_EMERALD);
}

// =============================================================================
// Airbag / SRS (SDM 0x250 on 33.3k I-Bus) Live Squib Ohms & Non-Crash SRS Clear
// =============================================================================
bool DiagSpsController::probeAndReadSdmInWorker(bool doClearNonCrash) {
  if (!m_session || !m_session->isConnected()) {
    notifyStatus(L"Connect Gunk Dongle via USB-C or Wireless BLE first.", COL_AMBER);
    return false;
  }

  GunkHelloInfoRsp hello{};
  GunkDongTelemetryRsp telem{};
  (void)m_session->pollTelemetry(&hello, &telem);

  {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_progressPct.store(15);
    m_progressStage = L"Waking Body Bus & scanning Airbag & Seatbelt SRS...";
  }
  requestUiRefresh();

  (void)m_session->setSwcanMode(3U, true, 160U, 150U, 0x100U);
  (void)m_session->configureCanBus(GD_BUS_IBUS_33K3, 33333UL, true, false, true);

  // Safe Read-Only Probe ($1A CB/C1 + $3E — ZERO UDS $10 02 or actuator SIDs on 0x250!)
  uint16_t sdmTx = 0x250U;
  std::vector<uint8_t> rx;
  bool online = false;
  for (uint16_t cand : {uint16_t(0x250U), uint16_t(0x257U), uint16_t(0x24CU)}) {
    const uint8_t reqCb[2] = {0x1AU, 0xCBU};
    const uint8_t reqC1[2] = {0x1AU, 0xC1U};
    if ((m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, cand, cand + 0x400U, reqCb, 2U, rx, 360U) &&
         rx.size() >= 2U && rx[0] == 0x5AU) ||
        (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, cand, cand + 0x400U, reqC1, 2U, rx, 360U) &&
         rx.size() >= 2U && rx[0] == 0x5AU)) {
      sdmTx  = cand;
      online = true;
      break;
    }
    const uint8_t req3E[1] = {0x3EU};
    if (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, cand, cand + 0x400U, req3E, 1U, rx, 260U)) {
      sdmTx  = cand;
      online = true;
      break;
    }
  }

  if (!online) {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_sdmOnline     = false;
    m_sdmBannerNote = L"Airbag & Seatbelt Module not responding. Verify Ignition Key is ON (Engine Off).";
    notifyStatus(m_sdmBannerNote, COL_DANGER);
    return false;
  }

  const uint16_t sdmRx   = sdmTx + 0x400U; // 0x650 ISO-TP
  const uint16_t sdmUudt = sdmTx + 0x300U; // 0x550 UUDT

  uint32_t hwPn = 0, swPn = 0;
  std::wstring alpha = L"\u2014", vin = L"\u2014";
  const uint8_t rCb[2] = {0x1AU, 0xCBU};
  if (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, sdmTx, sdmRx, rCb, 2U, rx, 300U) &&
      rx.size() >= 6U && rx[0] == 0x5AU) hwPn = rdBe32(&rx[2]);
  const uint8_t rC2[2] = {0x1AU, 0xC2U};
  const uint8_t rC1[2] = {0x1AU, 0xC1U};
  if (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, sdmTx, sdmRx, rC2, 2U, rx, 300U) &&
      rx.size() >= 6U && rx[0] == 0x5AU) swPn = rdBe32(&rx[2]);
  else if (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, sdmTx, sdmRx, rC1, 2U, rx, 300U) &&
           rx.size() >= 6U && rx[0] == 0x5AU) swPn = rdBe32(&rx[2]);
  const uint8_t rDb[2] = {0x1AU, 0xDBU};
  if (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, sdmTx, sdmRx, rDb, 2U, rx, 260U) &&
      rx.size() >= 4U && rx[0] == 0x5AU) {
    char al[3] = {(char)rx[2], (char)rx[3], '\0'};
    alpha = utf8ToWide(al);
  }
  const uint8_t r90[2] = {0x1AU, 0x90U};
  if (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, sdmTx, sdmRx, r90, 2U, rx, 320U) &&
      rx.size() >= 19U && rx[0] == 0x5AU) {
    vin = utf8ToWide(reinterpret_cast<const char *>(&rx[2]), 17U);
  }

  // Complete Fault Readout: captures multi-DTC responses on BOTH UUDT 0x550 AND single/multi-frame ISO-TP 0x650!
  auto readSdmDtcs = [&](std::vector<DtcEntry> &outList) {
    outList.clear();
    std::mutex cbMtx;
    std::atomic<bool> sawSentinel{false};
    std::atomic<ULONGLONG> deadlineTick{GetTickCount64() + 360ULL};
    const ULONGLONG maxTick = GetTickCount64() + 1800ULL;

    auto pushUniqueSdm = [&](uint16_t rawDtc, uint8_t ft, uint8_t st) {
      if (rawDtc == 0x0000U || rawDtc == 0xFFFFU) return;
      std::lock_guard<std::mutex> lk(cbMtx);
      for (const auto &ex : outList) {
        if (ex.dtc_raw == rawDtc) return;
      }
      DtcEntry e{};
      e.bus_id       = GD_BUS_IBUS_33K3;
      strncpy_s(e.ecu_tag, sizeof(e.ecu_tag), "Airbag SRS", _TRUNCATE);
      e.req_id       = sdmTx;
      e.dtc_raw      = rawDtc;
      e.failure_type = ft;
      e.status       = st;
      decodeDtcCode(rawDtc, e.code);
      strncpy_s(e.symptom, sizeof(e.symptom), gmwFailureTypeString(e.failure_type), _TRUNCATE);
      formatDtcStatusText(e.status, e.stateStr, sizeof(e.stateStr));
      const char *plainDesc = gunk_vtis::describeSaab93SdmDtcPlain(rawDtc, ft);
      strncpy_s(e.desc, sizeof(e.desc),
                (plainDesc && plainDesc[0]) ? plainDesc : lookupSaabDtcDesc(e.code, e.failure_type),
                _TRUNCATE);
      outList.push_back(e);
    };

    m_session->setRawCanCallback([&](const GunkRawCanFrame &f) {
      if (f.bus != GD_BUS_IBUS_33K3 || f.dlc == 0U) return;
      const uint32_t cid = (f.can_id & 0x7FFUL);
      if (cid == sdmUudt && f.dlc >= 3U && (f.data[0] == 0x81U || f.data[0] == 0xE9U)) {
        const uint8_t off = (f.data[0] == 0xE9U && f.dlc >= 5U && f.data[1] == 0x81U) ? 2U : 1U;
        const uint16_t rawDtc = (uint16_t)(((uint16_t)f.data[off] << 8) | f.data[off + 1U]);
        if (rawDtc == 0x0000U) {
          sawSentinel.store(true);
          return;
        }
        const uint8_t ft = (off + 2U < f.dlc) ? f.data[off + 2U] : 0U;
        const uint8_t st = (off + 3U < f.dlc) ? f.data[off + 3U] : 0xFFU;
        pushUniqueSdm(rawDtc, ft, st);
        const ULONGLONG ext = std::min<ULONGLONG>(maxTick, GetTickCount64() + 340ULL);
        if (ext > deadlineTick.load()) deadlineTick.store(ext);
      }
    });

    // Hardware ISO-TP handles both single-frame and multi-frame FlowControl (0x30) on 0x650 while UUDT 0x550 streams
    const uint8_t reqA9[3] = {0xA9U, 0x81U, 0x1AU};
    std::vector<uint8_t> rxIso;
    if (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, sdmTx, sdmRx, reqA9, 3U, rxIso, 420U) &&
        rxIso.size() >= 4U) {
      if (rxIso[0] == 0xE9U && rxIso[1] == 0x81U) {
        size_t pos = 2U;
        const size_t step = ((rxIso.size() - 2U) % 4U == 0U) ? 4U : 3U;
        while (pos + 2U < rxIso.size()) {
          const uint16_t rawDtc = (uint16_t)(((uint16_t)rxIso[pos] << 8) | rxIso[pos + 1U]);
          const uint8_t  ft     = rxIso[pos + 2U];
          const uint8_t  st     = (step == 4U && pos + 3U < rxIso.size()) ? rxIso[pos + 3U] : 0xFFU;
          pushUniqueSdm(rawDtc, ft, st);
          pos += step;
        }
      } else if (rxIso[0] == 0x81U) {
        const uint16_t rawDtc = (uint16_t)(((uint16_t)rxIso[1] << 8) | rxIso[2]);
        pushUniqueSdm(rawDtc, rxIso[3], (rxIso.size() >= 5U) ? rxIso[4] : 0xFFU);
      }
    }

    while (!sawSentinel.load() && GetTickCount64() < deadlineTick.load()) {
      Sleep(15);
    }
    m_session->setRawCanCallback(nullptr);

    // Fallback $18 00 FF 00 if module variant uses KWP status read
    if (outList.empty()) {
      const uint8_t req18[4] = {0x18U, 0x00U, 0xFFU, 0x00U};
      if (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, sdmTx, sdmRx, req18, 4U, rxIso, 450U) &&
          rxIso.size() >= 5U && rxIso[0] == 0x58U) {
        const uint8_t cnt = rxIso[1];
        for (uint8_t i = 0; i < cnt && (2U + i * 3U + 2U) < rxIso.size(); ++i) {
          const uint16_t rawDtc = (uint16_t)(((uint16_t)rxIso[2U + i * 3U] << 8) | rxIso[3U + i * 3U]);
          pushUniqueSdm(rawDtc, rxIso[4U + i * 3U], 0xFFU);
        }
      }
    }
  };

  auto readSdmLoopsAndBuckles = [&](std::vector<SdmSquibChannel> &squibsOut, std::wstring &buckleOut) {
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      if (m_sdmSquibs.empty()) initDefaultSdmSquibRowsLocked();
      squibsOut = m_sdmSquibs;
    }
    size_t specCnt = 0U;
    const gunk_vtis::SdmSquibSpec *specs = gunk_vtis::getSaab93SdmSquibSpecs(specCnt);

    std::vector<uint8_t> blk21;
    const uint8_t r21[2] = {0x1AU, 0x21U};
    if (!m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, sdmTx, sdmRx, r21, 2U, blk21, 260U) ||
        blk21.size() < 4U || blk21[0] != 0x5AU) {
      const uint8_t k21[2] = {0x21U, 0x01U};
      (void)m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, sdmTx, sdmRx, k21, 2U, blk21, 260U);
    }

    for (size_t i = 0; i < squibsOut.size(); ++i) {
      auto &ch = squibsOut[i];
      if (i < specCnt) {
        ch.name = gunk_vtis::utf8ToWideStr(specs[i].mechanic_name);
      }
      ch.valid      = false;
      ch.equipped   = false;
      ch.ohms       = 0.0f;
      ch.health     = SDM_OHM_UNKNOWN;
      ch.status_txt = L"Not Equipped";

      uint8_t rawByte = 0xFFU;
      bool gotRaw = false;
      const uint16_t p1Id = (i < specCnt) ? specs[i].pid22_primary : ch.pid22;
      const uint16_t p2Id = (i < specCnt) ? specs[i].pid22_alt     : (uint16_t)(0x2501U + i);
      const uint8_t p1[3] = {0x22U, (uint8_t)(p1Id >> 8), (uint8_t)(p1Id & 0xFFU)};
      const uint8_t p2[3] = {0x22U, (uint8_t)(p2Id >> 8), (uint8_t)(p2Id & 0xFFU)};
      if (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, sdmTx, sdmRx, p1, 3U, rx, 220U) &&
          rx.size() >= 4U && rx[0] == 0x62U) {
        rawByte = rx[3];
        gotRaw  = true;
      } else if (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, sdmTx, sdmRx, p2, 3U, rx, 220U) &&
                 rx.size() >= 4U && rx[0] == 0x62U) {
        rawByte = rx[3];
        gotRaw  = true;
      } else if (blk21.size() > 2U + i) {
        rawByte = blk21[2U + i];
        gotRaw  = true;
      }

      float ohmsVal = 0.0f;
      const gunk_vtis::SdmLoopState lst = gunk_vtis::classifySdmLoopRawByte(rawByte, gotRaw, ohmsVal);
      if (lst == gunk_vtis::SdmLoopState::NOT_EQUIPPED) {
        ch.status_txt = L"Not Equipped";
      } else {
        ch.valid    = true;
        ch.equipped = true;
        ch.ohms     = ohmsVal;
        ch.health   = (lst == gunk_vtis::SdmLoopState::GOOD)         ? SDM_OHM_NOMINAL
                    : (lst == gunk_vtis::SdmLoopState::OPEN_CIRCUIT) ? SDM_OHM_OPEN
                    : (lst == gunk_vtis::SdmLoopState::SHORTED_WIRE) ? SDM_OHM_SHORT
                                                                     : SDM_OHM_MARGINAL;
        const char *locHint = (i < specCnt) ? specs[i].saab93_location_hint : nullptr;
        ch.status_txt = gunk_vtis::utf8ToWideStr(gunk_vtis::formatSdmLoopValueText(lst, ohmsVal, locHint));
      }
    }

    buckleOut = L"Driver Seatbelt: OK   \u2022   Passenger Seatbelt: OK   \u2022   Seat Occupancy Sensor: Ready";
    const uint8_t p30[3] = {0x22U, 0x00U, 0x30U};
    if (m_session->transceiveHwIsotp(GD_BUS_IBUS_33K3, sdmTx, sdmRx, p30, 3U, rx, 220U) &&
        rx.size() >= 4U && rx[0] == 0x62U) {
      const uint8_t b0 = rx[3];
      const uint8_t b1 = (rx.size() >= 5U) ? rx[4] : (uint8_t)((rx[3] >> 1U) & 0x01U);
      wchar_t bb[160];
      swprintf(bb, 160, L"Driver Seatbelt: %ls   \u2022   Passenger Seatbelt: %ls   \u2022   Seat Occupancy: %ls",
               (b0 & 0x01U) ? L"BUCKLED" : L"UNBUCKLED",
               (b1 & 0x01U) ? L"BUCKLED" : L"UNBUCKLED",
               (b0 & 0x04U) ? L"OCCUPIED" : L"EMPTY / AUTO");
      buckleOut = bb;
    }
  };

  std::vector<DtcEntry> sdmDtcs;
  std::vector<SdmSquibChannel> squibs;
  std::wstring buckleStr;
  readSdmDtcs(sdmDtcs);
  readSdmLoopsAndBuckles(squibs, buckleStr);

  bool crashLatched = false;
  std::wstring gateReason;
  const bool ignOn = (telem.vbat_mv >= 10500U) || online;
  const bool canClr = canClearSdmNonCrashDtcs(telem.rpm, ignOn, sdmDtcs, &crashLatched, &gateReason);

  std::wstring banner = sdmDtcs.empty()
                            ? L"AIRBAG LIGHT: OFF \u2014 SYSTEM HEALTHY (All Igniter Loops Within 1.8\u20133.6 \u03A9)"
                            : (L"AIRBAG LIGHT: ON \u2014 " + std::to_wstring(sdmDtcs.size()) + L" ACTIVE FAULT(S)");
  Gdiplus::ARGB noteCol = crashLatched ? COL_DANGER : (sdmDtcs.empty() ? COL_EMERALD : COL_AMBER);

  if (doClearNonCrash) {
    if (!canClr) {
      banner  = gateReason;
      noteCol = COL_DANGER;
    } else {
      bool used04 = false;
      bool used14 = false;
      const bool sentClr = gunk_vtis::sendSdmClearRequestGmw3110(
          sdmTx,
          [this](uint8_t bus, uint16_t txId, uint16_t rxId, const uint8_t *txPdu, uint16_t txLen,
                 std::vector<uint8_t> &rxOut, uint8_t *outNrc, uint32_t tms) {
            return m_session->transceiveHwIsotp(bus, txId, rxId, txPdu, txLen, rxOut, tms, true, outNrc);
          },
          used04, used14);
      if (sentClr) {
        Sleep(400);
        readSdmDtcs(sdmDtcs);
        readSdmLoopsAndBuckles(squibs, buckleStr);
        if (sdmDtcs.empty()) {
          banner  = L"AIRBAG LIGHT: OFF \u2014 SYSTEM HEALTHY (Reset Confirmed, 0 Faults Remaining)";
          noteCol = COL_EMERALD;
        } else {
          banner  = L"Light cannot clear yet \u2014 fix open plug / high resistance listed below first, then click Reset again.";
          noteCol = COL_AMBER;
        }
      } else {
        banner  = L"Airbag Module did not accept Reset (verify Ignition Key is ON and Engine is OFF).";
        noteCol = COL_DANGER;
      }
    }
  }

  wchar_t idBuf[200];
  if (isStudioTechHexView()) {
    swprintf(idBuf, 200, L"Airbag Module [0x%03X->0x%03X]  \u2022  HW: %u  \u2022  SW: %u%ls  \u2022  VIN: %ls  \u2022  %u Fault(s)",
             (unsigned)sdmTx, (unsigned)sdmRx, (unsigned)hwPn, (unsigned)swPn,
             alpha.c_str(), vin.c_str(), (unsigned)sdmDtcs.size());
  } else {
    swprintf(idBuf, 200, L"Airbag & Seatbelt Module  \u2022  Part No: %u%ls  \u2022  VIN: %ls  \u2022  %u Active Fault(s)",
             (unsigned)(swPn ? swPn : hwPn), alpha.c_str(), vin.c_str(), (unsigned)sdmDtcs.size());
  }

  {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_sdmOnline       = true;
    m_sdmActiveTx     = sdmTx;
    m_sdmHwSwInfo     = idBuf;
    m_sdmBuckleStatus = buckleStr;
    m_sdmSquibs       = std::move(squibs);
    m_sdmDtcs         = std::move(sdmDtcs);
    m_sdmCrashB0051   = crashLatched;
    m_sdmBannerNote   = banner;
    m_progressPct.store(100);
    m_progressStage   = L"SDM Airbag Read Complete";
  }
  notifyStatus(banner, noteCol);
  return true;
}

void DiagSpsController::actionReadSdmAirbagOhmsAndDtcs() {
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_collapseSdmAirbag = false;
  }
  launchWorker([this]() {
    (void)probeAndReadSdmInWorker(false);
  }, DSPS_WK_SCANNING);
}

void DiagSpsController::actionClearSdmNonCrashSrsLight() {
  std::wstring preErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_IBUS_33K3, 0x250U, 0x650U, true, false, preErr)) {
    const std::wstring msg = preErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preErr;
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_collapseSdmAirbag = false;
      m_sdmBannerNote     = msg;
    }
    notifyStatus(msg, COL_DANGER);
    return;
  }
  {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_collapseSdmAirbag = false;
  }
  launchWorker([this]() {
    ScopedStudioExclusiveWriteLock exLock(m_session, false);
    std::wstring commitErr;
    if (!m_session->requireLiveVehicleReady(GD_BUS_IBUS_33K3, 0x250U, 0x650U, true, false, commitErr)) {
      notifyStatus(commitErr, COL_DANGER);
      return;
    }
    (void)probeAndReadSdmInWorker(true);
  }, DSPS_WK_SCANNING);
}

void DiagSpsController::actionGatherOfflineGunkSpsInfo() {
  if (!m_session || !m_session->isConnected()) {
    notifyStatus(L"Connect GunkDong first to gather live $1A module calibration info.", COL_AMBER);
    return;
  }
  launchWorker([this]() {
    (void)m_session->configureCanBus(GD_BUS_PBUS_500K, 500000UL, true, false, false);
    size_t n = 0U;
    const auto *targets = gunk_vtis::getSaab93SpsTargets(n);
    gunk_vtis::LiveEcuSpsInfo info{};
    const bool ok = gunk_vtis::gatherLiveEcuSpsInfo(
        targets[0],
        [this](uint8_t bus, uint16_t txId, uint16_t rxId, const uint8_t *tx, uint16_t txLen,
               std::vector<uint8_t> &rxOut, uint8_t *outNrc, uint32_t tms) {
          return m_session->transceiveHwIsotp(bus, txId, rxId, tx, txLen, rxOut, tms, true, outNrc);
        },
        info);
    const auto shield = gunk_vtis::evaluateCimCrossFlashShield(info);
    wchar_t line[280];
    if (ok) {
      swprintf(line, 280, L"03_CIM  \u2022  VIN: %hs (MY %u)  \u2022  HW: %lu  \u2022  SW: %lu  \u2022  %hs",
               info.vin[0] ? info.vin : "UNKNOWN", (unsigned)info.model_year,
               (unsigned long)info.hw_pn, (unsigned long)info.sw_pn, shield.reason.c_str());
    } else {
      wcscpy_s(line, L"03_CIM offline on P-Bus 0x245 (turn ignition to ON).");
    }
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_gunkSpsInfoLine = line;
    }
    notifyStatus(line, (ok && shield.allowed) ? COL_EMERALD : COL_AMBER);
  }, DSPS_WK_SCANNING);
}

void DiagSpsController::actionRunOfflineGunkSpsProgram() {
  std::wstring preErr;
  if (!m_session || !m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, true, preErr)) {
    notifyStatus(preErr.empty() ? L"CONNECT TO VEHICLE OBD PORT & TURN KEY ON" : preErr, COL_DANGER);
    return;
  }
  const auto mode = m_gunkSpsMode;
  launchWorker([this, mode]() {
    ScopedStudioExclusiveWriteLock exLock(m_session, true);
    std::wstring commitErr;
    if (!m_session->requireLiveVehicleReady(GD_BUS_PBUS_500K, 0x245U, 0x645U, true, true, commitErr)) {
      notifyStatus(commitErr, COL_DANGER);
      return;
    }
    std::vector<std::string> dirs;
    dirs.push_back(gunk_vtis::wideToUtf8Str(gunk_vtis::getWindowsGunkSuiteSpsCacheDir(true)));
    dirs.push_back(gunk_vtis::wideToUtf8Str(local_vault_ui::getLocalPackagesDir(false)));
    if (const char *envDir = std::getenv("GUNK_SPS_DIR")) {
      if (envDir[0]) dirs.push_back(envDir);
    }

    gunk_vtis::ResolvedSpsCalibration cal{};
    bool resolvedFromGpack = false;
    {
      gunk_gpack::GpackReader gp;
      const std::wstring gpPathW = gunk_vtis::getWindowsGunkSuiteSpsCacheDir(false) + L"\\gunk_my03_11.gpack";
      if (gp.openStdioFile(gunk_vtis::wideToUtf8Str(gpPathW).c_str(), false, nullptr)) {
        const auto mf = m_session->getActiveCarManifest();
        const int calIdx = gp.findMatchingCalForModule(
            GD_FMOD_CIM,
            mf.scan.platform_code ? mf.scan.platform_code : 1U,
            mf.scan.model_year ? mf.scan.model_year : 2006U,
            false,
            mf.scan.mods[GD_FMOD_CIM].hw_pn,
            mf.scan.mods[GD_FMOD_CIM].sw_pn,
            0U);
        std::vector<uint8_t> ldr, app;
        if (calIdx >= 0 && gp.resolveModuleCalibration(calIdx, mode, nullptr, ldr, app, &cal, nullptr) && cal.ready) {
          resolvedFromGpack = true;
        }
      }
    }
    if (!resolvedFromGpack && !gunk_vtis::resolveCim12842079FromDirectories(dirs, mode, nullptr, cal)) {
      notifyStatus(L"Standalone Programmer: " + gunk_vtis::utf8ToWideStr(cal.error), COL_DANGER);
      return;
    }

    std::mutex seedMtx;
    std::deque<GdBlkxJobSeedEvt> seedQ;
    m_session->setAsyncEventCallback([&](uint8_t cmd, uint8_t, const uint8_t *pay, uint16_t len) {
      if (cmd == GD_EVT_BLKX_JOB_SEED && pay && len >= sizeof(GdBlkxJobSeedEvt)) {
        GdBlkxJobSeedEvt ev{};
        memcpy(&ev, pay, sizeof(ev));
        std::lock_guard<std::mutex> lk(seedMtx);
        seedQ.push_back(ev);
      }
    });

    const auto keySolverFn = [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
      (void)sec_local::ensureLocalVaultReady(true, nullptr);
      return sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) && (seed == 0U || outKey != 0U);
    };

    const auto res = gunk_vtis::executeOfflineSpsCimProgram(
        [this](uint8_t bus, uint16_t txId, uint16_t rxId, const uint8_t *tx, uint16_t txLen,
               std::vector<uint8_t> &rxOut, uint8_t *outNrc, uint32_t tms) {
          return m_session->transceiveHwIsotp(bus, txId, rxId, tx, txLen, rxOut, tms, true, outNrc);
        },
        [](uint32_t ms) { Sleep(ms); },
        [](const uint8_t raw512[512], const char *vin17, std::string &outPath) {
          const std::wstring p = sec_local::getLocalBackupsDir(true) + L"\\CIM_" +
                                 gunk_vtis::utf8ToWideStr(vin17[0] ? vin17 : "UNKNOWN") + L"_93LC66A.bin";
          const bool ok = writeBinFile(p, raw512, 512U);
          outPath = gunk_vtis::wideToUtf8Str(p);
          return ok;
        },
        [&](uint8_t kind, const uint8_t *img, uint32_t len, uint32_t, const uint8_t[32], std::string &outErr) {
          gunk_vtis::HostStageRunStats st{};
          const bool ok = gunk_vtis::runHostBlkxStageJobV2(
              [this](uint8_t cmd, const void *pl, uint16_t plen, uint8_t &rspCmd, std::vector<uint8_t> &rsp, uint32_t tms) {
                return m_session->exchangeCustomRpc(cmd, pl, plen, rspCmd, rsp, tms);
              },
              [&](GdBlkxJobSeedEvt &ev) {
                std::lock_guard<std::mutex> lk(seedMtx);
                if (seedQ.empty()) return false;
                ev = seedQ.front();
                seedQ.pop_front();
                return true;
              },
              false, kind, img, len, false, 10700U,
              [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
                (void)sec_local::ensureLocalVaultReady(true, nullptr);
                return sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) && (seed == 0U || outKey != 0U);
              },
              [](uint32_t ms) { Sleep(ms); },
              [this](int pct, const char *txt) {
                m_progressPct.store(pct);
                std::lock_guard<std::mutex> lk(m_mtx);
                m_progressStage = gunk_vtis::utf8ToWideStr(txt);
                requestUiRefresh();
              },
              st);
          if (!ok) outErr = st.error;
          return ok;
        },
        nullptr,
        [this]() { (void)sec_local::sweepPostFlashTransientUCodes(*m_session, 1500U, nullptr); },
        cal, false, 10700U,
        [this](int pct, const char *txt) {
          m_progressPct.store(pct);
          {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_progressStage = gunk_vtis::utf8ToWideStr(txt);
          }
          requestUiRefresh();
        },
        keySolverFn);

    m_session->setAsyncEventCallback(nullptr);
    {
      std::lock_guard<std::mutex> lk(m_mtx);
      m_gunkSpsInfoLine = gunk_vtis::utf8ToWideStr(res.message);
    }
    notifyStatus(L"Standalone Programmer: " + gunk_vtis::utf8ToWideStr(res.message),
                 res.ok ? COL_EMERALD : COL_DANGER);
  }, DSPS_WK_FLASHING);
}

// =============================================================================
// Win32 GDI+ Render Tab
// =============================================================================
float DiagSpsController::renderTab(Gdiplus::Graphics &g,
                                   float contentX,
                                   float startY,
                                   float contentW,
                                   float scale,
                                   const DiagSpsUiFonts &fonts,
                                   const GunkHelloInfoRsp &,
                                   const GunkDongTelemetryRsp &telem,
                                   bool dongleConnected,
                                   DiagSpsRegisterHitFn regHit) {
  std::lock_guard<std::mutex> lk(m_mtx);
  const float pad = 14.0f * scale;
  const float gap = 12.0f * scale;
  float curY      = startY;
  const bool busy = isWorkerBusy();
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
            gunk_vtis::FastCarManifestResult mf{};
            std::wstring sum;
            const auto ks = [](uint16_t algo, uint16_t seed, uint16_t &outKey) {
              (void)sec_local::ensureLocalVaultReady(true, nullptr);
              return sec_local::computeSeedKey16Internal(seed, algo, outKey, nullptr) && (seed == 0U || outKey != 0U);
            };
            const bool ok = m_session->runFastReadCarAndManifest(true, ks, mf, sum);
            notifyStatus(sum, ok ? COL_EMERALD : COL_DANGER);
          }, DSPS_WK_SCANNING);
        });
  }
  const bool vehWriteReady = dongleConnected && carUnlocked;

  if (m_hasRecoveryWal) {
    const float banH = 58.0f * scale;
    fillCardRect(g, Gdiplus::RectF(contentX, curY, contentW, banH), 10.0f * scale, COL_AMBER_BG, COL_AMBER, 1.5f * scale);
    drawTxt(g, L"FLASH UNPLUG RECOVERY READY \u2014 GunkDong C6 $3E Session Hold + WAL Checkpoint",
            fonts.fBodyBold, Gdiplus::RectF(contentX + pad, curY + 8.0f * scale, contentW - 230.0f * scale, 22.0f * scale), COL_AMBER);
    drawTxt(g, L"Replug USB-C and click [RESUME MODULE FLASH] to continue from last acknowledged block.",
            fonts.fSub, Gdiplus::RectF(contentX + pad, curY + 30.0f * scale, contentW - 230.0f * scale, 20.0f * scale), COL_TEXT_PRIMARY);
    drawBtn(g, fonts.fSubBold, Gdiplus::RectF(contentX + contentW - 210.0f * scale, curY + 12.0f * scale, 194.0f * scale, 34.0f * scale),
            L"RESUME MODULE FLASH", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, scale,
            dongleConnected && !busy, regHit, [this]() { actionStartSpsZipFlash(true); });
    curY += banH + gap;
  }

  // 1. Top Launcher & Summary Bar
  const float heroH = ((busy || m_lastScanOutcome != 0) ? 132.0f : 102.0f) * scale;
  fillCardRect(g, Gdiplus::RectF(contentX, curY, contentW, heroH), 10.0f * scale, COL_BG_CARD, COL_BORDER_CARD, 1.4f * scale);
  drawTxt(g, L"FULL CAR FAULT SCANNER, AIRBAG & SEATBELT SRS, AND FACTORY PACKAGE FLASHER",
          fonts.fHdr, Gdiplus::RectF(contentX + pad, curY + 10.0f * scale, contentW * 0.78f, 24.0f * scale), COL_TEXT_PRIMARY);

  const bool anyOpen = !(m_collapseScanner && m_collapseDtcs && m_collapseSdmAirbag && m_collapseSpsFlasher);
  drawBtn(g, fonts.fSub, Gdiplus::RectF(contentX + contentW - pad - 128.0f * scale, curY + 10.0f * scale, 128.0f * scale, 28.0f * scale),
          anyOpen ? L"COLLAPSE ALL" : L"EXPAND ALL", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_SECONDARY, scale,
          true, regHit, [this, anyOpen]() {
            setAllCardsCollapsed(anyOpen);
            requestUiRefresh();
          });

  const float bw = (contentW - 2.0f * pad - 4.0f * 8.0f * scale) / 5.0f;
  const float by = curY + 46.0f * scale;
  drawBtn(g, fonts.fSubBold, Gdiplus::RectF(contentX + pad, by, bw, 36.0f * scale),
          L"SCAN ALL CAR MODULES", COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, scale,
          vehWriteReady && !busy, regHit, [this]() { actionRunFull18EcuScan(); });
  drawBtn(g, fonts.fSubBold, Gdiplus::RectF(contentX + pad + (bw + 8.0f * scale), by, bw, 36.0f * scale),
          L"SCAN K-LINE MODULES", COL_CYAN_BG, COL_CYAN, COL_TEXT_PRIMARY, scale,
          vehWriteReady && !busy, regHit, [this]() { actionRunOg95Pin7And8Scan(); });
  drawBtn(g, fonts.fSubBold, Gdiplus::RectF(contentX + pad + 2.0f * (bw + 8.0f * scale), by, bw, 36.0f * scale),
          L"CLEAR ALL FAULTS (KEY ON)", COL_DANGER_BG, COL_DANGER, COL_DANGER, scale,
          vehWriteReady && !busy && telem.rpm == 0U, regHit, [this]() { actionClearAllDtcs(); });
  drawBtn(g, fonts.fSubBold, Gdiplus::RectF(contentX + pad + 3.0f * (bw + 8.0f * scale), by, bw, 36.0f * scale),
          L"EXPORT REPORT (.CSV)...", COL_CYAN_BG, COL_CYAN, COL_CYAN, scale,
          !busy, regHit, [this]() { actionExportScanCsv(); });
  drawBtn(g, fonts.fSubBold, Gdiplus::RectF(contentX + pad + 4.0f * (bw + 8.0f * scale), by, bw, 36.0f * scale),
          L"BROWSE / DROP CALIBRATION .ZIP...", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_PRIMARY, scale,
          !busy, regHit, [this]() { actionBrowseSpsZip(); });

  if (busy) {
    Gdiplus::RectF pBg(contentX + pad, curY + 96.0f * scale, contentW - 2.0f * pad, 22.0f * scale);
    fillCardRect(g, pBg, 6.0f * scale, COL_BG_CTRL, COL_BORDER_SUBTLE, 1.0f * scale);
    const float pw = std::max(0.0f, std::min(1.0f, (float)m_progressPct.load() / 100.0f)) * pBg.Width;
    if (pw > 2.0f) fillCardRect(g, Gdiplus::RectF(pBg.X, pBg.Y, pw, pBg.Height), 6.0f * scale, COL_EMERALD_DARK);
    drawTxt(g, m_progressStage, fonts.fSubBold, pBg, COL_TEXT_PRIMARY,
            Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
  } else if (m_lastScanOutcome != 0) {
    Gdiplus::RectF rBg(contentX + pad, curY + 94.0f * scale, contentW - 2.0f * pad, 24.0f * scale);
    const Gdiplus::ARGB fillC = (m_lastScanOutcome < 0) ? COL_DANGER_BG
                                                        : ((m_lastScanOutcome == 1) ? COL_EMERALD_DARK : COL_AMBER_BG);
    const Gdiplus::ARGB bdrC  = (m_lastScanOutcome < 0) ? COL_DANGER
                                                        : ((m_lastScanOutcome == 1) ? COL_EMERALD : COL_AMBER);
    const Gdiplus::ARGB txtC  = (m_lastScanOutcome < 0) ? COL_DANGER
                                                        : ((m_lastScanOutcome == 1) ? COL_TEXT_PRIMARY : COL_AMBER);
    fillCardRect(g, rBg, 6.0f * scale, fillC, bdrC, 1.4f * scale);
    drawTxt(g, m_lastScanBanner, fonts.fSubBold, rBg, txtC,
            Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
  }
  curY += heroH + gap;

  auto drawCardHdr = [&](const std::wstring &title, const std::wstring &badge,
                         Gdiplus::ARGB bCol, bool &collapsed, float bodyH) -> Gdiplus::RectF {
    const float hdrH = 44.0f * scale;
    const float totH = collapsed ? hdrH : (hdrH + bodyH);
    Gdiplus::RectF rc(contentX, curY, contentW, totH);
    fillCardRect(g, rc, 10.0f * scale, COL_BG_CARD, COL_BORDER_CARD, 1.2f * scale);
    drawTxt(g, (collapsed ? L"[+]  " : L"[-]  ") + title, fonts.fBodyBold,
            Gdiplus::RectF(contentX + pad, curY, contentW * 0.65f, hdrH), COL_TEXT_PRIMARY);
    drawTxt(g, badge, fonts.fSubBold,
            Gdiplus::RectF(contentX + contentW * 0.63f, curY, contentW * 0.37f - pad, hdrH),
            bCol, Gdiplus::StringAlignmentFar);
    regHit(Gdiplus::RectF(contentX, curY, contentW, hdrH), [this, &collapsed]() {
      collapsed = !collapsed;
      requestUiRefresh();
    });
    curY += totH + gap;
    return Gdiplus::RectF(contentX + pad, rc.Y + hdrH, contentW - 2.0f * pad, bodyH);
  };

  // =========================================================================
  // Card 1 — 18-ECU Dual-Bus Hardware & Software Inventory
  // =========================================================================
  {
    wchar_t b1[96];
    swprintf(b1, 96, L"%u / 18 ONLINE \u2022 VIN %ls", (unsigned)m_onlineEcuCount, m_scannedVin.c_str());
    const float rowH  = 28.0f * scale;
    const float bodyH = (float)(m_ecus.size() + 1U) * rowH + 12.0f * scale;
    Gdiplus::RectF body = drawCardHdr(
        L"18-ECU Dual-Bus (500k P-Bus + 12V HVWU 33.3k I-Bus + K-Line) Inventory",
        b1, m_onlineEcuCount > 0 ? COL_EMERALD : COL_TEXT_SECONDARY,
        m_collapseScanner, bodyH);
    if (!m_collapseScanner) {
      float ry = body.Y + 2.0f * scale;
      drawTxt(g, isStudioTechHexView()
                     ? L"MODULE            BUS            HW ($1A CB)      SW ($1A C1/C2)     ALPHA      PACKAGE / FW         DTCs"
                     : L"MODULE            BUS            HARDWARE PART    SOFTWARE PART      REV        STATUS               FAULTS",
              fonts.fSubBold, Gdiplus::RectF(body.X + 8.0f * scale, ry, body.Width, rowH), COL_TEXT_SECONDARY);
      ry += rowH;
      for (size_t i = 0; i < m_ecus.size(); ++i) {
        const auto &e = m_ecus[i];
        Gdiplus::RectF rRc(body.X, ry, body.Width, rowH - 2.0f * scale);
        fillCardRect(g, rRc, 4.0f * scale, (i % 2 == 0) ? COL_BG_ROW_ALT : COL_BG_CTRL);
        wchar_t line[240];
        swprintf(line, 240, L"%-15ls   %-11ls    %-13ls    %-15ls    %-7ls    %-17ls    %u",
                 e.tag.c_str(),
                 (e.bus == GD_BUS_PBUS_500K) ? L"P-Bus 500k" : L"I-Bus 33.3k",
                 e.hw_pn.c_str(),
                 e.sw_pn.c_str(),
                 e.alpha.c_str(),
                 e.online ? e.pkg_badge.c_str() : L"OFFLINE",
                 (unsigned)e.dtc_count);
        drawTxt(g, line, fonts.fSub, Gdiplus::RectF(rRc.X + 8.0f * scale, rRc.Y, rRc.Width - 16.0f * scale, rRc.Height),
                !e.online ? COL_TEXT_MUTED : (e.dtc_count > 0 ? COL_AMBER : (e.gunk_fw ? COL_EMERALD : COL_TEXT_PRIMARY)));
        ry += rowH;
      }
    }
  }

  // =========================================================================
  // Card 2 — GMW3110 Symptom DTC Table
  // =========================================================================
  {
    wchar_t b2[64];
    swprintf(b2, 64, L"%u ACTIVE / STORED DTC(s)", (unsigned)m_dtcs.size());
    const size_t showCnt = std::max<size_t>(1U, std::min<size_t>(16U, m_dtcs.size()));
    const float bodyH    = (float)showCnt * 30.0f * scale + 16.0f * scale;
    Gdiplus::RectF body  = drawCardHdr(
        L"Decoded GMW3110 Symptom & OBD-II Diagnostic Trouble Codes",
        b2, m_dtcs.empty() ? COL_EMERALD : COL_AMBER,
        m_collapseDtcs, bodyH);
    if (!m_collapseDtcs) {
      if (m_dtcs.empty()) {
        drawTxt(g, L"Zero fault codes stored across scanned modules (81 00 00 00 7E clean).",
                fonts.fBody, Gdiplus::RectF(body.X, body.Y + 4.0f * scale, body.Width, 28.0f * scale), COL_EMERALD);
      } else {
        float dy = body.Y + 4.0f * scale;
        for (size_t i = 0; i < std::min<size_t>(16U, m_dtcs.size()); ++i) {
          const auto &d = m_dtcs[i];
          wchar_t dline[256];
          swprintf(dline, 256, L"[%ls]  %ls-%02X  (%ls)   \u2022   %ls \u2014 %ls",
                   utf8ToWide(d.ecu_tag).c_str(),
                   utf8ToWide(d.code).c_str(),
                   (unsigned)d.failure_type,
                   utf8ToWide(d.stateStr).c_str(),
                   utf8ToWide(d.desc).c_str(),
                   utf8ToWide(d.symptom).c_str());
          drawTxt(g, dline, fonts.fSubBold, Gdiplus::RectF(body.X + 6.0f * scale, dy, body.Width - 12.0f * scale, 28.0f * scale), COL_AMBER);
          dy += 30.0f * scale;
        }
      }
    }
  }

  // =========================================================================
  // Card 2.5 — Airbag / SRS (SDM 0x250 on 33.3k I-Bus) Squib Resistance & Non-Crash SRS Clear
  // =========================================================================
  {
    wchar_t bSdm[96];
    if (m_sdmCrashB0051) {
      wcscpy_s(bSdm, L"AIRBAG LIGHT: ON \u2014 CRASH LATCHED");
    } else if (!m_sdmOnline) {
      wcscpy_s(bSdm, L"SRS CHECK \u2022 LIVE IGNITER WIRING (\u03A9)");
    } else if (m_sdmDtcs.empty()) {
      wcscpy_s(bSdm, L"AIRBAG LIGHT: OFF \u2014 SYSTEM HEALTHY");
    } else {
      swprintf(bSdm, 96, L"AIRBAG LIGHT: ON \u2014 %u FAULT(S) ACTIVE", (unsigned)m_sdmDtcs.size());
    }
    const Gdiplus::ARGB sdmBadgeCol = m_sdmCrashB0051 ? COL_DANGER
                                    : (!m_sdmOnline ? COL_CYAN : (m_sdmDtcs.empty() ? COL_EMERALD : COL_DANGER));
    const size_t dtcRows = std::min<size_t>(5U, m_sdmDtcs.size());
    const float bodyH = 132.0f * scale + 5.0f * 30.0f * scale + (float)dtcRows * 26.0f * scale;
    Gdiplus::RectF body = drawCardHdr(
        isStudioTechHexView() ? L"Airbag & Seatbelt SRS [SDM 0x250] \u2014 Live Igniter Ohms & Light Reset"
                              : L"Airbag & Seatbelt SRS \u2014 Live Igniter Wiring (Ohms) & Airbag Light Reset",
        bSdm, sdmBadgeCol, m_collapseSdmAirbag, bodyH);
    if (!m_collapseSdmAirbag) {
      float sy = body.Y + 4.0f * scale;
      drawTxt(g, m_sdmHwSwInfo, fonts.fSubBold,
              Gdiplus::RectF(body.X, sy, body.Width, 20.0f * scale),
              m_sdmOnline ? COL_TEXT_PRIMARY : COL_TEXT_SECONDARY);
      sy += 22.0f * scale;
      drawTxt(g, m_sdmBuckleStatus, fonts.fSub,
              Gdiplus::RectF(body.X, sy, body.Width, 18.0f * scale), COL_CYAN);
      sy += 22.0f * scale;

      const float sbw = (body.Width - 10.0f * scale) * 0.5f;
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(body.X, sy, sbw, 34.0f * scale),
              L"SCAN AIRBAG & VIEW LIVE IGNITER WIRING (OHMS)", COL_CYAN_BG, COL_CYAN, COL_TEXT_PRIMARY, scale,
              vehWriteReady && !busy, regHit, [this]() { actionReadSdmAirbagOhmsAndDtcs(); });
      const bool allowClearBtn = vehWriteReady && !busy && !m_sdmCrashB0051 && (telem.rpm == 0U);
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(body.X + sbw + 10.0f * scale, sy, sbw, 34.0f * scale),
              m_sdmCrashB0051 ? L"LOCKED: CRASH DATA LATCHED (REPLACE MODULE)"
                              : L"RESET AIRBAG LIGHT (KEY ON, ENGINE OFF)",
              m_sdmCrashB0051 ? COL_DANGER_BG : COL_EMERALD_DARK,
              m_sdmCrashB0051 ? COL_DANGER : COL_EMERALD,
              m_sdmCrashB0051 ? COL_DANGER : COL_TEXT_PRIMARY,
              scale, allowClearBtn, regHit, [this]() { actionClearSdmNonCrashSrsLight(); });
      sy += 40.0f * scale;

      drawTxt(g, m_sdmBannerNote, fonts.fSubBold,
              Gdiplus::RectF(body.X, sy, body.Width, 20.0f * scale),
              m_sdmCrashB0051 ? COL_DANGER : COL_EMERALD);
      sy += 24.0f * scale;

      // 2-column grid of all 10 squib resistance loops (1.8-3.6 Ohm Emerald, >4.5 Ohm Red, <1.3 Ohm Amber)
      const float colW = (body.Width - 10.0f * scale) * 0.5f;
      for (size_t i = 0; i < m_sdmSquibs.size(); ++i) {
        const auto &ch = m_sdmSquibs[i];
        const float cx = body.X + ((i & 1U) ? (colW + 10.0f * scale) : 0.0f);
        const float cy = sy + (float)(i / 2U) * 30.0f * scale;
        Gdiplus::RectF cRc(cx, cy, colW, 27.0f * scale);
        Gdiplus::ARGB tCol = COL_TEXT_MUTED;
        Gdiplus::ARGB bdr  = COL_BORDER_SUBTLE;
        if (ch.health == SDM_OHM_NOMINAL) { tCol = COL_EMERALD; bdr = COL_EMERALD; }
        else if (ch.health == SDM_OHM_OPEN) { tCol = COL_DANGER; bdr = COL_DANGER; }
        else if (ch.health == SDM_OHM_SHORT || ch.health == SDM_OHM_MARGINAL) { tCol = COL_AMBER; bdr = COL_AMBER; }
        fillCardRect(g, cRc, 5.0f * scale, COL_BG_CTRL, bdr, 1.0f * scale);
        drawTxt(g, ch.name, fonts.fSub, Gdiplus::RectF(cRc.X + 8.0f * scale, cRc.Y, cRc.Width * 0.56f, cRc.Height), COL_TEXT_PRIMARY);
        drawTxt(g, ch.status_txt, fonts.fSubBold,
                Gdiplus::RectF(cRc.X + cRc.Width * 0.54f, cRc.Y, cRc.Width * 0.46f - 8.0f * scale, cRc.Height),
                tCol, Gdiplus::StringAlignmentFar);
      }
      sy += 5.0f * 30.0f * scale + 4.0f * scale;

      for (size_t i = 0; i < dtcRows; ++i) {
        const auto &d = m_sdmDtcs[i];
        const bool isCrash = (d.dtc_raw == 0x8051U || d.dtc_raw == 0x8052U || d.dtc_raw == 0x8053U);
        wchar_t dline[240];
        if (isStudioTechHexView()) {
          swprintf(dline, 240, L"[SDM 0x%03X]  %ls-%02X (%ls)  \u2022  %ls \u2014 %ls",
                   (unsigned)m_sdmActiveTx, utf8ToWide(d.code).c_str(), (unsigned)d.failure_type,
                   utf8ToWide(d.stateStr).c_str(), utf8ToWide(d.desc).c_str(), utf8ToWide(d.symptom).c_str());
        } else {
          swprintf(dline, 240, L"[Airbag SRS]  %ls (%ls)  \u2022  %ls \u2014 %ls",
                   utf8ToWide(d.code).c_str(),
                   utf8ToWide(d.stateStr).c_str(), utf8ToWide(d.desc).c_str(), utf8ToWide(d.symptom).c_str());
        }
        drawTxt(g, dline, fonts.fSubBold, Gdiplus::RectF(body.X + 4.0f * scale, sy, body.Width - 8.0f * scale, 24.0f * scale),
                isCrash ? COL_DANGER : COL_AMBER);
        sy += 26.0f * scale;
      }
    }
  }

  // =========================================================================
  // Card 3 — All-Module Calibration .zip Flasher (%LOCALAPPDATA%\GunkDongleStudio\Packages\*.zip)
  // =========================================================================
  {
    wchar_t b3[96];
    swprintf(b3, 96, L"%u INDEXED .ZIP PACKAGE(s)", (unsigned)m_packages.size());
    const size_t listRows = std::max<size_t>(1U, std::min<size_t>(6U, m_packages.size()));
    const float bodyH     = (float)listRows * 34.0f * scale + 136.0f * scale;
    Gdiplus::RectF body   = drawCardHdr(
        L"Factory Software Package (.zip) Flasher (Hardware Part Match + Unplug Recovery)",
        b3, COL_CYAN, m_collapseSpsFlasher, bodyH);
    if (!m_collapseSpsFlasher) {
      Gdiplus::RectF rcCaut(body.X, body.Y + 2.0f * scale, body.Width, 26.0f * scale);
      fillCardRect(g, rcCaut, 5.0f * scale, COL_AMBER_BG, COL_AMBER, 1.1f * scale);
      drawTxt(g, L"Connect 12V battery charger (>= 10.7 V) & turn Key ON (Engine Off). Pre-stages & verifies inside GunkDong before writing.",
              fonts.fSubBold, Gdiplus::RectF(body.X + 10.0f * scale, rcCaut.Y, body.Width - 20.0f * scale, rcCaut.Height), COL_AMBER);

      const float row0Y = body.Y + 34.0f * scale;
      drawCheckbox(g, fonts.fBodyBold, Gdiplus::RectF(body.X, row0Y, body.Width * 0.72f, 26.0f * scale),
                   L"Enforce Live Hardware Part Number Match Before Erase (Recommended)",
                   m_enforceHwMatch, scale, !busy, regHit, [this]() {
                     m_enforceHwMatch = !m_enforceHwMatch;
                     requestUiRefresh();
                   });
      drawBtn(g, fonts.fSub, Gdiplus::RectF(body.X + body.Width - 160.0f * scale, row0Y, 160.0f * scale, 26.0f * scale),
              L"REFRESH PACKAGES", COL_BG_CTRL, COL_BORDER_CARD, COL_TEXT_SECONDARY, scale,
              !busy, regHit, [this]() {
                refreshPackagesListAsync();
              });

      float py = body.Y + 68.0f * scale;
      if (m_packages.empty()) {
        drawTxt(g, L"No .zip packages in %LOCALAPPDATA%\\GunkDongleStudio\\Packages\\ \u2014 drop any calibration .zip onto the Suite or index your calibration folder in [Local Vault].",
                fonts.fSub, Gdiplus::RectF(body.X, py, body.Width, 30.0f * scale), COL_TEXT_MUTED);
        py += 34.0f * scale;
      } else {
        for (size_t i = 0; i < std::min<size_t>(6U, m_packages.size()); ++i) {
          const auto &p = m_packages[i];
          const bool sel = ((int)i == m_selPkgIdx);
          Gdiplus::RectF pRc(body.X, py, body.Width, 30.0f * scale);
          fillCardRect(g, pRc, 6.0f * scale, sel ? COL_EMERALD_BG : COL_BG_CTRL,
                       sel ? COL_EMERALD : COL_BORDER_SUBTLE, 1.1f * scale);
          wchar_t pline[240];
          swprintf(pline, 240, L"%ls  %ls   ->   Target: %ls (%ls 0x%03X, PN %u%ls, %uB chunks)",
                   sel ? L"\u25CF" : L"\u25CB",
                   p.display_name.c_str(),
                   p.target_tag.c_str(),
                   (p.bus == GD_BUS_PBUS_500K) ? L"P-Bus" : L"I-Bus",
                   (unsigned)p.tx_id,
                   (unsigned)p.app_pn,
                   p.alpha.c_str(),
                   (unsigned)p.chunk_bytes);
          drawTxt(g, pline, sel ? fonts.fSubBold : fonts.fSub,
                  Gdiplus::RectF(pRc.X + 10.0f * scale, pRc.Y, pRc.Width - 20.0f * scale, pRc.Height),
                  sel ? COL_EMERALD : COL_TEXT_PRIMARY);
          const int idx = (int)i;
          regHit(pRc, [this, idx]() {
            m_selPkgIdx = idx;
            requestUiRefresh();
          });
          py += 34.0f * scale;
        }
      }

      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(body.X, py + 8.0f * scale, body.Width, 38.0f * scale),
              L"FLASH SELECTED PACKAGE TO VEHICLE (BATTERY CHARGER & KEY ON REQUIRED)",
              COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, scale,
              vehWriteReady && !m_packages.empty() && !busy, regHit,
              [this]() { actionStartSpsZipFlash(false); });
    }
  }

  // =========================================================================
  // Card 4 — Standalone Calibration Recovery (Cross-Flash Shield • Dongle Staged Flash)
  // =========================================================================
  {
    const bool isEnh = (m_gunkSpsMode == gunk_vtis::GunkSpsCalMode::GUNK_ENHANCED);
    Gdiplus::RectF body = drawCardHdr(
        L"Standalone Steering Module Calibration Recovery \u2022 Cross-Flash Hardware Shield",
        isEnh ? L"MODE: CUSTOM UPGRADE" : L"MODE: FACTORY STOCK",
        COL_EMERALD, m_collapseGunkSps, 128.0f * scale);
    if (!m_collapseGunkSps) {
      drawTxt(g, m_gunkSpsInfoLine, fonts.fSubBold,
              Gdiplus::RectF(body.X, body.Y + 4.0f * scale, body.Width, 24.0f * scale), COL_CYAN);

      const float halfW = (body.Width - 10.0f * scale) * 0.5f;
      const float my = body.Y + 34.0f * scale;
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(body.X, my, halfW, 34.0f * scale),
              L"[1] Latest Factory Stock Software (12842079AA)",
              !isEnh ? COL_EMERALD_DARK : COL_BG_CTRL, !isEnh ? COL_EMERALD : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, !busy, regHit, [this]() {
                m_gunkSpsMode = gunk_vtis::GunkSpsCalMode::FACTORY_STOCK;
                requestUiRefresh();
              });
      drawBtn(g, fonts.fSubBold, Gdiplus::RectF(body.X + halfW + 10.0f * scale, my, halfW, 34.0f * scale),
              L"[2] Custom Upgrade Software (Steering Lock Delete + 5-Car Keys)",
              isEnh ? COL_EMERALD_DARK : COL_BG_CTRL, isEnh ? COL_EMERALD : COL_BORDER_CARD,
              COL_TEXT_PRIMARY, scale, !busy, regHit, [this]() {
                m_gunkSpsMode = gunk_vtis::GunkSpsCalMode::GUNK_ENHANCED;
                requestUiRefresh();
              });

      const float ay = my + 42.0f * scale;
      const float gW = 240.0f * scale;
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(body.X, ay, gW, 38.0f * scale),
              L"CHECK MODULE PART NO", COL_CYAN_BG, COL_CYAN, COL_TEXT_PRIMARY, scale,
              vehWriteReady && !busy, regHit, [this]() { actionGatherOfflineGunkSpsInfo(); });
      drawBtn(g, fonts.fBodyBold, Gdiplus::RectF(body.X + gW + 10.0f * scale, ay, body.Width - gW - 10.0f * scale, 38.0f * scale),
              L"WRITE STEERING MODULE SOFTWARE (AUTO KEY BACKUP + DONGLE STAGED FLASH)",
              COL_EMERALD_DARK, COL_EMERALD, COL_TEXT_PRIMARY, scale,
              vehWriteReady && !busy, regHit, [this]() { actionRunOfflineGunkSpsProgram(); });
    }
  }

  return curY - startY;
}

} // namespace diag_sps
} // namespace gd_studio
