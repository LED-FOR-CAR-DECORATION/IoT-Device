#pragma once

#include "IEffect.h"
#include "StaticColorEffect.h"
#include "BreathingEffect.h"
#include "RainbowEffect.h"
#include "ChaseEffect.h"
#include "CustomProjectionEffect.h"
#include "MarqueeTextEffect.h"
#include "TurnSignalEffect.h"
#include "VehicleSlotEffect.h"
#include <vector>
#include <memory>

class EffectManager {
public:
    static EffectManager& getInstance();

    void init();
    void update();
    void setMode(EffectMode mode);
    void nextMode();
    IEffect* getCurrentEffect();
    CustomProjectionEffect& getCustomEffect() { return customEffect; }
    MarqueeTextEffect& getMarqueeEffect() { return marqueeEffect; }
    TurnSignalEffect& getTurnSignalEffect() { return turnSignalEffect; }

private:
    EffectManager();

    std::vector<std::unique_ptr<IEffect>> effects;
    IEffect* activeEffect;
    StaticColorEffect staticEffect;
    BreathingEffect breathingEffect;
    RainbowEffect rainbowEffect;
    ChaseEffect chaseEffect;
    CustomProjectionEffect customEffect;
    MarqueeTextEffect marqueeEffect;
    TurnSignalEffect turnSignalEffect;
    VehicleSlotEffect vehicleSlotEffect;

    unsigned long lastFrameTime;
    bool displayOverridden;
    bool otaPaused = false;
};
