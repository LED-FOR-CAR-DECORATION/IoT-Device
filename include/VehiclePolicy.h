#pragma once
#include <stdint.h>
#include "VehicleCanProtocol.h"

// Testable timing logic. Speeds are in 0.1 km/h; no display-power dependency.
class SpeedWarning {
public:
    VEHICLE_CONSTEXPR bool update(bool valid, uint16_t speed, bool estop, uint16_t limit, uint32_t now) {
        if (!valid || estop || limit != previousLimit) {
            active = pending = false;
            previousLimit = limit;
        }
        if (!valid || estop) return false;
        if (active) {
            if (speed <= limit - 50) active = pending = false;
        } else if (speed > limit) {
            if (!pending) { pending = true; started = now; }
            if (uint32_t(now - started) >= 2000) { active = true; pending = false; beepStarted = now; }
        } else pending = false;
        if (!active) return false;
        return uint32_t(now - beepStarted) % 1000 < 250; // 250ms ON, 750ms OFF
    }
    VEHICLE_CONSTEXPR bool isActive() const { return active; }
private:
    bool active = false, pending = false;
    uint16_t previousLimit = 600;
    uint32_t started = 0, beepStarted = 0;
};
