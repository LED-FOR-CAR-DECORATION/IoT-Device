#pragma once
#include <Arduino.h>
#include <atomic>
#include "VehiclePolicy.h"

class VehicleOutputs {
public:
    static VehicleOutputs& getInstance();
    void init();
    void update(); // Dedicated short-period task, independent of networking.
    bool configure(uint16_t limitKmh, bool ldr);
    uint16_t getLimit() const { return limit.load(); }
    bool ldrEnabled() const { return ldr.load(); }
    bool warningActive() const { return warning.load(); }
    uint8_t brightness(uint8_t manual) const { return ldr.load() ? light.load() : manual; }
private:
    std::atomic<uint16_t> limit{60};
    std::atomic<bool> ldr{false}, warning{false};
    std::atomic<uint8_t> light{180};
    SpeedWarning speedWarning;
    uint32_t lastLight = 0;
    uint16_t filteredLight = 0;
    bool lightStarted = false;
};
