#pragma once
#include <stdint.h>

namespace in12 {
enum class AlarmMode : uint8_t { off=0, always=1, once=2 };
enum class SignalInterval : uint8_t { off=0, hour=60, halfHour=30, quarterHour=15, tenMinutes=10, fiveMinutes=5 };
struct AlarmConfig {
    AlarmMode mode = AlarmMode::off;
    uint16_t minuteOfDay = 0;
    uint8_t weekdays = 0x7f; // Always only, ISO Monday bit 0 through Sunday bit 6.
    uint16_t sound = 0; // 0 = No sound.
    uint8_t volume = 0; // 0..30.
};
struct SignalConfig {
    SignalInterval interval = SignalInterval::off;
    uint16_t sound = 0;
    uint8_t volume = 0;
    bool speakHour = false;
};
struct AlertConfig {
    AlarmConfig alarms[3];
    SignalConfig signal;
    uint16_t alarmSounds = 0, signalSounds = 0; // Available audio track counts, separate limits.
};
struct AlertEvents {
    uint8_t alarmMask; // Bits 0..2.
    bool signal;
};
struct AlertState {
    uint32_t lastAlarmDay[3] = {UINT32_MAX, UINT32_MAX, UINT32_MAX};
    uint64_t lastSignalMinute = UINT64_MAX;
    uint8_t onceConsumedMask = 0;
};
class AlertScheduler {
    AlertConfig config_;
    AlertState state_;
public:
    bool configure(const AlertConfig& config);
    // Events occur when polled during the configured local minute. Skipped minutes are not replayed.
    AlertEvents poll(uint32_t localDay, uint16_t minuteOfDay, bool validTime);
    const AlertConfig& config() const { return config_; }
    const AlertState& state() const { return state_; }
    bool restoreState(const AlertState& state);
    bool rearmOnce(unsigned index);
};

struct RgbColor { uint8_t red, green, blue; };
class LedPalette {
    RgbColor colors_[8] = {};
public:
    static constexpr unsigned size = 8;
    bool set(unsigned index, unsigned red, unsigned green, unsigned blue);
    // Accept exactly #RRGGBB, case-insensitive hex.
    bool setHex(unsigned index, const char* text);
    RgbColor color(unsigned index) const;
};
}
