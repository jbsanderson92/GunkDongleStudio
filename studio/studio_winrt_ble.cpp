/*
 * GunkDongleStudio(TM) & Gunk68K(TM) v3.0.0 - Native Windows 10/11 WinRT BLE Transport
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include "studio_winrt_ble.h"

#include <windows.h>
#include <objbase.h>
#include <roapi.h>
#include <winstring.h>
#include <robuffer.h>
#include <windows.foundation.h>
#include <windows.Foundation.Collections.h>
#include <windows.storage.streams.h>
#include <windows.devices.bluetooth.h>
#include <windows.devices.bluetooth.advertisement.h>
#include <windows.devices.bluetooth.genericattributeprofile.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cwctype>
#include <map>
#include <mutex>
#include <thread>

namespace gd_studio {
namespace winrt_ble {

namespace {

// 6E400001-B5A3-F393-E0A9-E50E24DCCA9E (GunkDong Native COBS GATT Service)
static const GUID kGuidGdCobsSvc = {
    0x6E400001UL, 0xB5A3U, 0xF393U, {0xE0U, 0xA9U, 0xE5U, 0x0EU, 0x24U, 0xDCU, 0xCAU, 0x9EU}};
// 6E400002-B5A3-F393-E0A9-E50E24DCCA9E (Host -> Dongle Write / WriteWithoutResponse)
static const GUID kGuidGdCobsRx = {
    0x6E400002UL, 0xB5A3U, 0xF393U, {0xE0U, 0xA9U, 0xE5U, 0x0EU, 0x24U, 0xDCU, 0xCAU, 0x9EU}};
// 6E400003-B5A3-F393-E0A9-E50E24DCCA9E (Dongle -> Host Notify)
static const GUID kGuidGdCobsTx = {
    0x6E400003UL, 0xB5A3U, 0xF393U, {0xE0U, 0xA9U, 0xE5U, 0x0EU, 0x24U, 0xDCU, 0xCAU, 0x9EU}};

// Free-threaded COM Agile marker so WinRT callbacks invoke directly on MTA without proxy marshaling
static const GUID kIidAgileObject = {
    0x94EA2B94UL, 0xE9CCU, 0x49E0U, {0xC0U, 0xFFU, 0xEEU, 0x64U, 0xCAU, 0x8FU, 0x5BU, 0x90U}};
static const GUID kIidBufferByteAccess = {
    0x905A0FEFUL, 0xBC53U, 0x11DFU, {0x8CU, 0x49U, 0x00U, 0x1EU, 0x4FU, 0xC6U, 0x86U, 0xDAU}};
static const GUID kIidBluetoothLEDevice3 = {
    0xAEE9E493UL, 0x44ACU, 0x40DCU, {0xAFU, 0x33U, 0xB2U, 0xC1U, 0x3CU, 0x01U, 0xCAU, 0x46U}};

// Frozen Windows 10 UniversalApiContract 4.0 ABI for Windows.Devices.Bluetooth.IBluetoothLEDevice3
// (Slot 6 = get_DeviceAccessInformation, Slot 7 = RequestAccessAsync, Slots 8..11 = GetGattServices*Async)
MIDL_INTERFACE("aee9e493-44ac-40dc-af33-b2c13c01ca46")
IGdBluetoothLEDevice3Abi : public IInspectable {
  virtual HRESULT STDMETHODCALLTYPE get_DeviceAccessInformation(IInspectable **value) = 0;
  virtual HRESULT STDMETHODCALLTYPE RequestAccessAsync(IInspectable **operation) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetGattServicesAsync(
      __FIAsyncOperation_1_Windows__CDevices__CBluetooth__CGenericAttributeProfile__CGattDeviceServicesResult **operation) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetGattServicesWithCacheModeAsync(
      ABI::Windows::Devices::Bluetooth::BluetoothCacheMode cacheMode,
      __FIAsyncOperation_1_Windows__CDevices__CBluetooth__CGenericAttributeProfile__CGattDeviceServicesResult **operation) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetGattServicesForUuidAsync(
      GUID serviceUuid,
      __FIAsyncOperation_1_Windows__CDevices__CBluetooth__CGenericAttributeProfile__CGattDeviceServicesResult **operation) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetGattServicesForUuidWithCacheModeAsync(
      GUID serviceUuid,
      ABI::Windows::Devices::Bluetooth::BluetoothCacheMode cacheMode,
      __FIAsyncOperation_1_Windows__CDevices__CBluetooth__CGenericAttributeProfile__CGattDeviceServicesResult **operation) = 0;
};

inline double bleQpcNowMs() {
  static LARGE_INTEGER s_freq{};
  if (s_freq.QuadPart == 0) QueryPerformanceFrequency(&s_freq);
  LARGE_INTEGER now{};
  QueryPerformanceCounter(&now);
  return static_cast<double>(now.QuadPart) * 1000.0 / static_cast<double>(s_freq.QuadPart);
}

// Dynamic combase.dll loader so executable runs gracefully on any Windows build
struct CombaseApi {
  HMODULE hMod = nullptr;
  HRESULT(WINAPI *pRoInitialize)(RO_INIT_TYPE)                                  = nullptr;
  void(WINAPI *pRoUninitialize)()                                               = nullptr;
  HRESULT(WINAPI *pRoActivateInstance)(HSTRING, IInspectable **)                = nullptr;
  HRESULT(WINAPI *pRoGetActivationFactory)(HSTRING, REFIID, void **)            = nullptr;
  HRESULT(WINAPI *pWindowsCreateString)(PCNZWCH, UINT32, HSTRING *)             = nullptr;
  HRESULT(WINAPI *pWindowsDeleteString)(HSTRING)                                = nullptr;
  PCWSTR(WINAPI *pWindowsGetStringRawBuffer)(HSTRING, UINT32 *)                 = nullptr;
  bool ok                                                                       = false;

  CombaseApi() {
    hMod = LoadLibraryW(L"combase.dll");
    if (!hMod) return;
    pRoInitialize             = reinterpret_cast<decltype(pRoInitialize)>(GetProcAddress(hMod, "RoInitialize"));
    pRoUninitialize           = reinterpret_cast<decltype(pRoUninitialize)>(GetProcAddress(hMod, "RoUninitialize"));
    pRoActivateInstance       = reinterpret_cast<decltype(pRoActivateInstance)>(GetProcAddress(hMod, "RoActivateInstance"));
    pRoGetActivationFactory   = reinterpret_cast<decltype(pRoGetActivationFactory)>(GetProcAddress(hMod, "RoGetActivationFactory"));
    pWindowsCreateString      = reinterpret_cast<decltype(pWindowsCreateString)>(GetProcAddress(hMod, "WindowsCreateString"));
    pWindowsDeleteString      = reinterpret_cast<decltype(pWindowsDeleteString)>(GetProcAddress(hMod, "WindowsDeleteString"));
    pWindowsGetStringRawBuffer= reinterpret_cast<decltype(pWindowsGetStringRawBuffer)>(GetProcAddress(hMod, "WindowsGetStringRawBuffer"));
    ok = pRoInitialize && pRoUninitialize && pRoActivateInstance && pRoGetActivationFactory &&
         pWindowsCreateString && pWindowsDeleteString && pWindowsGetStringRawBuffer;
  }
};

inline const CombaseApi &combase() {
  static CombaseApi s_api;
  return s_api;
}

struct ScopedHString {
  HSTRING h = nullptr;
  explicit ScopedHString(const wchar_t *s) {
    if (s && combase().ok) {
      combase().pWindowsCreateString(s, static_cast<UINT32>(wcslen(s)), &h);
    }
  }
  ~ScopedHString() {
    if (h && combase().ok) combase().pWindowsDeleteString(h);
  }
  ScopedHString(const ScopedHString &)            = delete;
  ScopedHString &operator=(const ScopedHString &) = delete;
};

inline std::wstring hstringToWide(HSTRING hs) {
  if (!hs || !combase().ok) return L"";
  UINT32 len = 0U;
  PCWSTR raw = combase().pWindowsGetStringRawBuffer(hs, &len);
  if (!raw || len == 0U) return L"";
  return std::wstring(raw, len);
}

template <typename T>
struct ComPtr {
  T *p = nullptr;
  ComPtr() = default;
  ~ComPtr() { reset(); }
  ComPtr(const ComPtr &)            = delete;
  ComPtr &operator=(const ComPtr &) = delete;
  ComPtr(ComPtr &&o) noexcept : p(o.p) { o.p = nullptr; }
  ComPtr &operator=(ComPtr &&o) noexcept {
    if (this != &o) {
      reset();
      p   = o.p;
      o.p = nullptr;
    }
    return *this;
  }
  void reset() {
    if (p) {
      p->Release();
      p = nullptr;
    }
  }
  T **put() {
    reset();
    return &p;
  }
  T *get() const { return p; }
  T *operator->() const { return p; }
  explicit operator bool() const { return p != nullptr; }
};

template <typename SrcT, typename DstT>
bool queryComInterface(SrcT *src, ComPtr<DstT> &out) {
  out.reset();
  if (!src) return false;
  return SUCCEEDED(src->QueryInterface(__uuidof(DstT), reinterpret_cast<void **>(out.put()))) && out.get() != nullptr;
}

template <typename T>
void closeWinRtClosable(T *obj) {
  if (!obj) return;
  ComPtr<ABI::Windows::Foundation::IClosable> closable;
  if (SUCCEEDED(obj->QueryInterface(__uuidof(ABI::Windows::Foundation::IClosable),
                                    reinterpret_cast<void **>(closable.put()))) &&
      closable) {
    (void)closable->Close();
  }
}

template <typename HandlerIface, typename Arg1T, typename Arg2T>
class AgileEventHandler2 final : public HandlerIface {
public:
  using Fn = std::function<HRESULT(Arg1T, Arg2T)>;
  explicit AgileEventHandler2(Fn fn) : m_fn(std::move(fn)) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == kIidAgileObject || riid == __uuidof(HandlerIface)) {
      *ppv = static_cast<HandlerIface *>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG r = --m_ref;
    if (r == 0U) delete this;
    return r;
  }
  HRESULT STDMETHODCALLTYPE Invoke(Arg1T a1, Arg2T a2) override {
    return m_fn ? m_fn(a1, a2) : S_OK;
  }

private:
  std::atomic<ULONG> m_ref{1U};
  Fn                 m_fn;
};

// Waits for any WinRT IAsyncOperation<T> using its Completed callback + fallback IAsyncInfo poll on MTA.
// Uses a reference-counted shared_ptr<void> event handle so CloseHandle() never runs while a late
// Completed callback after Cancel() could still invoke SetEvent() (Audit 6.3).
template <typename AsyncOpIface, typename CompletedHandlerIface>
bool waitWinRtAsyncOp(AsyncOpIface *op, uint32_t timeoutMs) {
  if (!op) return false;
  HANDLE rawEvt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  if (!rawEvt) return false;
  auto hEvt = std::shared_ptr<void>(rawEvt, [](void *h) {
    if (h) CloseHandle(static_cast<HANDLE>(h));
  });

  auto *cb = new AgileEventHandler2<CompletedHandlerIface, AsyncOpIface *, ::AsyncStatus>(
      [hEvt](AsyncOpIface *, ::AsyncStatus) -> HRESULT {
        SetEvent(static_cast<HANDLE>(hEvt.get()));
        return S_OK;
      });
  const HRESULT hrPut = op->put_Completed(cb);
  cb->Release();

  ComPtr<::IAsyncInfo> info;
  (void)queryComInterface(op, info);
  if (FAILED(hrPut)) {
    // Already completed synchronously or fallback poll
    const double t0 = bleQpcNowMs();
    while ((bleQpcNowMs() - t0) < static_cast<double>(timeoutMs)) {
      ::AsyncStatus st = ::AsyncStatus::Started;
      if (info && SUCCEEDED(info->get_Status(&st)) && st != ::AsyncStatus::Started) {
        return st == ::AsyncStatus::Completed;
      }
      Sleep(5);
    }
    if (info) (void)info->Cancel();
    return false;
  }

  const DWORD w = WaitForSingleObject(static_cast<HANDLE>(hEvt.get()), timeoutMs);
  if (w != WAIT_OBJECT_0) {
    if (info) (void)info->Cancel();
    return false;
  }
  if (info) {
    ::AsyncStatus st = ::AsyncStatus::Error;
    if (SUCCEEDED(info->get_Status(&st))) {
      return st == ::AsyncStatus::Completed;
    }
  }
  return true;
}

template <typename Iface>
bool activateWinRtInstance(const wchar_t *runtimeClass, ComPtr<Iface> &out) {
  out.reset();
  if (!combase().ok) return false;
  ScopedHString hs(runtimeClass);
  ComPtr<IInspectable> insp;
  if (FAILED(combase().pRoActivateInstance(hs.h, insp.put())) || !insp) return false;
  return queryComInterface(insp.get(), out);
}

template <typename Iface>
bool getWinRtFactory(const wchar_t *runtimeClass, ComPtr<Iface> &out) {
  out.reset();
  if (!combase().ok) return false;
  ScopedHString hs(runtimeClass);
  return SUCCEEDED(combase().pRoGetActivationFactory(hs.h, __uuidof(Iface), reinterpret_cast<void **>(out.put()))) &&
         out.get() != nullptr;
}

bool isGunkDongleAdvMatch(const std::wstring &localName, bool hasCobsUuid) {
  if (hasCobsUuid) return true;
  if (localName.empty()) return false;
  std::wstring low = localName;
  for (wchar_t &c : low) c = static_cast<wchar_t>(std::towlower(c));
  return (low.find(L"gunk dongle") != std::wstring::npos) ||
         (low.find(L"gunkdong") != std::wstring::npos);
}

// ============================================================================
// Global Background BluetoothLEAdvertisementWatcher (MTA Thread)
// ============================================================================
struct GlobalBleScanner {
  std::mutex                                 mtx;
  std::map<uint64_t, BleDongleDeviceEntry>   seen;
  std::atomic<bool>                          running{false};
  std::atomic<bool>                          stopReq{false};
  std::atomic<bool>                          supported{false};
  std::atomic<bool>                          probed{false};
  HANDLE                                     hWakeEvt = nullptr;
  std::thread                                worker;

  void ensureStarted() {
    if (running.load()) return;
    std::lock_guard<std::mutex> lk(mtx);
    if (running.load()) return;
    if (!combase().ok) {
      probed.store(true);
      supported.store(false);
      return;
    }
    if (!hWakeEvt) hWakeEvt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    stopReq.store(false);
    running.store(true);
    worker = std::thread([this]() { runMtaWatcherLoop(); });
  }

  void stop() {
    if (!running.load()) return;
    stopReq.store(true);
    if (hWakeEvt) SetEvent(hWakeEvt);
    if (worker.joinable()) worker.join();
    running.store(false);
    if (hWakeEvt) {
      CloseHandle(hWakeEvt);
      hWakeEvt = nullptr;
    }
  }

  ~GlobalBleScanner() {
    if (worker.joinable()) {
      stopReq.store(true);
      if (hWakeEvt) SetEvent(hWakeEvt);
      worker.detach();
    }
  }

  void onAdvReceived(
      ABI::Windows::Devices::Bluetooth::Advertisement::IBluetoothLEAdvertisementReceivedEventArgs *args) {
    if (!args) return;
    UINT64 addr = 0ULL;
    INT16  rssi = -100;
    if (FAILED(args->get_BluetoothAddress(&addr)) || addr == 0ULL) return;
    (void)args->get_RawSignalStrengthInDBm(&rssi);

    std::wstring localName;
    bool hasCobsSvc = false;
    ComPtr<ABI::Windows::Devices::Bluetooth::Advertisement::IBluetoothLEAdvertisement> adv;
    if (SUCCEEDED(args->get_Advertisement(adv.put())) && adv) {
      HSTRING hsName = nullptr;
      if (SUCCEEDED(adv->get_LocalName(&hsName)) && hsName) {
        localName = hstringToWide(hsName);
        combase().pWindowsDeleteString(hsName);
      }
      ComPtr<ABI::Windows::Foundation::Collections::IVector<GUID>> uuids;
      if (SUCCEEDED(adv->get_ServiceUuids(uuids.put())) && uuids) {
        unsigned cnt = 0U;
        if (SUCCEEDED(uuids->get_Size(&cnt))) {
          for (unsigned i = 0U; i < cnt; ++i) {
            GUID g{};
            if (SUCCEEDED(uuids->GetAt(i, &g)) && IsEqualGUID(g, kGuidGdCobsSvc)) {
              hasCobsSvc = true;
              break;
            }
          }
        }
      }
    }

    const double nowMs = bleQpcNowMs();
    std::lock_guard<std::mutex> lk(mtx);
    auto it = seen.find(addr);
    const bool alreadyKnown = (it != seen.end());
    if (!alreadyKnown && !isGunkDongleAdvMatch(localName, hasCobsSvc)) {
      return;
    }

    BleDongleDeviceEntry &e = seen[addr];
    e.bluetooth_address = addr;
    e.address_str       = formatBleMacAddressW(addr);
    if (!localName.empty()) {
      e.name = localName;
    } else if (e.name.empty()) {
      wchar_t tail[32];
      swprintf(tail, 32, L"Gunk Dongle-%02X", static_cast<unsigned>(addr & 0xFFULL));
      e.name = tail;
    }
    e.rssi_dbm         = rssi;
    e.signal_bars      = rssiToSignalBars0To4(rssi);
    e.last_seen_qpc_ms = nowMs;
    wchar_t disp[128];
    swprintf(disp, 128, L"BLE  \u2022  %ls (%d dBm)", e.name.c_str(), static_cast<int>(e.rssi_dbm));
    e.display = disp;
  }

  void runMtaWatcherLoop() {
    const HRESULT hrRo = combase().pRoInitialize(RO_INIT_MULTITHREADED);
    const bool didInit = SUCCEEDED(hrRo);

    using namespace ABI::Windows::Devices::Bluetooth::Advertisement;
    ComPtr<IBluetoothLEAdvertisementWatcher> watcher;
    if (!activateWinRtInstance(
            RuntimeClass_Windows_Devices_Bluetooth_Advertisement_BluetoothLEAdvertisementWatcher,
            watcher)) {
      supported.store(false);
      probed.store(true);
      if (didInit) combase().pRoUninitialize();
      return;
    }

    (void)watcher->put_ScanningMode(BluetoothLEScanningMode_Active);

    using AdvHandlerIface =
        __FITypedEventHandler_2_Windows__CDevices__CBluetooth__CAdvertisement__CBluetoothLEAdvertisementWatcher_Windows__CDevices__CBluetooth__CAdvertisement__CBluetoothLEAdvertisementReceivedEventArgs;
    EventRegistrationToken tok{};
    auto *cb = new AgileEventHandler2<AdvHandlerIface,
                                      IBluetoothLEAdvertisementWatcher *,
                                      IBluetoothLEAdvertisementReceivedEventArgs *>(
        [this](IBluetoothLEAdvertisementWatcher *, IBluetoothLEAdvertisementReceivedEventArgs *ev) -> HRESULT {
          onAdvReceived(ev);
          return S_OK;
        });
    const HRESULT hrAdd   = watcher->add_Received(cb, &tok);
    cb->Release();
    const HRESULT hrStart = SUCCEEDED(hrAdd) ? watcher->Start() : E_FAIL;
    supported.store(SUCCEEDED(hrStart));
    probed.store(true);

    if (SUCCEEDED(hrStart)) {
      while (!stopReq.load()) {
        WaitForSingleObject(hWakeEvt, 250U);
      }
      (void)watcher->Stop();
      (void)watcher->remove_Received(tok);
    }

    watcher.reset();
    if (didInit) combase().pRoUninitialize();
  }
};

inline GlobalBleScanner &scanner() {
  static GlobalBleScanner s_sc;
  return s_sc;
}

} // namespace

int rssiToSignalBars0To4(int rssiDbm) {
  if (rssiDbm >= -58) return 4;
  if (rssiDbm >= -68) return 3;
  if (rssiDbm >= -78) return 2;
  if (rssiDbm >= -90) return 1;
  return 0;
}

std::wstring formatBleMacAddressW(uint64_t btAddr) {
  wchar_t buf[24];
  swprintf(buf, 24, L"%02X:%02X:%02X:%02X:%02X:%02X",
           static_cast<unsigned>((btAddr >> 40U) & 0xFFULL),
           static_cast<unsigned>((btAddr >> 32U) & 0xFFULL),
           static_cast<unsigned>((btAddr >> 24U) & 0xFFULL),
           static_cast<unsigned>((btAddr >> 16U) & 0xFFULL),
           static_cast<unsigned>((btAddr >> 8U) & 0xFFULL),
           static_cast<unsigned>(btAddr & 0xFFULL));
  return buf;
}

bool parseBleMacAddressW(const std::wstring &str, uint64_t &outAddr) {
  outAddr = 0ULL;
  std::wstring hex;
  for (wchar_t c : str) {
    if ((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F')) {
      hex.push_back(c);
    }
  }
  if (hex.size() != 12U) return false;
  outAddr = std::wcstoull(hex.c_str(), nullptr, 16);
  return outAddr != 0ULL;
}

bool isWinRtBleSupported() {
  if (!combase().ok) return false;
  auto &sc = scanner();
  sc.ensureStarted();
  const double t0 = bleQpcNowMs();
  while (!sc.probed.load() && (bleQpcNowMs() - t0) < 800.0) {
    Sleep(10);
  }
  return sc.supported.load();
}

void startBackgroundBleWatcher() {
  scanner().ensureStarted();
}

void stopBackgroundBleWatcher() {
  scanner().stop();
}

bool getLatestWatcherRssiAndAge(uint64_t btAddr, int16_t &outRssiDbm, double &outAgeMs) {
  auto &sc = scanner();
  std::lock_guard<std::mutex> lk(sc.mtx);
  auto it = sc.seen.find(btAddr);
  if (it == sc.seen.end()) return false;
  outRssiDbm = it->second.rssi_dbm;
  const double nowMs = bleQpcNowMs();
  outAgeMs = (nowMs >= it->second.last_seen_qpc_ms) ? (nowMs - it->second.last_seen_qpc_ms) : 0.0;
  return true;
}

bool getLatestWatcherRssi(uint64_t btAddr, int16_t &outRssiDbm) {
  double ageMs = 0.0;
  return getLatestWatcherRssiAndAge(btAddr, outRssiDbm, ageMs);
}

std::vector<BleDongleDeviceEntry> scanBleDongles(uint32_t waitScanMs) {
  auto &sc = scanner();
  sc.ensureStarted();

  const double deadline = bleQpcNowMs() + static_cast<double>(waitScanMs);
  while (true) {
    const double nowMs = bleQpcNowMs();
    std::vector<BleDongleDeviceEntry> out;
    {
      std::lock_guard<std::mutex> lk(sc.mtx);
      for (auto it = sc.seen.begin(); it != sc.seen.end();) {
        if ((nowMs - it->second.last_seen_qpc_ms) > 25000.0) {
          it = sc.seen.erase(it);
        } else {
          out.push_back(it->second);
          ++it;
        }
      }
    }
    if (!out.empty() || nowMs >= deadline) {
      std::sort(out.begin(), out.end(), [](const BleDongleDeviceEntry &a, const BleDongleDeviceEntry &b) {
        return a.rssi_dbm > b.rssi_dbm;
      });
      return out;
    }
    Sleep(35);
  }
}

// ============================================================================
// WinRtBleClient::Impl (Dedicated MTA Worker Thread for Deadlock-Free GATT I/O)
// ============================================================================
struct WinRtBleClient::Impl {
  using IBluetoothLEDevice  = ABI::Windows::Devices::Bluetooth::IBluetoothLEDevice;
  using IGattSession        = ABI::Windows::Devices::Bluetooth::GenericAttributeProfile::IGattSession;
  using IGattDeviceService  = ABI::Windows::Devices::Bluetooth::GenericAttributeProfile::IGattDeviceService;
  using IGattDeviceService3 = ABI::Windows::Devices::Bluetooth::GenericAttributeProfile::IGattDeviceService3;
  using IGattCharacteristic = ABI::Windows::Devices::Bluetooth::GenericAttributeProfile::IGattCharacteristic;

  mutable std::mutex         opMtx;
  std::mutex                 cbMtx;
  RxBytesCallback            onRx;
  DropCallback               onDrop;

  std::atomic<bool>          connected{false};
  std::atomic<bool>          tearingDown{false};
  std::atomic<int>           cbInFlight{0};
  std::atomic<uint64_t>      btAddr{0ULL};
  std::atomic<uint16_t>      maxPdu{23U};
  std::atomic<int16_t>       rssiDbm{-55};
  std::wstring               devName;

  struct CallbackFlightGuard {
    Impl *self = nullptr;
    bool  ok   = false;
    explicit CallbackFlightGuard(Impl *p) : self(p) {
      if (self && !self->tearingDown.load(std::memory_order_acquire)) {
        self->cbInFlight.fetch_add(1, std::memory_order_acq_rel);
        if (!self->tearingDown.load(std::memory_order_acquire)) {
          ok = true;
        } else {
          self->cbInFlight.fetch_sub(1, std::memory_order_acq_rel);
          self = nullptr;
        }
      }
    }
    ~CallbackFlightGuard() {
      if (self && ok) {
        self->cbInFlight.fetch_sub(1, std::memory_order_acq_rel);
      }
    }
  };

  // MTA Command Queue so every WinRT COM object lives & dies cleanly on one MTA thread
  enum CmdKind { CMD_NONE = 0, CMD_CONNECT, CMD_WRITE, CMD_DISCONNECT, CMD_QUIT };
  std::mutex                 qMtx;
  HANDLE                     hCmdEvt  = nullptr;
  HANDLE                     hDoneEvt = nullptr;
  CmdKind                    pendingCmd = CMD_NONE;
  uint64_t                   argAddr    = 0ULL;
  uint32_t                   argTmoMs   = 6500U;
  const uint8_t             *argWritePtr= nullptr;
  size_t                     argWriteLen= 0U;
  bool                       cmdResult  = false;
  std::wstring               cmdErr;
  std::thread                mtaThread;

  // Live GATT Objects owned exclusively by mtaThread
  ComPtr<IBluetoothLEDevice>  bleDev;
  ComPtr<IGattSession>        gattSess;
  ComPtr<IGattDeviceService>  cobsSvc;
  ComPtr<IGattCharacteristic> chrRx;
  ComPtr<IGattCharacteristic> chrTx;
  bool                        rxSupportsWriteNoRsp = true;
  EventRegistrationToken      tokValChanged{};
  bool                        hasValTok = false;
  EventRegistrationToken      tokConnChanged{};
  bool                        hasConnTok = false;
  EventRegistrationToken      tokPduChanged{};
  bool                        hasPduTok = false;

  Impl() {
    hCmdEvt   = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    hDoneEvt  = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    mtaThread = std::thread([this]() { mtaLoop(); });
  }

  ~Impl() {
    {
      std::lock_guard<std::mutex> lk(opMtx);
      issueMtaCmdLocked(CMD_QUIT);
    }
    if (mtaThread.joinable()) mtaThread.join();
    if (hCmdEvt) CloseHandle(hCmdEvt);
    if (hDoneEvt) CloseHandle(hDoneEvt);
  }

  bool issueMtaCmdLocked(CmdKind k) {
    ResetEvent(hDoneEvt);
    {
      std::lock_guard<std::mutex> qlk(qMtx);
      pendingCmd = k;
      cmdResult  = false;
      cmdErr.clear();
    }
    SetEvent(hCmdEvt);
    WaitForSingleObject(hDoneEvt, INFINITE);
    return cmdResult;
  }

  void handleGattNotification(
      ABI::Windows::Devices::Bluetooth::GenericAttributeProfile::IGattValueChangedEventArgs *args) {
    if (!args) return;
    ComPtr<ABI::Windows::Storage::Streams::IBuffer> buf;
    if (FAILED(args->get_CharacteristicValue(buf.put())) || !buf) return;
    UINT32 len = 0U;
    if (FAILED(buf->get_Length(&len)) || len == 0U) return;

    ComPtr<Windows::Storage::Streams::IBufferByteAccess> ba;
    if (FAILED(buf->QueryInterface(kIidBufferByteAccess, reinterpret_cast<void **>(ba.put()))) || !ba) return;
    byte *raw = nullptr;
    if (FAILED(ba->Buffer(&raw)) || !raw) return;

    int16_t latestRssi = 0;
    if (getLatestWatcherRssi(btAddr.load(), latestRssi)) {
      rssiDbm.store(latestRssi);
    }

    RxBytesCallback cbSnap;
    {
      std::lock_guard<std::mutex> clk(cbMtx);
      cbSnap = onRx;
    }
    if (cbSnap) {
      cbSnap(reinterpret_cast<const uint8_t *>(raw), static_cast<size_t>(len));
    }
  }

  void handleConnStatusChanged(IBluetoothLEDevice *dev) {
    if (!dev) return;
    ABI::Windows::Devices::Bluetooth::BluetoothConnectionStatus st =
        ABI::Windows::Devices::Bluetooth::BluetoothConnectionStatus_Connected;
    if (SUCCEEDED(dev->get_ConnectionStatus(&st)) &&
        st == ABI::Windows::Devices::Bluetooth::BluetoothConnectionStatus_Disconnected) {
      const bool wasUp = connected.exchange(false);
      if (wasUp) {
        DropCallback dSnap;
        {
          std::lock_guard<std::mutex> clk(cbMtx);
          dSnap = onDrop;
        }
        if (dSnap) dSnap();
      }
    }
  }

  void teardownGattOnMta() {
    connected.store(false);
    tearingDown.store(true, std::memory_order_release);
    if (chrTx && hasValTok) {
      (void)chrTx->remove_ValueChanged(tokValChanged);
      hasValTok = false;
    }
    if (gattSess && hasPduTok) {
      (void)gattSess->remove_MaxPduSizeChanged(tokPduChanged);
      hasPduTok = false;
    }
    if (gattSess) {
      (void)gattSess->put_MaintainConnection(FALSE);
    }
    if (bleDev && hasConnTok) {
      (void)bleDev->remove_ConnectionStatusChanged(tokConnChanged);
      hasConnTok = false;
    }
    // Drain any in-flight WinRT thread-pool GATT notifications before releasing COM objects or Impl (Audit 6.4)
    for (int spin = 0; spin < 500 && cbInFlight.load(std::memory_order_acquire) > 0; ++spin) {
      Sleep(1);
    }
    chrRx.reset();
    chrTx.reset();
    if (cobsSvc) {
      closeWinRtClosable(cobsSvc.get());
      cobsSvc.reset();
    }
    if (gattSess) {
      closeWinRtClosable(gattSess.get());
      gattSess.reset();
    }
    if (bleDev) {
      closeWinRtClosable(bleDev.get());
      bleDev.reset();
    }
    btAddr.store(0ULL);
    maxPdu.store(23U);
  }

  bool doConnectOnMta(uint64_t addr, uint32_t timeoutMs, std::wstring &outErr) {
    teardownGattOnMta();
    tearingDown.store(false, std::memory_order_release);
    if (!combase().ok) {
      outErr = L"Windows WinRT Bluetooth LE runtime (combase.dll) unavailable.";
      return false;
    }

    int16_t seenRssi = -90;
    double  advAgeMs = 999999.0;
    const bool seenRecently = getLatestWatcherRssiAndAge(addr, seenRssi, advAgeMs) && (advAgeMs <= 4500.0);

    using namespace ABI::Windows::Devices::Bluetooth;
    using namespace ABI::Windows::Devices::Bluetooth::GenericAttributeProfile;

    // 1. Open BluetoothLEDevice directly by 48-bit BLE MAC (zero Windows OS Settings pairing popup!)
    ComPtr<IBluetoothLEDeviceStatics> devStatics;
    if (!getWinRtFactory(RuntimeClass_Windows_Devices_Bluetooth_BluetoothLEDevice, devStatics)) {
      outErr = L"Bluetooth is off. Turn Bluetooth ON in Windows Quick Settings, then click Connect here (do NOT pair in Windows Settings).";
      return false;
    }

    ComPtr<__FIAsyncOperation_1_Windows__CDevices__CBluetooth__CBluetoothLEDevice> devOp;
    if (FAILED(devStatics->FromBluetoothAddressAsync(addr, devOp.put())) || !devOp ||
        !waitWinRtAsyncOp<__FIAsyncOperation_1_Windows__CDevices__CBluetooth__CBluetoothLEDevice,
                          __FIAsyncOperationCompletedHandler_1_Windows__CDevices__CBluetooth__CBluetoothLEDevice>(
            devOp.get(), timeoutMs)) {
      outErr = L"Timed out connecting to GunkDong over Bluetooth LE. GunkDong serves one controller at a time \u2014 disconnect the Handheld or close other USB tools, then retry.";
      return false;
    }
    if (FAILED(devOp->GetResults(bleDev.put())) || !bleDev) {
      outErr = L"GunkDong not found or busy. It serves one controller at a time: disconnect the Handheld or close other USB tools, and do NOT pair in Windows Settings.";
      return false;
    }

    HSTRING hsName = nullptr;
    if (SUCCEEDED(bleDev->get_Name(&hsName)) && hsName) {
      devName = hstringToWide(hsName);
      combase().pWindowsDeleteString(hsName);
    }
    if (devName.empty()) {
      wchar_t nb[32];
      swprintf(nb, 32, L"Gunk Dongle-%02X", static_cast<unsigned>(addr & 0xFFULL));
      devName = nb;
    }

    int16_t initRssi = -55;
    if (getLatestWatcherRssi(addr, initRssi)) rssiDbm.store(initRssi);

    // Subscribe connection status drop callback
    {
      using ConnChangedHandler =
          __FITypedEventHandler_2_Windows__CDevices__CBluetooth__CBluetoothLEDevice_IInspectable;
      auto *ccb = new AgileEventHandler2<ConnChangedHandler, IBluetoothLEDevice *, IInspectable *>(
          [this](IBluetoothLEDevice *d, IInspectable *) -> HRESULT {
            CallbackFlightGuard fg(this);
            if (fg.ok) handleConnStatusChanged(d);
            return S_OK;
          });
      if (SUCCEEDED(bleDev->add_ConnectionStatusChanged(ccb, &tokConnChanged))) {
        hasConnTok = true;
      }
      ccb->Release();
    }

    // 2. Open GattSession to negotiate high MTU / MaxPduSize (up to 517 MTU -> 480 B COBS chunks)
    ComPtr<IGdBluetoothLEDevice3Abi> bleDev3;
    if (bleDev) {
      (void)bleDev->QueryInterface(kIidBluetoothLEDevice3, reinterpret_cast<void **>(bleDev3.put()));
    }
    {
      ComPtr<IBluetoothDeviceId> bthId;
      HSTRING hsDevId = nullptr;
      if (SUCCEEDED(bleDev->get_DeviceId(&hsDevId)) && hsDevId) {
        ComPtr<IBluetoothDeviceIdStatics> idStatics;
        if (getWinRtFactory(RuntimeClass_Windows_Devices_Bluetooth_BluetoothDeviceId, idStatics)) {
          (void)idStatics->FromId(hsDevId, bthId.put());
        }
        combase().pWindowsDeleteString(hsDevId);
      }
      if (bthId) {
        ComPtr<IGattSessionStatics> sessStatics;
        if (getWinRtFactory(
                RuntimeClass_Windows_Devices_Bluetooth_GenericAttributeProfile_GattSession,
                sessStatics)) {
          ComPtr<__FIAsyncOperation_1_Windows__CDevices__CBluetooth__CGenericAttributeProfile__CGattSession> sessOp;
          if (SUCCEEDED(sessStatics->FromDeviceIdAsync(bthId.get(), sessOp.put())) && sessOp &&
              waitWinRtAsyncOp<
                  __FIAsyncOperation_1_Windows__CDevices__CBluetooth__CGenericAttributeProfile__CGattSession,
                  __FIAsyncOperationCompletedHandler_1_Windows__CDevices__CBluetooth__CGenericAttributeProfile__CGattSession>(
                  sessOp.get(), 2500U)) {
            if (SUCCEEDED(sessOp->GetResults(gattSess.put())) && gattSess) {
              (void)gattSess->put_MaintainConnection(TRUE);
              UINT16 pdu = 23U;
              if (SUCCEEDED(gattSess->get_MaxPduSize(&pdu)) && pdu >= 23U) {
                maxPdu.store(pdu);
              }
              using PduChangedHandler =
                  __FITypedEventHandler_2_Windows__CDevices__CBluetooth__CGenericAttributeProfile__CGattSession_IInspectable;
              auto *pcb = new AgileEventHandler2<PduChangedHandler, IGattSession *, IInspectable *>(
                  [this](IGattSession *s, IInspectable *) -> HRESULT {
                    CallbackFlightGuard fg(this);
                    if (!fg.ok) return S_OK;
                    UINT16 np = 23U;
                    if (s && SUCCEEDED(s->get_MaxPduSize(&np)) && np >= 23U) maxPdu.store(np);
                    return S_OK;
                  });
              if (SUCCEEDED(gattSess->add_MaxPduSizeChanged(pcb, &tokPduChanged))) {
                hasPduTok = true;
              }
              pcb->Release();
            }
          }
        }
      }
    }

    // 3. Discover Uncached GunkDong COBS Service 6E400001-B5A3-F393-E0A9-E50E24DCCA9E
    if (bleDev3) {
      ComPtr<__FIAsyncOperation_1_Windows__CDevices__CBluetooth__CGenericAttributeProfile__CGattDeviceServicesResult> svcOp;
      if (SUCCEEDED(bleDev3->GetGattServicesForUuidWithCacheModeAsync(
              kGuidGdCobsSvc, BluetoothCacheMode_Uncached, svcOp.put())) &&
          svcOp &&
          waitWinRtAsyncOp<
              __FIAsyncOperation_1_Windows__CDevices__CBluetooth__CGenericAttributeProfile__CGattDeviceServicesResult,
              __FIAsyncOperationCompletedHandler_1_Windows__CDevices__CBluetooth__CGenericAttributeProfile__CGattDeviceServicesResult>(
              svcOp.get(), timeoutMs)) {
        ComPtr<IGattDeviceServicesResult> svcRes;
        if (SUCCEEDED(svcOp->GetResults(svcRes.put())) && svcRes) {
          GattCommunicationStatus gst = GattCommunicationStatus_Unreachable;
          if (SUCCEEDED(svcRes->get_Status(&gst)) && gst == GattCommunicationStatus_Success) {
            ComPtr<ABI::Windows::Foundation::Collections::IVectorView<GattDeviceService *>> svcs;
            if (SUCCEEDED(svcRes->get_Services(svcs.put())) && svcs) {
              unsigned cnt = 0U;
              if (SUCCEEDED(svcs->get_Size(&cnt)) && cnt > 0U) {
                (void)svcs->GetAt(0U, cobsSvc.put());
              }
            }
          }
        }
      }
    }
    if (!cobsSvc) {
      (void)bleDev->GetGattService(kGuidGdCobsSvc, cobsSvc.put());
    }
    if (!cobsSvc) {
      teardownGattOnMta();
      outErr = !seenRecently
          ? L"GunkDong is not advertising (likely connected to USB-C or your Handheld, or unpowered). Disconnect the other host first."
          : L"Could not open GunkDong COBS GATT Service (6E400001) \u2014 if paired in Windows Bluetooth Settings, click Remove Device there and reconnect here.";
      return false;
    }

    // 4. Discover Uncached RX (6E400002) and TX (6E400003) Characteristics
    ComPtr<IGattDeviceService3> svc3;
    if (!queryComInterface(cobsSvc.get(), svc3)) {
      teardownGattOnMta();
      outErr = L"IGattDeviceService3 unavailable on this Windows build.";
      return false;
    }

    auto findChr = [&](const GUID &uuid, ComPtr<IGattCharacteristic> &outChr) -> bool {
      ComPtr<__FIAsyncOperation_1_Windows__CDevices__CBluetooth__CGenericAttributeProfile__CGattCharacteristicsResult> cOp;
      if (FAILED(svc3->GetCharacteristicsForUuidWithCacheModeAsync(
              uuid, BluetoothCacheMode_Uncached, cOp.put())) ||
          !cOp ||
          !waitWinRtAsyncOp<
              __FIAsyncOperation_1_Windows__CDevices__CBluetooth__CGenericAttributeProfile__CGattCharacteristicsResult,
              __FIAsyncOperationCompletedHandler_1_Windows__CDevices__CBluetooth__CGenericAttributeProfile__CGattCharacteristicsResult>(
              cOp.get(), 4000U)) {
        return false;
      }
      ComPtr<IGattCharacteristicsResult> cRes;
      if (FAILED(cOp->GetResults(cRes.put())) || !cRes) return false;
      GattCommunicationStatus cst = GattCommunicationStatus_Unreachable;
      if (FAILED(cRes->get_Status(&cst)) || cst != GattCommunicationStatus_Success) return false;
      ComPtr<ABI::Windows::Foundation::Collections::IVectorView<GattCharacteristic *>> list;
      if (FAILED(cRes->get_Characteristics(list.put())) || !list) return false;
      unsigned n = 0U;
      if (FAILED(list->get_Size(&n)) || n == 0U) return false;
      return SUCCEEDED(list->GetAt(0U, outChr.put())) && outChr.get() != nullptr;
    };

    if (!findChr(kGuidGdCobsRx, chrRx) || !findChr(kGuidGdCobsTx, chrTx)) {
      teardownGattOnMta();
      outErr = L"Could not resolve GunkDong COBS RX/TX GATT characteristics.";
      return false;
    }

    GattCharacteristicProperties rxProps = GattCharacteristicProperties_None;
    if (SUCCEEDED(chrRx->get_CharacteristicProperties(&rxProps))) {
      rxSupportsWriteNoRsp = (rxProps & GattCharacteristicProperties_WriteWithoutResponse) != 0;
    }

    // 5. Subscribe ValueChanged BEFORE enabling Notify CCCD so zero bytes are lost
    {
      using ValChangedHandler =
          __FITypedEventHandler_2_Windows__CDevices__CBluetooth__CGenericAttributeProfile__CGattCharacteristic_Windows__CDevices__CBluetooth__CGenericAttributeProfile__CGattValueChangedEventArgs;
      auto *vcb = new AgileEventHandler2<ValChangedHandler, IGattCharacteristic *, IGattValueChangedEventArgs *>(
          [this](IGattCharacteristic *, IGattValueChangedEventArgs *ev) -> HRESULT {
            CallbackFlightGuard fg(this);
            if (fg.ok) handleGattNotification(ev);
            return S_OK;
          });
      if (FAILED(chrTx->add_ValueChanged(vcb, &tokValChanged))) {
        vcb->Release();
        teardownGattOnMta();
        outErr = L"Failed subscribing to GunkDong BLE notification callback.";
        return false;
      }
      hasValTok = true;
      vcb->Release();
    }

    ComPtr<__FIAsyncOperation_1_GattCommunicationStatus> cccdOp;
    if (FAILED(chrTx->WriteClientCharacteristicConfigurationDescriptorAsync(
            GattClientCharacteristicConfigurationDescriptorValue_Notify, cccdOp.put())) ||
        !cccdOp ||
        !waitWinRtAsyncOp<__FIAsyncOperation_1_GattCommunicationStatus,
                          __FIAsyncOperationCompletedHandler_1_GattCommunicationStatus>(
            cccdOp.get(), 4000U)) {
      teardownGattOnMta();
      outErr = L"Timed out enabling GunkDong BLE Notify CCCD.";
      return false;
    }
    GattCommunicationStatus cccdSt = GattCommunicationStatus_Unreachable;
    if (FAILED(cccdOp->GetResults(&cccdSt)) || cccdSt != GattCommunicationStatus_Success) {
      teardownGattOnMta();
      outErr = L"GunkDong rejected BLE Notify CCCD subscription.";
      return false;
    }

    // Refresh negotiated MaxPduSize after GATT exchange settles
    if (gattSess) {
      UINT16 pduNow = 23U;
      if (SUCCEEDED(gattSess->get_MaxPduSize(&pduNow)) && pduNow >= 23U) {
        maxPdu.store(pduNow);
      }
    }

    btAddr.store(addr);
    connected.store(true);
    return true;
  }

  bool doWriteChunkedOnMta(const uint8_t *data, size_t len) {
    if (!connected.load() || !chrRx || !data || len == 0U) return false;

    using namespace ABI::Windows::Storage::Streams;
    using namespace ABI::Windows::Devices::Bluetooth::GenericAttributeProfile;

    if (gattSess) {
      UINT16 livePdu = 23U;
      if (SUCCEEDED(gattSess->get_MaxPduSize(&livePdu)) && livePdu >= 23U) {
        maxPdu.store(livePdu);
      }
    }

    const uint16_t pdu = maxPdu.load();
    // Strictly chunk frames to min(MaxPduSize - 3, 480)
    const size_t chunkCap = std::clamp<size_t>((pdu > 23U) ? static_cast<size_t>(pdu - 3U) : 20U, 20U, 480U);

    size_t off = 0U;
    while (off < len) {
      if (!connected.load()) return false;
      const size_t n = std::min<size_t>(chunkCap, len - off);

      ComPtr<IDataWriter> writer;
      if (!activateWinRtInstance(RuntimeClass_Windows_Storage_Streams_DataWriter, writer)) {
        return false;
      }
      if (FAILED(writer->WriteBytes(static_cast<UINT32>(n), const_cast<BYTE *>(data + off)))) {
        return false;
      }
      ComPtr<IBuffer> buf;
      if (FAILED(writer->DetachBuffer(buf.put())) || !buf) {
        return false;
      }

      const GattWriteOption opt = rxSupportsWriteNoRsp ? GattWriteOption_WriteWithoutResponse
                                                       : GattWriteOption_WriteWithResponse;
      ComPtr<__FIAsyncOperation_1_GattCommunicationStatus> wOp;
      if (FAILED(chrRx->WriteValueWithOptionAsync(buf.get(), opt, wOp.put())) || !wOp ||
          !waitWinRtAsyncOp<__FIAsyncOperation_1_GattCommunicationStatus,
                            __FIAsyncOperationCompletedHandler_1_GattCommunicationStatus>(
              wOp.get(), 3000U)) {
        connected.store(false);
        return false;
      }
      GattCommunicationStatus wst = GattCommunicationStatus_Unreachable;
      if (FAILED(wOp->GetResults(&wst)) || wst != GattCommunicationStatus_Success) {
        connected.store(false);
        return false;
      }
      off += n;
    }
    return true;
  }

  void mtaLoop() {
    const HRESULT hrRo = combase().ok ? combase().pRoInitialize(RO_INIT_MULTITHREADED) : E_FAIL;
    const bool didInit = SUCCEEDED(hrRo);

    while (true) {
      WaitForSingleObject(hCmdEvt, INFINITE);
      CmdKind k = CMD_NONE;
      {
        std::lock_guard<std::mutex> qlk(qMtx);
        k          = pendingCmd;
        pendingCmd = CMD_NONE;
      }
      if (k == CMD_QUIT) {
        teardownGattOnMta();
        cmdResult = true;
        SetEvent(hDoneEvt);
        break;
      }
      if (k == CMD_CONNECT) {
        std::wstring err;
        const bool ok = doConnectOnMta(argAddr, argTmoMs, err);
        {
          std::lock_guard<std::mutex> qlk(qMtx);
          cmdResult = ok;
          cmdErr    = std::move(err);
        }
        SetEvent(hDoneEvt);
      } else if (k == CMD_WRITE) {
        const bool ok = doWriteChunkedOnMta(argWritePtr, argWriteLen);
        {
          std::lock_guard<std::mutex> qlk(qMtx);
          cmdResult = ok;
        }
        SetEvent(hDoneEvt);
      } else if (k == CMD_DISCONNECT) {
        teardownGattOnMta();
        {
          std::lock_guard<std::mutex> qlk(qMtx);
          cmdResult = true;
        }
        SetEvent(hDoneEvt);
      } else {
        SetEvent(hDoneEvt);
      }
    }

    if (didInit && combase().ok) combase().pRoUninitialize();
  }
};

WinRtBleClient::WinRtBleClient() : m_impl(new Impl()) {}

WinRtBleClient::~WinRtBleClient() {
  delete m_impl;
  m_impl = nullptr;
}

bool WinRtBleClient::connectByAddress(uint64_t btAddr,
                                      RxBytesCallback onRxBytes,
                                      DropCallback onLinkDropped,
                                      std::wstring *outErr,
                                      uint32_t timeoutMs) {
  if (!m_impl || btAddr == 0ULL) {
    if (outErr) *outErr = L"Invalid Bluetooth LE address.";
    return false;
  }
  scanner().ensureStarted();
  std::lock_guard<std::mutex> lk(m_impl->opMtx);
  {
    std::lock_guard<std::mutex> clk(m_impl->cbMtx);
    m_impl->onRx   = std::move(onRxBytes);
    m_impl->onDrop = std::move(onLinkDropped);
  }
  m_impl->argAddr  = btAddr;
  m_impl->argTmoMs = timeoutMs;
  const bool ok = m_impl->issueMtaCmdLocked(Impl::CMD_CONNECT);
  if (!ok && outErr) *outErr = m_impl->cmdErr;
  return ok;
}

void WinRtBleClient::disconnect() {
  if (!m_impl) return;
  std::lock_guard<std::mutex> lk(m_impl->opMtx);
  (void)m_impl->issueMtaCmdLocked(Impl::CMD_DISCONNECT);
  {
    std::lock_guard<std::mutex> clk(m_impl->cbMtx);
    m_impl->onRx   = nullptr;
    m_impl->onDrop = nullptr;
  }
}

bool WinRtBleClient::isConnected() const {
  return m_impl && m_impl->connected.load();
}

uint64_t WinRtBleClient::connectedAddress() const {
  return m_impl ? m_impl->btAddr.load() : 0ULL;
}

std::wstring WinRtBleClient::connectedDeviceName() const {
  if (!m_impl) return L"";
  std::lock_guard<std::mutex> lk(m_impl->opMtx);
  return m_impl->devName;
}

uint16_t WinRtBleClient::negotiatedMaxPduSize() const {
  return m_impl ? m_impl->maxPdu.load() : 23U;
}

uint16_t WinRtBleClient::effectiveWriteChunkCap() const {
  const uint16_t pdu = negotiatedMaxPduSize();
  return static_cast<uint16_t>(std::clamp<int>((pdu > 23U) ? (pdu - 3) : 20, 20, 480));
}

int16_t WinRtBleClient::lastRssiDbm() const {
  if (!m_impl) return -100;
  int16_t r = m_impl->rssiDbm.load();
  int16_t w = r;
  if (getLatestWatcherRssi(m_impl->btAddr.load(), w)) {
    m_impl->rssiDbm.store(w);
    return w;
  }
  return r;
}

bool WinRtBleClient::writeChunked(const uint8_t *data, size_t len) {
  if (!m_impl || !m_impl->connected.load() || !data || len == 0U) return false;
  std::lock_guard<std::mutex> lk(m_impl->opMtx);
  m_impl->argWritePtr = data;
  m_impl->argWriteLen = len;
  return m_impl->issueMtaCmdLocked(Impl::CMD_WRITE);
}

} // namespace winrt_ble
} // namespace gd_studio
