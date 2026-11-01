#include "VehicleSlotEffect.h"
#include "drivers/LedDriver.h"
#include "storage/VehicleSlots.h"
#include "storage/DefaultCarPattern.h"

void VehicleSlotEffect::setSlot(VehicleCan::Display next) {
    const uint32_t latest = VehicleSlots::getInstance().preset(uint8_t(next));
    if (slot != next || revision != latest) { slot = next; revision = latest; restart(); }
}
void VehicleSlotEffect::update(const DeviceSettings&) {
    auto& led = LedDriver::getInstance();
    const uint8_t value = VehicleSlots::getInstance().preset(uint8_t(slot));
    const uint32_t elapsed = millis() - started;
    const int next = slot == VehicleCan::Display::Normal ? (elapsed / 300) % 2 : (elapsed / 200) % 4;
    if (frame == next) return;
    frame = next;
    if (slot == VehicleCan::Display::Normal) {
        if (value == 0) led.drawBitmap(0, 0, DEFAULT_CAR_PIXELS + next * 2048, 64, 32);
        else {
            // Approved monochrome variant of the existing car asset.
            for (int y = 0; y < 32; ++y) for (int x = 0; x < 64; ++x)
                led.drawPixel(x, y, DEFAULT_CAR_PIXELS[next * 2048 + y * 64 + x] ?
                              LedDriver::color565(0, 180, 220) : uint16_t(0));
        }
        return;
    }
    led.clear();
    if (next == 3) return;
    const uint16_t color = slot == VehicleCan::Display::Reverse ?
        LedDriver::color565(255, 255, 255) : LedDriver::color565(255, 140, 0);
    auto chevron = [&](int tip, bool right) {
        for (int dy = 0; dy <= 10; ++dy) for (int t = 0; t < (value ? 2 : 3); ++t) {
            int x = right ? tip - dy * 7 / 10 - t : tip + dy * 7 / 10 + t;
            led.drawPixel(x, 15 - dy, color); led.drawPixel(x, 16 + dy, color);
        }
    };
    if (slot == VehicleCan::Display::Hazard) {
        chevron(20, false); chevron(43, true);
        if (value || next >= 1) { chevron(6, false); chevron(57, true); }
    } else if (slot == VehicleCan::Display::Reverse) {
        // Upward flowing white chevrons, no dashboard text.
        for (int n = 0; n <= (value ? 2 : next); ++n) {
            int y = 26 - n * 8;
            led.drawLine(21, y, 32, y - 6, color);
            led.drawLine(32, y - 6, 43, y, color);
        }
    } else {
        const bool right = slot == VehicleCan::Display::Right;
        for (int n = 0; n <= (value ? 2 : next); ++n) chevron(right ? 14 + n * 17 : 49 - n * 17, right);
    }
}
