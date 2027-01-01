/*
 * GunkDongleStudio(TM) & Gunk68K(TM) v3.0.0 - Native Windows 10/11 WinRT BLE Transport
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Zero-Popup Native C++ WinRT BLE Client:
 *   - Windows::Devices::Bluetooth::Advertisement::BluetoothLEAdvertisementWatcher (Active Scan)
 *   - Windows::Devices::Bluetooth::BluetoothLEDevice::FromBluetoothAddressAsync (Zero OS Pairing Popup)
 *   - Windows::Devices::Bluetooth::GenericAttributeProfile::GattSession::MaxPduSize
 *   - Windows::Devices::Bluetooth::GenericAttributeProfile::GattDeviceService (6E400001-...)
 *   - Chunked COBS writes strictly bounded to min(MaxPduSize - 3, 480)
 *   - Dedicated MTA worker apartment so Win32 STA UI dialogs never deadlock
 */
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace gd_studio {
namespace winrt_ble {

struct BleDongleDeviceEntry {
  uint64_t     bluetooth_address = 0ULL;     // 48-bit BLE MAC as uint64_t
  std::wstring address_str;                  // e.g. L"58:E6:C5:17:0C:10"
  std::wstring name;                         // e.g. L"Gunk Dongle-10"
  std::wstring display;                      // e.g. L"BLE  •  Gunk Dongle-10 (-48 dBm)"
  int16_t      rssi_dbm          = -100;
  int          signal_bars       = 0;        // 0..4 bars
  double       last_seen_qpc_ms  = 0.0;
};

int rssiToSignalBars0To4(int rssiDbm);
std::wstring formatBleMacAddressW(uint64_t btAddr);
bool parseBleMacAddressW(const std::wstring &str, uint64_t &outAddr);

// Returns true if combase.dll WinRT BLE runtime classes are available on this Windows host.
bool isWinRtBleSupported();

// Starts/refreshes background BluetoothLEAdvertisementWatcher and returns recently seen GunkDong devices.
// If waitScanMs > 0 and cache is empty, actively scans up to waitScanMs for the first advertisement.
std::vector<BleDongleDeviceEntry> scanBleDongles(uint32_t waitScanMs = 0U);
void startBackgroundBleWatcher();
void stopBackgroundBleWatcher();
bool getLatestWatcherRssi(uint64_t btAddr, int16_t &outRssiDbm);

class WinRtBleClient {
public:
  using RxBytesCallback = std::function<void(const uint8_t *data, size_t len)>;
  using DropCallback    = std::function<void()>;

  WinRtBleClient();
  ~WinRtBleClient();

  WinRtBleClient(const WinRtBleClient &)            = delete;
  WinRtBleClient &operator=(const WinRtBleClient &) = delete;

  bool connectByAddress(uint64_t btAddr,
                        RxBytesCallback onRxBytes,
                        DropCallback onLinkDropped,
                        std::wstring *outErr = nullptr,
                        uint32_t timeoutMs = 6500U);

  void disconnect();

  bool isConnected() const;
  uint64_t connectedAddress() const;
  std::wstring connectedDeviceName() const;
  uint16_t negotiatedMaxPduSize() const;
  uint16_t effectiveWriteChunkCap() const; // strictly min(MaxPduSize - 3, 480)
  int16_t lastRssiDbm() const;

  // Chunks outbound COBS bytes into min(MaxPduSize - 3, 480) GATT writes
  bool writeChunked(const uint8_t *data, size_t len);

private:
  struct Impl;
  Impl *m_impl = nullptr;
};

} // namespace winrt_ble
} // namespace gd_studio
