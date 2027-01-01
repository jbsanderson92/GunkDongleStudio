/*
 * ============================================================================
 *  Gunk68K(TM) v3.0.0 - Standalone Windows 68EC020 / MC68332 Card Emulator
 *  Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 *  SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 * ============================================================================
 *  Compiled directly from the shared gunk68k_vm_core + vault_originals\ engine
 *  used live inside GunkDongleSuite_9440.exe:
 *    - Smart First-Launch Flow (%LOCALAPPDATA%\GunkSuite\vault_originals\)
 *    - Immediate 32 MB card auto-boot (POST -> Welcome Screen, 0 READ CAR lock)
 *    - Zero-Dongle Virtual Dual-CAN Co-Processor + Live USB-C / WinRT BLE Hot-Attach
 * ============================================================================
 */
#include "gunk68k_res.h"
#include "gunk68k_vm_core.h"
#include "gunk_virtual_tis.h"
#include "gunk_workspace_prep.h"
#include "studio_backend.h"
#include "studio_ownerdraw_ui.h"
#include "studio_theme_v246.h"
#include "studio_winrt_ble.h"

#include <dwmapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <windowsx.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

struct StandaloneApp {
  HWND                                  hwnd       = nullptr;
  HICON                                 hIconBig   = nullptr;
  HICON                                 hIconSmall = nullptr;
  float                                 scale      = 1.0f;
  float                                 mouseX     = -100.0f;
  float                                 mouseY     = -100.0f;
  std::wstring                          reqPort;
  bool                                  wantBleMode = false;
  gd_studio::DongleSession              session;
  std::vector<gunk68k_vm::PanelHitBox>  hits;
  std::atomic<bool>                     stopHotPlug{false};
  std::atomic<bool>                     manualConnectReq{false};
  std::atomic<bool>                     connectingNow{false};
  HANDLE                                hWakeHotPlug = nullptr;
  std::thread                           hotPlugThread;
} g_ui;

bool tryConnectDongleOnce(bool userClicked) {
  if (g_ui.stopHotPlug.load()) return false;
  if (g_ui.session.isConnected()) return true;
  bool expected = false;
  if (!g_ui.connectingNow.compare_exchange_strong(expected, true)) return false;
  struct BusyReset {
    ~BusyReset() { g_ui.connectingNow.store(false); }
  } busyGuard;

  if (g_ui.wantBleMode) {
    uint64_t btAddr = 0ULL;
    if (!g_ui.reqPort.empty() && _wcsicmp(g_ui.reqPort.c_str(), L"AUTO") != 0) {
      std::wstring mac = g_ui.reqPort;
      if (_wcsnicmp(mac.c_str(), L"BLE:", 4) == 0) mac = mac.substr(4U);
      (void)gd_studio::winrt_ble::parseBleMacAddressW(mac, btAddr);
    }
    std::wstring bleErr;
    if (g_ui.session.connectBle(btAddr, &bleErr)) {
      gunk68k_vm::attachLiveDongleSession(&g_ui.session);
      gunk68k_vm::postOverlayToast(L"Hot-Attached to GunkDong over Windows Bluetooth LE!", 3500.0);
      return true;
    }
    if (userClicked) {
      gunk68k_vm::postOverlayToast(L"Bluetooth LE: " + (bleErr.empty() ? L"No GunkDong advertisement nearby." : bleErr));
    }
    return false;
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
    gunk68k_vm::attachLiveDongleSession(&g_ui.session);
    gunk68k_vm::postOverlayToast(L"Hot-Attached to GunkDong on " + chosenPort + L" (USB-C)!", 3500.0);
    return true;
  }

  if (g_ui.reqPort.empty()) {
    std::wstring bleErr;
    if (g_ui.session.connectBle(0ULL, &bleErr)) {
      gunk68k_vm::attachLiveDongleSession(&g_ui.session);
      gunk68k_vm::postOverlayToast(L"Hot-Attached to GunkDong over Windows Bluetooth LE!", 3500.0);
      return true;
    }
    if (userClicked && !bleErr.empty()) {
      gunk68k_vm::postOverlayToast(bleErr, 4200.0);
    }
  } else if (userClicked) {
    gunk68k_vm::postOverlayToast(L"GunkDong not found on " + g_ui.reqPort + L" \u2014 check USB-C or close other host apps.", 4000.0);
  }
  return false;
}

