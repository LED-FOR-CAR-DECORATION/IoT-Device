#pragma once
#include "IEffect.h"
#include "VehicleCanProtocol.h"
#include "storage/StorageManager.h"
#include <vector>

class VehicleSlotEffect : public IEffect {
public:
    void init() override { restart(); }
    void restart() { started = millis(); frame = -1; }
    void setSlot(VehicleCan::Display next);
    void update(const DeviceSettings& settings) override;
    void clearCustomBuffer();
    const char* getName() const override { return "VEHICLE_SLOTS"; }
    EffectMode getMode() const override { return EffectMode::VEHICLE_SLOTS; }
private:
    VehicleCan::Display slot = VehicleCan::Display::Normal;
    uint32_t started = 0, revision = 0;
    int frame = -1;
    bool usingCustom = false;
    ProjectionHeader customHeader{};
    std::vector<uint16_t> customPixels;
};
