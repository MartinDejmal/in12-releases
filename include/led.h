#pragma once
#include "alerts.h"

namespace in12 {
constexpr unsigned ws2812Pin = 14;
constexpr unsigned ws2812Count = 8;
constexpr unsigned ws2812Bytes = 3 * ws2812Count;
constexpr unsigned ws2812LatchUs = 300;

// The original firmware sets the Adafruit-style brightness to 100.
// Its internal multiplier is 101 and the stored channel is (RGB*101)>>8.
struct Ws2812Frame {
    uint8_t bytes[ws2812Bytes];
};
Ws2812Frame encodeWs2812(const LedPalette& palette);
bool sameWs2812(const Ws2812Frame& lhs, const Ws2812Frame& rhs);

enum class LedApplyResult {
    disabled, unchanged, applied, deferred, unsupportedCpu, displayRestartFailed
};

// The adapter sends one complete frame, only when its encoded bytes change.
// The backend must keep the display fully dark until after transmit() returns.
class LedOutputController {
public:
    template<class Output>
    LedApplyResult apply(const LedPalette& palette, bool& displayStarted,
                         bool allowDisplayPause, Output& output) {
        if (!output.enabled()) return LedApplyResult::disabled;
        const Ws2812Frame frame = encodeWs2812(palette);
        if (sent_ && sameWs2812(frame, last_)) return LedApplyResult::unchanged;
        if (!displayStarted || !allowDisplayPause) return LedApplyResult::deferred;
        if (!output.ready()) return LedApplyResult::unsupportedCpu;

        output.pauseDisplay();
        displayStarted = false;
        output.transmit(frame);
        last_ = frame;
        sent_ = true;
        displayStarted = output.resumeDisplay();
        return displayStarted ? LedApplyResult::applied : LedApplyResult::displayRestartFailed;
    }

private:
    Ws2812Frame last_{};
    bool sent_ = false;
};
}
