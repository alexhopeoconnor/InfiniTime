#pragma once

#include <cstdint>

#include "host/ble_gap.h"

namespace Pinetime::Controllers {
  class NimbleController {
  public:
    uint16_t connHandle() {
      return handle;
    }

    uint16_t handle = BLE_HS_CONN_HANDLE_NONE;
  };
}
