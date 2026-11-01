#pragma once

/**
 * @file pin_definitions.h
 * @brief Pin configuration for ESP32 Car LED Decoration Controller
 */

// HUB75 RGB LED Matrix Pins (DMA I2S Controller for ESP32)
#define PIN_HUB75_R1            25
#define PIN_HUB75_G1            26
#define PIN_HUB75_B1            27
#define PIN_HUB75_R2            14
#define PIN_HUB75_G2            12
#define PIN_HUB75_B2            13
#define PIN_HUB75_A             23
#define PIN_HUB75_B             19
#define PIN_HUB75_C             5
#define PIN_HUB75_D             17
#define PIN_HUB75_E             -1      // Not used for 64x32 panels
#define PIN_HUB75_LAT           4
#define PIN_HUB75_OE            15
#define PIN_HUB75_CLK           16

// Emergency Stop (E-Stop) Button (Pin NO -> GPIO 32, Pin C -> GND)
#define PIN_E_STOP              32

// On-board BOOT button, active LOW. Hold while firmware is running.
#define PIN_FACTORY_RESET       0

// SN65HVD230 TWAI interface; GPIO4/5 are already used by HUB75.
#define PIN_CAN_TX              21
#define PIN_CAN_RX              22

// Active buzzer via suitable driver/transistor, and 0..3.3V ADC1 LDR divider.
#define PIN_BUZZER              18
#define PIN_LDR                 34

// Only GPIO33 is an unassigned general-purpose output without boot/UART caveats.
// GPIO35/36/39: spare input-only. GPIO2: boot-strapping / possible on-board LED.
// Keep GPIO1/3 for USB-UART, GPIO6..11 for module flash. Full map: docs/PINOUT.md.
namespace BoardPins {
constexpr int used[] = {
    PIN_HUB75_R1, PIN_HUB75_G1, PIN_HUB75_B1, PIN_HUB75_R2, PIN_HUB75_G2, PIN_HUB75_B2,
    PIN_HUB75_A, PIN_HUB75_B, PIN_HUB75_C, PIN_HUB75_D, PIN_HUB75_LAT, PIN_HUB75_OE, PIN_HUB75_CLK,
    PIN_E_STOP, PIN_FACTORY_RESET, PIN_CAN_TX, PIN_CAN_RX, PIN_BUZZER, PIN_LDR
};
constexpr int count = sizeof(used) / sizeof(used[0]);
constexpr bool unique(int a, int b) {
    return a >= count - 1 ? true : b >= count ? unique(a + 1, a + 2) :
        used[a] != used[b] && unique(a, b + 1);
}
static_assert(unique(0, 1), "GPIO assigned to more than one peripheral");
static_assert(PIN_CAN_TX < 34 && PIN_BUZZER < 34, "Output cannot use input-only GPIO");
}