void hotPlugWatcherLoop() {
  while (!g_ui.stopHotPlug.load()) {
    const bool manual = g_ui.manualConnectReq.exchange(false);
    if (!g_ui.session.isConnected()) {
      (void)tryConnectDongleOnce(manual);
    }
    if (g_ui.stopHotPlug.load()) break;
    if (g_ui.hWakeHotPlug) {
      WaitForSingleObject(g_ui.hWakeHotPlug, 2500U);
    } else {
      for (int i = 0; i < 25 && !g_ui.stopHotPlug.load(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
      }
    }
  }
}

LRESULT CALLBACK Gunk68kWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_CREATE:
      SetTimer(hwnd, 1, 16, nullptr); // Smooth 60 Hz VFD & HUD refresh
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
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
        gunk68k_vm::renderInteractivePanel(
            g, Gdiplus::RectF(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h)),
            g_ui.scale, g_ui.mouseX, g_ui.mouseY,
            /*embeddedInSuite=*/false,
            nullptr,
            []() {
              if (g_ui.session.isConnected()) {
                gunk68k_vm::attachLiveDongleSession(nullptr);
                g_ui.session.disconnect();
                gunk68k_vm::postOverlayToast(L"Disconnected from GunkDong (Virtual Bus Interface active offline).");
              } else {
                g_ui.wantBleMode = false;
                g_ui.reqPort.clear();
                g_ui.manualConnectReq.store(true);
                if (g_ui.hWakeHotPlug) SetEvent(g_ui.hWakeHotPlug);
                gunk68k_vm::postOverlayToast(L"Scanning for GunkDong (USB-C / Windows Bluetooth LE)...", 2400.0);
              }
            },
            g_ui.hits);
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

    case WM_KEYDOWN:
      if (gunk68k_vm::handleWin32KeyDown(wp)) {
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
      }
      break;

    case WM_DESTROY:
      KillTimer(hwnd, 1);
      g_ui.stopHotPlug.store(true);
      if (g_ui.hWakeHotPlug) SetEvent(g_ui.hWakeHotPlug);
      gunk68k_vm::attachLiveDongleSession(nullptr);
      g_ui.session.disconnect();
      if (g_ui.hotPlugThread.joinable()) g_ui.hotPlugThread.join();
      if (g_ui.hWakeHotPlug) {
        CloseHandle(g_ui.hWakeHotPlug);
        g_ui.hWakeHotPlug = nullptr;
      }
      gunk68k_vm::stopInteractiveWorkerThread();
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

