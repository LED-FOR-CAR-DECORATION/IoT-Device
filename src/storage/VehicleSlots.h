#pragma once
#include <Arduino.h>
#include <atomic>
#include <vector>
#include <freertos/semphr.h>
#include "StorageManager.h"

// Manages the 5 CAN vehicle slots (0=idle, 1=left, 2=right, 3=hazard, 4=reverse):
// - Legacy built-in preset selector (0 or 1)
// - Optional custom RGB565 pixel/GIF pattern stored in SPIFFS (max 4 frames per slot)
//   for slots 1..4; when absent, VehicleSlotEffect falls back to built-in arrows.
class VehicleSlots {
public:
    static constexpr uint8_t SLOT_COUNT = 5;
    static constexpr uint8_t MAX_CUSTOM_SLOT_FRAMES = 4;

    static VehicleSlots& getInstance();
    void init();
    bool select(uint8_t slot, uint8_t preset);
    uint8_t preset(uint8_t slot) const { return slot < SLOT_COUNT ? selected[slot].load() : 0; }
    uint32_t revision() const { return changed.load(); }

    bool hasCustomImage(uint8_t slot) const {
        return slot >= 1 && slot < SLOT_COUNT && customPresent[slot].load();
    }
    bool saveCustomImage(uint8_t slot, const ProjectionHeader& header, const uint8_t* rawData, size_t dataSize);
    bool loadCustomImage(uint8_t slot, ProjectionHeader& outHeader, std::vector<uint8_t>& outData);
    bool clearCustomImage(uint8_t slot);
    bool clearAllCustomImages();

    static const char* name(uint8_t slot);
    static int slotFromName(const char* slotName);
    static const char* customImagePath(uint8_t slot);

private:
    std::atomic<uint8_t> selected[SLOT_COUNT]{};
    std::atomic<bool> customPresent[SLOT_COUNT]{};
    std::atomic<uint32_t> changed{0};
    SemaphoreHandle_t mutex = nullptr;
};
