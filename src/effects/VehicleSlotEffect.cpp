#include "VehicleSlotEffect.h"
#include "drivers/LedDriver.h"
#include "storage/VehicleSlots.h"
#include "storage/DefaultCarPattern.h"
#include <string.h>

void VehicleSlotEffect::clearCustomBuffer() {
    std::vector<uint16_t>().swap(customPixels);
    usingCustom = false;
    frame = -1;
}

void VehicleSlotEffect::setSlot(VehicleCan::Display next) {
    auto& slots = VehicleSlots::getInstance();
    const uint32_t latest = slots.revision();
    if (slot == next && revision == latest) return;

    slot = next;
    revision = latest;
    restart();

    if (next == VehicleCan::Display::Normal) {
        // Release custom CAN image RAM while driving normally so heap stays free.
        clearCustomBuffer();
        return;
    }

    const uint8_t slotIdx = static_cast<uint8_t>(next);
    if (slots.hasCustomImage(slotIdx)) {
        ProjectionHeader hdr{};
        std::vector<uint8_t> rawBytes;
        if (slots.loadCustomImage(slotIdx, hdr, rawBytes)) {
            const size_t pixelCount = static_cast<size_t>(hdr.frameCount) * hdr.width * hdr.height;
            customHeader = hdr;
            customPixels.resize(pixelCount);
            memcpy(customPixels.data(), rawBytes.data(), pixelCount * sizeof(uint16_t));
            usingCustom = true;
            return;
        }
    }

    clearCustomBuffer();
}

void VehicleSlotEffect::update(const DeviceSettings&) {
    auto& led = LedDriver::getInstance();
    const uint32_t elapsed = millis() - started;

    // 1. Custom user-uploaded image/GIF for this CAN slot (slots 1..4)
    if (usingCustom && slot != VehicleCan::Display::Normal &&
        customHeader.frameCount > 0 && !customPixels.empty()) {
        int next = 0;
        if (customHeader.frameCount > 1) {
            const uint32_t delayMs = customHeader.frameDelayMs >= 20 ? customHeader.frameDelayMs : 200;
            next = static_cast<int>((elapsed / delayMs) % customHeader.frameCount);
        }
        if (frame == next) return;
        frame = next;

        const size_t framePixels = static_cast<size_t>(customHeader.width) * customHeader.height;
        const size_t offset = static_cast<size_t>(next) * framePixels;
        if (offset + framePixels <= customPixels.size()) {
            if (customHeader.width < led.getWidth() || customHeader.height < led.getHeight()) {
                led.clear();
            }
            const int16_t ox = (led.getWidth() - customHeader.width) / 2;
            const int16_t oy = (led.getHeight() - customHeader.height) / 2;
            led.drawBitmap(ox, oy, customPixels.data() + offset, customHeader.width, customHeader.height);
        }
        return;
    }

    // 2. Fallback: built-in firmware pattern / directional arrows
    const uint8_t value = VehicleSlots::getInstance().preset(uint8_t(slot));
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
