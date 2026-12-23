#include "controls.h"

namespace in12 {

bool BrightnessControl::configure(const BrightnessConfig& config) {
    if (config.manual > 10 || config.hysteresis > 1023) return false;
    for (unsigned i = 0; i < 8; ++i) {
        if (config.thresholds[i] > 1023 || (i && config.thresholds[i] <= config.thresholds[i-1]))
            return false;
    }
    config_ = config;
    level_ = config.manual;
    measured_ = false;
    return true;
}

uint8_t BrightnessControl::update(uint16_t adc) {
    if (!config_.autoMode || adc > 1023) return level_;
    if (!measured_) {
        level_ = 1;
        while (level_ <= 8 && adc >= config_.thresholds[level_-1]) ++level_;
        measured_ = true;
        return level_;
    }
    // A configured threshold plus/minus hysteresis cannot exceed the ADC range.
    // At ADC extremes always allow the reachable endpoint of the range.
    while (level_ < 9) {
        unsigned upper = config_.thresholds[level_-1] + config_.hysteresis;
        if (upper > 1023) upper = 1023;
        if (adc < upper) break;
        ++level_;
    }
    while (level_ > 1) {
        int lower = int(config_.thresholds[level_-2]) - int(config_.hysteresis);
        if (lower < 1) lower = config_.thresholds[level_-2] ? 1 : 0;
        if (adc >= lower) break;
        --level_;
    }
    return level_;
}

ButtonEvent Buttons::State::update(uint32_t nowMs, bool pressed) {
    if (pressed != raw) {
        raw = pressed;
        rawSince = nowMs;
    }
    if (raw != stable && nowMs - rawSince >= debounceMs) {
        stable = raw;
        if (stable) {
            heldSince = rawSince;
            longSent = false;
        } else if (!longSent) {
            return rawSince - heldSince >= longPressMs ? ButtonEvent::longPress : ButtonEvent::shortPress;
        }
    }
    if (stable && raw && !longSent && nowMs - heldSince >= longPressMs) {
        longSent = true;
        return ButtonEvent::longPress;
    }
    return ButtonEvent::none;
}

ButtonEvents Buttons::update(uint32_t nowMs, bool pressed1, bool pressed2) {
    return {first_.update(nowMs, pressed1), second_.update(nowMs, pressed2)};
}

bool PreventionScheduler::configure(const PreventionConfig& config) {
    detail::CathodeRun validation;
    if (config.minuteOfDay >= 1440 || !config.everyDays || !validation.start(config.program))
        return false;
    config_ = config;
    return true;
}

bool PreventionScheduler::eligibleDay(uint32_t day) const {
    if (day == noDay) return false;
    return lastDay_ == noDay || (day > lastDay_ && day - lastDay_ >= config_.everyDays);
}

bool PreventionScheduler::due(uint32_t localDay, uint16_t minuteOfDay, bool timeValid) const {
    return config_.enabled && timeValid && minuteOfDay < 1440 &&
           minuteOfDay >= config_.minuteOfDay && eligibleDay(localDay);
}

void PreventionScheduler::markStarted(uint32_t localDay) {
    if (eligibleDay(localDay)) lastDay_ = localDay;
}
}
