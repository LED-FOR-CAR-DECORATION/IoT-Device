#include "VehicleOutputs.h"
#include "CarSignalService.h"
#include "StateManager.h"
#include "drivers/LedDriver.h"
#include "pin_definitions.h"
#include <Preferences.h>

VehicleOutputs& VehicleOutputs::getInstance() { static VehicleOutputs instance; return instance; }
void VehicleOutputs::init() {
    pinMode(PIN_BUZZER, OUTPUT); digitalWrite(PIN_BUZZER, LOW);
    pinMode(PIN_LDR, INPUT);
    Preferences prefs;
    if (prefs.begin("vehicle_cfg", true)) {
        const uint32_t encoded = prefs.getUInt("settings", 0x5600003c);
        uint16_t saved = encoded & 0xffff;
        limit = saved >= 6 && saved <= 195 ? saved : 60;
        ldr = (encoded & 0xff000000) == 0x56000000 && (encoded & 0x10000);
        prefs.end();
    }
}
bool VehicleOutputs::configure(uint16_t value, bool useLdr) {
    if (value < 6 || value > 195) return false;
    // One NVS blob commit prevents mixed limit/LDR settings across power loss.
    const uint32_t encoded = 0x56000000u | (uint32_t(useLdr) << 16) | value;
    Preferences prefs;
    if (!prefs.begin("vehicle_cfg", false)) return false;
    bool ok = prefs.putUInt("settings", encoded) == sizeof(encoded);
    prefs.end();
    if (ok) { limit = value; ldr = useLdr; }
    return ok;
}
void VehicleOutputs::update() {
    StateManager::getInstance().setEmergencyStopped(digitalRead(PIN_E_STOP) == LOW);
    const bool stop = StateManager::getInstance().isEmergencyStopped();
    LedDriver::getInstance().setEmergencyBlank(stop);
    const auto state = CarSignalService::getInstance().getSnapshot();
    bool on = speedWarning.update(state.known && state.fromCan, state.speed, stop,
                                  limit.load() * 10, millis());
    warning = speedWarning.isActive();
    digitalWrite(PIN_BUZZER, on ? HIGH : LOW);
    if (ldr.load() && millis() - lastLight >= 100) {
        lastLight = millis();
        const uint16_t sample = analogRead(PIN_LDR);
        filteredLight = lightStarted ? (filteredLight * 3 + sample) / 4 : sample;
        lightStarted = true;
        light = 20 + uint32_t(filteredLight) * 160 / 4095; // dark=20, bright=180
    }
}
