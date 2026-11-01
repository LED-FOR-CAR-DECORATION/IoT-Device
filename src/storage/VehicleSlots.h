#pragma once
#include <Arduino.h>
#include <atomic>
#include <freertos/semphr.h>

// Each slot can select only preset 0 or 1 from the firmware's approved catalogue.
class VehicleSlots {
public:
    static VehicleSlots& getInstance();
    void init();
    bool select(uint8_t slot, uint8_t preset);
    uint8_t preset(uint8_t slot) const { return slot < 5 ? selected[slot].load() : 0; }
    uint32_t revision() const { return changed.load(); }
    static const char* name(uint8_t slot);
private:
    std::atomic<uint8_t> selected[5]{};
    std::atomic<uint32_t> changed{0};
    SemaphoreHandle_t mutex = nullptr;
};
