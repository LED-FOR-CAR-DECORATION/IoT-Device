#include <Arduino.h>
#include "config.h"
#include "utils/Logger.h"
#include "core/StateManager.h"
#include "storage/StorageManager.h"
#include "drivers/LedDriver.h"
#include "effects/EffectManager.h"
#include "network/BleManager.h"
#include "network/WifiManager.h"
#include "network/MqttManager.h"
#include "network/OtaManager.h"
#include "core/CarSignalService.h"
#include "core/FactoryReset.h"
#include "core/FactoryResetButton.h"
#include "core/VehicleOutputs.h"

#define TAG "MAIN"

// Task handles
TaskHandle_t ledTaskHandle = nullptr;
static FactoryResetButton factoryResetButton;
static bool canStarted = false;

// Hardware outputs run independently of blocking BLE/WiFi/flash operations.
void vehicleOutputTask(void*) {
    for (;;) {
        VehicleOutputs::getInstance().update();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

// Dedicated FreeRTOS Task for smooth LED rendering on Core 1
void ledTask(void* parameter) {
    LOG_I(TAG, "LED Render Task started on Core %d", xPortGetCoreID());
    TickType_t lastWakeTime = xTaskGetTickCount();
    const TickType_t frameDelay = pdMS_TO_TICKS(16); // ~60 FPS

    for (;;) {
        EffectManager::getInstance().update();
        vTaskDelayUntil(&lastWakeTime, frameDelay);
    }
}

void setup() {
    OtaManager::getInstance().earlyBoot();
    // 1. Initialize Logger
    Logger::init(115200);
    LOG_I(TAG, "=== %s v%s Starting ===", DEVICE_NAME, FIRMWARE_VERSION);

    // Finish destructive reset before any service can write user data.
    while (!FactoryReset::completePending()) delay(1000);
    pinMode(PIN_FACTORY_RESET, INPUT_PULLUP);

    // 2. Configure Hardware Emergency Stop (E-Stop)
    pinMode(PIN_E_STOP, INPUT_PULLUP);
    StateManager::getInstance().setEmergencyStopped(digitalRead(PIN_E_STOP) == LOW);

    // 3. Initialize State / Flash Storage
    StateManager::getInstance().init();

    // 4. Initialize File System Storage (SPIFFS for Character Projections - Flow 2)
    StorageManager::getInstance().init();

    // 5. Initialize Hardware Drivers (LED Matrix HUB75)
    LedDriver::getInstance().init();
    VehicleOutputs::getInstance().init();
    if (xTaskCreatePinnedToCore(vehicleOutputTask, "VehicleIO", 3072, nullptr, 3, nullptr, CORE_LED_RENDER) != pdPASS) {
        // Do not continue with unmonitored E-Stop/buzzer outputs.
        LedDriver::getInstance().setEmergencyBlank(true);
        digitalWrite(PIN_BUZZER, LOW);
        while (true) delay(1000);
    }

    // 6. Initialize Effects
    EffectManager::getInstance().init();

    // 7. Initialize Connectivity (BLE, WiFi, MQTT, OTA)
    BleManager::getInstance().init();
    WifiManager::getInstance().init();
    MqttManager::getInstance().init();
    OtaManager::getInstance().init();

    // Standard firmware starts CAN immediately. Demo builds gate it in loop().
#if !CARLED_OTA_CAN_DEMO
    CarSignalService::getInstance().init();
    canStarted = true;
#endif

    // 9. Spawn high-priority LED Render Task on Core 1
    xTaskCreatePinnedToCore(
        ledTask,
        "LedTask",
        STACK_SIZE_LED_TASK,
        nullptr,
        2,                  // Priority
        &ledTaskHandle,
        CORE_LED_RENDER     // Core 1
    );

    LOG_I(TAG, "System initialization complete. Running main loop on Core %d...", xPortGetCoreID());
}

void loop() {
    if (factoryResetButton.update(digitalRead(PIN_FACTORY_RESET) == LOW, millis())) {
        FactoryReset::request();
    }

    // 1. Receive CAN vehicle state and process fallback Serial commands.
#if CARLED_OTA_CAN_DEMO == 2
    if (!canStarted && OtaManager::getInstance().isDemoUpdateConfirmed()) {
        CarSignalService::getInstance().init();
        canStarted = true;
        LOG_I(TAG, "CAN demo enabled after OTA confirmation");
    }
#endif
    if (canStarted) {
        CarSignalService::getInstance().update();
    }

    // 2. Background polling on Core 0
    BleManager::getInstance().update();
    WifiManager::getInstance().update();
    // Each MQTT reconnect blocks this loop for up to 3 s and opens a socket; skip it
    // while OTA runs so the TLS handshake gets the memory and progress keeps flowing.
    if (!OtaManager::getInstance().isBusy()) MqttManager::getInstance().update();
    OtaManager::getInstance().update();

    // Periodic Telemetry Heartbeat (5s) for BLE and MQTT
    static unsigned long lastTelemetryTime = 0;
    unsigned long now = millis();
    if (now - lastTelemetryTime >= 5000) {
        lastTelemetryTime = now;
        String telemetry = StateManager::getInstance().getTelemetryJson();
        if (BleManager::getInstance().isConnected()) {
            BleManager::getInstance().sendStatusNotification(telemetry);
        }
        MqttManager::getInstance().publishStatus(telemetry.c_str());
    }

    vTaskDelay(pdMS_TO_TICKS(10));
}
