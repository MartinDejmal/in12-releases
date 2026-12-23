#pragma once
#include "led.h"

#ifdef IN12_ENABLE_WS2812
#include <Arduino.h>
#include <interrupts.h>
#include "display.h"
#endif

namespace in12 {
#ifdef IN12_ENABLE_WS2812
namespace led_esp_detail {
inline __attribute__((always_inline)) uint32_t cycles() {
    uint32_t value;
    asm volatile("rsr %0,ccount" : "=a"(value));
    return value;
}

// No allocation, delay functions, flash access or calls inside this loop.
// The caller has stopped Timer1 and blanked the digitron output registers.
static void IRAM_ATTR __attribute__((noinline)) sendRaw(const uint8_t* bytes, uint32_t zeroHigh,
                                                       uint32_t oneHigh, uint32_t bitPeriod) {
    const uint32_t pinMask = 1u << ws2812Pin;
    uint32_t rise = cycles() - bitPeriod;
    for (unsigned byte = 0; byte < ws2812Bytes; ++byte) {
        const uint8_t value = bytes[byte];
        for (unsigned bit = 0x80; bit; bit >>= 1) {
            const uint32_t high = value & bit ? oneHigh : zeroHigh;
            while (uint32_t(cycles() - rise) < bitPeriod) {}
            rise = cycles();
            GPOS = pinMask;
            while (uint32_t(cycles() - rise) < high) {}
            GPOC = pinMask;
        }
    }
    while (uint32_t(cycles() - rise) < bitPeriod) {}
}

struct Backend {
    uint32_t cpuMHz = 0;

    bool enabled() const { return true; }
    bool ready() {
        cpuMHz = ESP.getCpuFreqMHz();
        return cpuMHz == 80 || cpuMHz == 160;
    }
    void pauseDisplay() { stopDisplay(); }
    void transmit(const Ws2812Frame& frame) {
        GPOC = 1u << ws2812Pin;
        pinMode(ws2812Pin, OUTPUT);
        GPOC = 1u << ws2812Pin;
        delayMicroseconds(ws2812LatchUs);
        const uint32_t scale = cpuMHz == 80 ? 1u : 2u;
        {
            esp8266::InterruptLock lock;
            sendRaw(frame.bytes, 32u * scale, 64u * scale, 100u * scale);
        }
        // Keep low for latch, with interrupts restored before waiting.
        delayMicroseconds(ws2812LatchUs);
    }
    bool resumeDisplay() { return startDisplay(); }
};
}
#endif

class LedEspOutput {
public:
    LedApplyResult apply(const LedPalette& palette, bool& displayStarted,
                         bool allowDisplayPause) {
#ifdef IN12_ENABLE_WS2812
        led_esp_detail::Backend output;
        return controller_.apply(palette, displayStarted,
                                 allowDisplayPause && !cathodeServiceRunning(), output);
#else
        (void)palette;
        (void)displayStarted;
        (void)allowDisplayPause;
        return LedApplyResult::disabled;
#endif
    }

private:
#ifdef IN12_ENABLE_WS2812
    LedOutputController controller_;
#endif
};
}
