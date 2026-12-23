#pragma once
#include <stdint.h>
#include "display_effects.h"

namespace in12 {

struct BrightnessConfig {
    uint16_t thresholds[8] = {10, 20, 60, 90, 120, 160, 200, 250};
    uint8_t manual = 5; // 0..10, including off.
    bool autoMode = false;
    uint16_t hysteresis = 3; // ADC units on either side of each threshold.
};

class BrightnessControl {
    BrightnessConfig config_;
    uint8_t level_ = 5;
    bool measured_ = false;
public:
    bool configure(const BrightnessConfig& config);
    uint8_t update(uint16_t adc);
    uint8_t level() const { return level_; }
};

enum class ButtonEvent : uint8_t { none, shortPress, longPress };
struct ButtonEvents { ButtonEvent button1, button2; };

class Buttons {
    struct State {
        bool raw = false, stable = false, longSent = false;
        uint32_t rawSince = 0, heldSince = 0;
        ButtonEvent update(uint32_t nowMs, bool pressed);
    };
    State first_, second_;
public:
    static constexpr uint32_t debounceMs = 25;
    static constexpr uint32_t longPressMs = 700;
    // Supply normalized logical presses, independent of pin polarity.
    ButtonEvents update(uint32_t nowMs, bool pressed1, bool pressed2);
};

struct PreventionConfig {
    bool enabled = false;
    uint16_t minuteOfDay = 180; // 03:00 local time, no automatic start by default.
    uint16_t everyDays = 1;
    CathodeProgram program = {autoSelect, autoSelect, 1000, 900};
};

class PreventionScheduler {
    PreventionConfig config_;
    uint32_t lastDay_ = UINT32_MAX;
    bool eligibleDay(uint32_t day) const;
public:
    static constexpr uint32_t noDay = UINT32_MAX;
    bool configure(const PreventionConfig& config);
    // Pass ordinal local calendar day (days since 1970) and minute 0..1439.
    // Call markStarted only after the actual cathode service accepts the request.
    bool due(uint32_t localDay, uint16_t minuteOfDay, bool timeValid) const;
    const CathodeProgram& program() const { return config_.program; }
    void markStarted(uint32_t localDay);
    // Load the last successfully started local day from durable configuration.
    void restoreLastStartedDay(uint32_t day) { lastDay_ = day; }
    uint32_t lastStartedDay() const { return lastDay_; }
};

// Nominal energized ticks (25 us) per cathode, counting scheduled slot time.
// This object is owned by the display timer. Copy/read/reset with the same
// interrupt lock used for DisplayScan foreground operations.
class CathodeStats {
    uint64_t ticks_[4][10] = {};
public:
    // Word is the actual shifted display word and onTicks its scheduled duty.
    // No calls, allocation, or division in the timer ISR.
    inline __attribute__((always_inline)) void recordWord(uint16_t word, uint8_t onTicks) {
        uint16_t cathode = word & 0x03ff;
        if (!onTicks || onTicks >= 100 || !cathode || (cathode & (cathode - 1))) return;
        unsigned position;
        switch (word & 0x7800) {
            case 0x0800: position = 0; break;
            case 0x1000: position = 1; break;
            case 0x2000: position = 2; break;
            case 0x4000: position = 3; break;
            default: return;
        }
        unsigned digit = 0;
        while (!(cathode & 1)) { cathode >>= 1; ++digit; }
        ticks_[position][digit] += onTicks;
    }
    uint64_t ticks(unsigned position, unsigned digit) const {
        return position < 4 && digit < 10 ? ticks_[position][digit] : 0;
    }
    void reset() { *this = CathodeStats{}; }
};
}