void writeStdoutLine(const std::string &s) {
  HANDLE hStd = GetStdHandle(STD_OUTPUT_HANDLE);
  if (hStd && hStd != INVALID_HANDLE_VALUE) {
    DWORD wr = 0;
    WriteFile(hStd, s.data(), static_cast<DWORD>(s.size()), &wr, nullptr);
  } else {
    std::fputs(s.c_str(), stdout);
    std::fflush(stdout);
  }
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nCmdShow) {
  int argc = 0;
  LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  bool wantSelfTest      = false;
  bool wantVerifyWsGate  = false;
  bool wantHeadlessProof = false;
  std::wstring verifyWsRootArg;
  std::wstring importCardArg;
  std::wstring importEpromArg;
  std::wstring proofWelcomePng;
  std::wstring proofMenuPng;

  if (argv) {
    for (int i = 1; i < argc; ++i) {
      if (_wcsicmp(argv[i], L"--selftest") == 0) {
        wantSelfTest = true;
      } else if (_wcsicmp(argv[i], L"--verify-workspace-gate") == 0) {
        wantVerifyWsGate = true;
        if (i + 1 < argc && argv[i + 1][0] != L'-') verifyWsRootArg = argv[++i];
      } else if (_wcsicmp(argv[i], L"--headless-boot-proof") == 0) {
        wantHeadlessProof = true;
        if (i + 1 < argc && argv[i + 1][0] != L'-') proofWelcomePng = argv[++i];
        if (i + 1 < argc && argv[i + 1][0] != L'-') proofMenuPng    = argv[++i];
      } else if (_wcsicmp(argv[i], L"--port") == 0 && (i + 1 < argc)) {
        g_ui.reqPort = argv[++i];
      } else if (_wcsicmp(argv[i], L"--ble") == 0) {
        g_ui.wantBleMode = true;
        if (i + 1 < argc && argv[i + 1][0] != L'-') g_ui.reqPort = argv[++i];
      } else if (_wcsicmp(argv[i], L"--card") == 0 && (i + 1 < argc)) {
        importCardArg = argv[++i];
      } else if (_wcsicmp(argv[i], L"--eprom") == 0 && (i + 1 < argc)) {
        importEpromArg = argv[++i];
      }
    }
    LocalFree(argv);
  }

  if (wantSelfTest) {
    return gunk68k_vm::runSyntheticOfflineSelfTestConsole();
  }
  if (wantVerifyWsGate) {
    const auto rep = gd_studio::workspace_prep::verifyGunk68kWorkspaceReady(verifyWsRootArg);
    const std::string line = rep.ready
        ? ("[WS_GATE_READY] cals=" + std::to_string(rep.gpack_cal_count) + " gpack_sha=" + rep.gpack_sha256 + "\n")
        : ("[WS_GATE_BLOCKED] " + gd_studio::wideToUtf8(rep.missing_reason) + "\n");
    writeStdoutLine(line);
    return rep.ready ? 0 : 3;
  }

  Gdiplus::GdiplusStartupInput gsi;
  ULONG_PTR gdiToken = 0;
  Gdiplus::GdiplusStartup(&gdiToken, &gsi, nullptr);

  if (wantHeadlessProof) {
    std::wstring initBanner;
    bool freshAuto = false;
    (void)gd_studio::workspace_prep::runSmartFirstLaunchVaultFlow(
        nullptr, 1.0f, false, false, &initBanner, &freshAuto);
    const auto pr = gunk68k_vm::runHeadlessRealCardBootProof(proofWelcomePng, proofMenuPng);
    char hdr[640];
    std::snprintf(hdr, sizeof(hdr),
                  "[GUNK68K_BOOT_PROOF] boot_ok=%d post_seen=%d welcome=%d enter_adv=%d coproc=%d "
                  "zero_dongle_ok=%d restore_ok=%d vault_sps_ok=%d cyc=%llu pc=0x%06lX "
                  "sed_wr=%lu u2c=%lu c2u=%lu can_tx=%lu px_welcome=%lu px_menu=%lu\n",
                  pr.boot_ok ? 1 : 0, pr.post_seen ? 1 : 0, pr.welcome_reached ? 1 : 0,
                  pr.advanced_after_enter ? 1 : 0, pr.candi_handshake_active ? 1 : 0,
                  pr.zero_dongle_tx_handled ? 1 : 0, pr.restore_backup_ok ? 1 : 0,
                  pr.sps_cal_from_vault_ok ? 1 : 0,
                  static_cast<unsigned long long>(pr.cycles_executed),
                  static_cast<unsigned long>(pr.final_pc),
                  static_cast<unsigned long>(pr.sed_writes),
                  static_cast<unsigned long>(pr.u2c_frames),
                  static_cast<unsigned long>(pr.c2u_bytes),
                  static_cast<unsigned long>(pr.can_tx_attempts),
                  static_cast<unsigned long>(pr.lit_pixels_welcome),
                  static_cast<unsigned long>(pr.lit_pixels_after_enter));
    writeStdoutLine(hdr);
    if (!pr.welcome_screen_ascii.empty()) {
      writeStdoutLine("--- WELCOME SCREEN ---\n" + pr.welcome_screen_ascii);
    }
    if (!pr.post_enter_screen_ascii.empty()) {
      writeStdoutLine("--- AFTER ENTER ---\n" + pr.post_enter_screen_ascii);
    }
    if (!pr.post_comm_screen_ascii.empty()) {
      writeStdoutLine("--- ZERO-DONGLE BUS CHECK ---\n" + pr.post_comm_screen_ascii);
    }
    if (!pr.error.empty()) {
      writeStdoutLine("[BOOT_PROOF_ERR] " + pr.error + "\n");
    }
    Gdiplus::GdiplusShutdown(gdiToken);
    return pr.boot_ok ? 0 : 1;
  }

  SetProcessDPIAware();
  gd_studio::theme_v246::loadPersistedStudioTheme();

  HDC hdcScreen = GetDC(nullptr);
  const int dpi = hdcScreen ? GetDeviceCaps(hdcScreen, LOGPIXELSX) : 96;
  if (hdcScreen) ReleaseDC(nullptr, hdcScreen);
  g_ui.scale = static_cast<float>(dpi) / 96.0f;

  // Smart First-Launch Flow: Fast Path (<8ms) -> Silent Auto-Scan & Backup -> AMOLED Import Dialog
  std::wstring firstLaunchToast;
  bool didFreshImport = false;
  if (!gd_studio::workspace_prep::runSmartFirstLaunchVaultFlow(
          nullptr, g_ui.scale, true, false, &firstLaunchToast, &didFreshImport)) {
    MessageBoxW(
        nullptr,
        L"Gunk68K requires a 32 MB (33,554,432-byte) PCMCIA card image and a 256 KB (262,144-byte) "
        L"MC68332 boot flash file to start.\n\n"
        L"Re-open Gunk68K or Gunk Dongle Suite and pick your 32 MB card .bin and 256 KB boot .bin "
        L"in the First-Time File Import dialog (calibrations and security tables are optional for offline card browsing).",
        L"Gunk68K \u2014 Card & Boot ROM Required",
        MB_OK | MB_ICONINFORMATION);
    Gdiplus::GdiplusShutdown(gdiToken);
    return 2;
  }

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
  wc.lpszClassName = L"Gunk68KWorkstationWnd";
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

  std::wstring bootMsg;
  if (!gunk68k_vm::bootWorkingCardFromVault(&bootMsg, importCardArg, importEpromArg)) {
    MessageBoxW(g_ui.hwnd,
                bootMsg.empty() ? L"Could not load 32 MB virtual card or 256 KB boot flash." : bootMsg.c_str(),
                L"Gunk68K \u2014 Boot Error",
                MB_OK | MB_ICONWARNING);
  }
  const auto wsNow = gd_studio::workspace_prep::getCachedGunk68kWorkspaceAudit(true);
  if (didFreshImport && !firstLaunchToast.empty()) {
    gunk68k_vm::postOverlayToast(firstLaunchToast, 5500.0);
  } else if (wsNow.card_only_mode) {
    gunk68k_vm::postOverlayToast(
        L"Card-only couch-boot active \u2014 import calibrations & security in Suite Settings before ECU programming.",
        5000.0);
  }
  gunk68k_vm::startInteractiveWorkerThread();
  g_ui.hWakeHotPlug  = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  g_ui.hotPlugThread = std::thread(hotPlugWatcherLoop);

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
