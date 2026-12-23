#include "alerts.h"

namespace in12 {
namespace {
bool validInterval(SignalInterval interval) {
    switch (interval) {
        case SignalInterval::off: case SignalInterval::hour: case SignalInterval::halfHour:
        case SignalInterval::quarterHour: case SignalInterval::tenMinutes: case SignalInterval::fiveMinutes:
            return true;
    }
    return false;
}

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
}

bool AlertScheduler::configure(const AlertConfig& config) {
    for (const auto& alarm : config.alarms) {
        if (unsigned(alarm.mode) > unsigned(AlarmMode::once) || alarm.minuteOfDay >= 1440 ||
            (alarm.weekdays & 0x80) || alarm.sound > config.alarmSounds || alarm.volume > 30) return false;
    }
    if (!validInterval(config.signal.interval) || config.signal.sound > config.signalSounds ||
        config.signal.volume > 30) return false;
    for (unsigned i = 0; i < 3; ++i) {
        const bool changed = config_.alarms[i].mode != AlarmMode::once ||
                             config.alarms[i].minuteOfDay != config_.alarms[i].minuteOfDay;
        if (config.alarms[i].mode != AlarmMode::once || changed)
            state_.onceConsumedMask &= ~(1u << i);
        if (config.alarms[i].mode == AlarmMode::once && changed)
            state_.lastAlarmDay[i] = UINT32_MAX;
    }
    config_ = config;
    return true;
}

AlertEvents AlertScheduler::poll(uint32_t localDay, uint16_t minuteOfDay, bool validTime) {
    AlertEvents events{};
    if (!validTime || localDay == UINT32_MAX || minuteOfDay >= 1440) return events;
    for (unsigned i = 0; i < 3; ++i) {
        const AlarmConfig& alarm = config_.alarms[i];
        const uint8_t bit = 1u << i;
        // Unix epoch 1970-01-01 is Thursday, ISO index 3.
        const unsigned weekday = (localDay % 7 + 3) % 7;
        if (alarm.mode == AlarmMode::always && !(alarm.weekdays & (1u << weekday))) continue;
        if (alarm.mode == AlarmMode::off || minuteOfDay != alarm.minuteOfDay ||
            (alarm.mode == AlarmMode::once && (state_.onceConsumedMask & bit)) ||
            (state_.lastAlarmDay[i] != UINT32_MAX && localDay <= state_.lastAlarmDay[i])) continue;
        state_.lastAlarmDay[i] = localDay;
        if (alarm.mode == AlarmMode::once) state_.onceConsumedMask |= bit;
        events.alarmMask |= bit;
    }
    const unsigned interval = unsigned(config_.signal.interval);
    if (interval && minuteOfDay % interval == 0) {
        const uint64_t key = uint64_t(localDay) * 1440 + minuteOfDay;
        if (state_.lastSignalMinute == UINT64_MAX || key > state_.lastSignalMinute) {
            state_.lastSignalMinute = key;
            events.signal = true;
        }
    }
    return events;
}

bool AlertScheduler::restoreState(const AlertState& state) {
    constexpr uint64_t maxMinute = uint64_t(UINT32_MAX-1) * 1440 + 1439;
    if ((state.onceConsumedMask & ~7u) ||
        (state.lastSignalMinute != UINT64_MAX && state.lastSignalMinute > maxMinute)) return false;
    state_ = state;
    return true;
}

bool AlertScheduler::rearmOnce(unsigned index) {
    if (index >= 3 || config_.alarms[index].mode != AlarmMode::once) return false;
    state_.onceConsumedMask &= ~(1u << index);
    state_.lastAlarmDay[index] = UINT32_MAX;
    return true;
}

bool LedPalette::set(unsigned index, unsigned red, unsigned green, unsigned blue) {
    if (index >= size || red > 255 || green > 255 || blue > 255) return false;
    colors_[index] = {uint8_t(red), uint8_t(green), uint8_t(blue)};
    return true;
}

bool LedPalette::setHex(unsigned index, const char* text) {
    if (!text || text[0] != '#') return false;
    unsigned values[3];
    ++text;
    for (unsigned i = 0; i < 3; ++i) {
        int hi = hexDigit(*text++);
        if (hi < 0) return false;
        int lo = hexDigit(*text++);
        if (lo < 0) return false;
        values[i] = unsigned(16 * hi + lo);
    }
    return !*text && set(index, values[0], values[1], values[2]);
}

RgbColor LedPalette::color(unsigned index) const {
    return index < size ? colors_[index] : RgbColor{};
}
}
