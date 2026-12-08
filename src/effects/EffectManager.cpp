#include "EffectManager.h"
#include "drivers/LedDriver.h"
#include "core/StateManager.h"
#include "core/CarSignalService.h"
#include "core/VehicleOutputs.h"
#include "storage/VehicleSlots.h"
#include "utils/Logger.h"
#include "network/OtaManager.h"

#define TAG "EFFECTS"

EffectManager& EffectManager::getInstance() {
    static EffectManager instance;
    return instance;
}

EffectManager::EffectManager() 
    : activeEffect(&customEffect), lastFrameTime(0), displayOverridden(false) {}

void EffectManager::init() {
    staticEffect.init();
    breathingEffect.init();
    rainbowEffect.init();
    chaseEffect.init();
    customEffect.init();
    marqueeEffect.init();
    turnSignalEffect.init();
    VehicleSlots::getInstance().init();
    vehicleSlotEffect.init();

    setMode(StateManager::getInstance().getSettings().currentMode);
    LOG_I(TAG, "Effect Manager initialized");
}

void EffectManager::setMode(EffectMode mode) {
    if (mode == EffectMode::VEHICLE_SLOTS && activeEffect == &vehicleSlotEffect) return;
    // Every BLE drawing packet selects CUSTOM_PRESET. Reinitializing the already
    // active custom effect would reload flash and erase all previous live strokes.
    if ((mode == EffectMode::CUSTOM_PRESET || mode == EffectMode::WELCOME_CAR) && activeEffect == &customEffect) return;
    switch (mode) {
        case EffectMode::VEHICLE_SLOTS:
            activeEffect = &vehicleSlotEffect;
            break;
        case EffectMode::STATIC_COLOR:
            activeEffect = &staticEffect;
            break;
        case EffectMode::BREATHING:
            activeEffect = &breathingEffect;
            break;
        case EffectMode::RAINBOW_WAVE:
            activeEffect = &rainbowEffect;
            break;
        case EffectMode::CHASE_FLOW:
            activeEffect = &chaseEffect;
            break;
        case EffectMode::WELCOME_CAR:
        case EffectMode::CUSTOM_PRESET:
            activeEffect = &customEffect;
            break;
        case EffectMode::MARQUEE_TEXT:
            activeEffect = &marqueeEffect;
            break;
        default:
            activeEffect = &customEffect;
            break;
    }

    if (activeEffect) {
        activeEffect->init();
        LOG_I(TAG, "Switched effect to: %s", activeEffect->getName());
    }
}

void EffectManager::nextMode() {
    uint8_t modeInt = static_cast<uint8_t>(StateManager::getInstance().getSettings().currentMode);
    modeInt++;
    if (modeInt > static_cast<uint8_t>(EffectMode::VEHICLE_SLOTS)) {
        modeInt = static_cast<uint8_t>(EffectMode::STATIC_COLOR);
    }

    EffectMode newMode = static_cast<EffectMode>(modeInt);
    StateManager::getInstance().setMode(newMode);
    setMode(newMode);
}

IEffect* EffectManager::getCurrentEffect() {
    return activeEffect;
}

void EffectManager::update() {
    DeviceSettings& settings = StateManager::getInstance().getSettings();
    LedDriver& led = LedDriver::getInstance();

    if (StateManager::getInstance().isEmergencyStopped() || !settings.powerOn) {
        led.setBrightness(0);
        displayOverridden = true;
        vehicleSlotEffect.restart();
        led.clear();
        led.show();
        return;
    }

    // The OTA TLS handshake needs ~50 KB of heap. While it runs, blank the panel and
    // free the projection frames (4 KB per frame). Blanking also removes the panel's
    // current draw while Wi-Fi and flash writes peak, so a weak 5 V supply does not
    // brown out. If the update fails, normal rendering (and brightness) resumes and the
    // projection effect reloads its frames from flash.
    if (OtaManager::getInstance().isBusy()) {
        if (!otaPaused) {
            otaPaused = true;
            led.setBrightness(0);
            led.clear();
            led.show();
            customEffect.clearFrames();
            vehicleSlotEffect.clearCustomBuffer();
            LOG_I("EFFECT", "OTA running: rendering paused, projection frames released (heap=%u maxBlock=%u)",
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
        }
        return;
    }
    if (otaPaused) {
        otaPaused = false;
        displayOverridden = true; // forces a full redraw below
        if (activeEffect) activeEffect->init();
    }

    // Set brightness
    led.setBrightness(VehicleOutputs::getInstance().brightness(settings.brightness));

    // CAN selects approved animation slots; speed is only consumed by the buzzer.
    const auto vehicle = CarSignalService::getInstance().getSnapshot();
    const auto selected = VehicleCan::display(vehicle);
    vehicleSlotEffect.setSlot(selected);
    if (selected != VehicleCan::Display::Normal) {
        displayOverridden = true;
        vehicleSlotEffect.update(settings);
        led.show();
        return;
    }

    if (displayOverridden) {
        customEffect.requestRedraw();
        displayOverridden = false;
    }

    // 2. Render active standard animation
    if (activeEffect) {
        activeEffect->update(settings);
    }

    led.show();
}
