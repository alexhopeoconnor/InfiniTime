#pragma once

#include <cstdint>
#include <cstdlib>
#include <vector>

struct ble_uuid_t {
  uint8_t type = 0;
};

struct ble_uuid16_t {
  ble_uuid_t u;
  uint16_t value = 0;
};

struct ble_uuid128_t {
  ble_uuid_t u;
  uint8_t value[16] = {};
};

struct os_mbuf {
  std::vector<uint8_t> storage;
  uint8_t* om_data = nullptr;
};

struct ble_gatt_access_ctxt {
  os_mbuf* om = nullptr;
};

struct ble_gatt_chr_def {
  const ble_uuid_t* uuid = nullptr;
  int (*access_cb)(uint16_t, uint16_t, ble_gatt_access_ctxt*, void*) = nullptr;
  void* arg = nullptr;
  uint16_t flags = 0;
  uint16_t* val_handle = nullptr;
};

struct ble_gatt_svc_def {
  uint8_t type = 0;
  const ble_uuid_t* uuid = nullptr;
  const ble_gatt_chr_def* characteristics = nullptr;
};

#define BLE_UUID_TYPE_16                0
#define BLE_UUID_TYPE_128               1
#define BLE_GATT_SVC_TYPE_PRIMARY       0
#define BLE_GATT_CHR_F_READ             0x0002
#define BLE_GATT_CHR_F_WRITE            0x0008
#define BLE_GATT_CHR_F_NOTIFY           0x0010
#define BLE_HS_CONN_HANDLE_NONE         0xFFFF
#define BLE_ATT_ERR_INSUFFICIENT_RES    0x11
#define BLE_ATT_ERR_INSUFFICIENT_AUTHOR 0x08

struct BleTestState {
  unsigned mbufAllocCalls = 0;
  bool failNextAlloc = false;
  std::vector<std::vector<uint8_t>> notifications;
  std::vector<uint16_t> notificationHandles;
  unsigned notifyCalls = 0;
};

inline BleTestState bleTestState;

inline os_mbuf* ble_hs_mbuf_from_flat(const void* data, uint16_t length) {
  ++bleTestState.mbufAllocCalls;
  if (bleTestState.failNextAlloc) {
    bleTestState.failNextAlloc = false;
    return nullptr;
  }
  auto* mbuf = new os_mbuf;
  const auto* bytes = static_cast<const uint8_t*>(data);
  mbuf->storage.assign(bytes, bytes + length);
  mbuf->om_data = mbuf->storage.data();
  return mbuf;
}

inline int os_mbuf_append(os_mbuf* mbuf, const void* data, uint16_t length) {
  const auto* bytes = static_cast<const uint8_t*>(data);
  mbuf->storage.insert(mbuf->storage.end(), bytes, bytes + length);
  mbuf->om_data = mbuf->storage.data();
  return 0;
}

inline int ble_gattc_notify_custom(uint16_t, uint16_t attributeHandle, os_mbuf* mbuf) {
  ++bleTestState.notifyCalls;
  bleTestState.notificationHandles.push_back(attributeHandle);
  if (mbuf != nullptr) {
    bleTestState.notifications.push_back(mbuf->storage);
    delete mbuf;
  } else {
    bleTestState.notifications.emplace_back();
  }
  return 0;
}

inline int ble_gatts_count_cfg(const ble_gatt_svc_def* services) {
  uint16_t nextHandle = 1;
  for (const auto* service = services; service->uuid != nullptr; ++service) {
    for (const auto* characteristic = service->characteristics; characteristic->uuid != nullptr; ++characteristic) {
      if (characteristic->val_handle != nullptr) {
        *characteristic->val_handle = nextHandle++;
      }
    }
  }
  return 0;
}

inline int ble_gatts_add_svcs(const ble_gatt_svc_def*) {
  return 0;
}

#define ASSERT(condition)                                                                                                                  \
  do {                                                                                                                                     \
    if (!(condition)) {                                                                                                                    \
      std::abort();                                                                                                                        \
    }                                                                                                                                      \
  } while (0)
