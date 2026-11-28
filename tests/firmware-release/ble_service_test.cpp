// Exercises the production heart-rate and motion notification paths against
// Nimble and controller fakes. Firmware-update suppression, disconnected
// allocation, allocation failure and payloads are all observable here.
#include <cassert>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <vector>

#include "components/ble/BleController.h"
#include "components/ble/HeartRateService.h"
#include "components/ble/MotionService.h"
#include "components/ble/NimbleController.h"
#include "components/heartrate/HeartRateController.h"
#include "components/motion/MotionController.h"

using Pinetime::Controllers::Ble;
using Pinetime::Controllers::HeartRateController;
using Pinetime::Controllers::HeartRateService;
using Pinetime::Controllers::MotionController;
using Pinetime::Controllers::MotionService;
using Pinetime::Controllers::NimbleController;

namespace {
  void ResetBleState() {
    bleTestState.mbufAllocCalls = 0;
    bleTestState.failNextAlloc = false;
    bleTestState.notifications.clear();
    bleTestState.notificationHandles.clear();
    bleTestState.notifyCalls = 0;
  }

  void ExpectNoNotification() {
    assert(bleTestState.mbufAllocCalls == 0);
    assert(bleTestState.notifyCalls == 0);
    assert(bleTestState.notifications.empty());
  }
}

int main() {
  Ble ble;
  NimbleController nimble;
  HeartRateController heartRateController;
  MotionController motionController;
  HeartRateService heartRateService {nimble, ble, heartRateController};
  MotionService motionService {nimble, ble, motionController};
  heartRateService.Init();
  motionService.Init();

  assert(heartRateController.service == &heartRateService);
  assert(motionController.service == &motionService);
  assert(!ble.IsFirmwareUpdating());

  // The fake assigns measurement=1 and step=1, motion values=2.
  heartRateService.SubscribeNotification(1);
  motionService.SubscribeNotification(1);
  motionService.SubscribeNotification(2);
  nimble.handle = 1;

  // A running DFU suppresses both services before they allocate or notify.
  ble.StartFirmwareUpdate();
  ResetBleState();
  heartRateService.OnNewHeartRateValue(70);
  motionService.OnNewStepCountValue(1234);
  motionService.OnNewMotionValues(1, -2, 3);
  ExpectNoNotification();
  assert(ble.IsFirmwareUpdating());

  // No connection: the allocation now happens after the handle check.
  ble.StopFirmwareUpdate();
  nimble.handle = BLE_HS_CONN_HANDLE_NONE;
  ResetBleState();
  heartRateService.OnNewHeartRateValue(70);
  motionService.OnNewStepCountValue(1234);
  motionService.OnNewMotionValues(1, -2, 3);
  ExpectNoNotification();

  // A failed mbuf allocation must be a silent drop, not a null notify.
  nimble.handle = 1;
  ResetBleState();
  bleTestState.failNextAlloc = true;
  heartRateService.OnNewHeartRateValue(70);
  assert(bleTestState.mbufAllocCalls == 1);
  assert(bleTestState.notifyCalls == 0);

  ResetBleState();
  bleTestState.failNextAlloc = true;
  motionService.OnNewStepCountValue(1234);
  assert(bleTestState.mbufAllocCalls == 1);
  assert(bleTestState.notifyCalls == 0);

  ResetBleState();
  bleTestState.failNextAlloc = true;
  motionService.OnNewMotionValues(1, -2, 3);
  assert(bleTestState.mbufAllocCalls == 1);
  assert(bleTestState.notifyCalls == 0);

  // Connected, not updating: each service sends its documented payload.
  ResetBleState();
  heartRateService.OnNewHeartRateValue(71);
  assert(bleTestState.mbufAllocCalls == 1);
  assert(bleTestState.notifyCalls == 1);
  assert(bleTestState.notificationHandles.back() == 1);
  assert((bleTestState.notifications.back() == std::vector<uint8_t> {0, 71}));

  ResetBleState();
  motionService.OnNewStepCountValue(0x01020304);
  assert(bleTestState.mbufAllocCalls == 1);
  assert(bleTestState.notifyCalls == 1);
  assert(bleTestState.notificationHandles.back() == 1);
  {
    assert(bleTestState.notifications.back().size() == sizeof(uint32_t));
    uint32_t steps = 0;
    std::memcpy(&steps, bleTestState.notifications.back().data(), sizeof(steps));
    assert(steps == 0x01020304);
  }

  ResetBleState();
  motionService.OnNewMotionValues(1, -2, 3);
  assert(bleTestState.mbufAllocCalls == 1);
  assert(bleTestState.notifyCalls == 1);
  assert(bleTestState.notificationHandles.back() == 2);
  {
    assert(bleTestState.notifications.back().size() == 3 * sizeof(int16_t));
    int16_t values[3] {};
    std::memcpy(values, bleTestState.notifications.back().data(), sizeof(values));
    assert(values[0] == 1);
    assert(values[1] == -2);
    assert(values[2] == 3);
  }

  // Unsubscribing stops the corresponding notifications.
  heartRateService.UnsubscribeNotification(1);
  motionService.UnsubscribeNotification(1);
  motionService.UnsubscribeNotification(2);
  ResetBleState();
  heartRateService.OnNewHeartRateValue(72);
  motionService.OnNewStepCountValue(5);
  motionService.OnNewMotionValues(4, 5, 6);
  ExpectNoNotification();

  // Read requests still expose the current controller values.
  heartRateController.heartRate = 88;
  {
    os_mbuf response {};
    ble_gatt_access_ctxt context {&response};
    assert(heartRateService.OnHeartRateRequested(1, &context) == 0);
    assert(response.storage.size() == 2);
    assert(response.storage[0] == 0);
    assert(response.storage[1] == 88);
  }

  std::cout << "BLE notification update, connection, allocation and payload regressions passed\n";
}
