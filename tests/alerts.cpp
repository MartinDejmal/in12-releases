#include "alerts.h"
#include <cassert>
using namespace in12;

static void testAlerts() {
    AlertScheduler scheduler;
    AlertConfig config;
    assert(!scheduler.poll(20000,0,true).alarmMask);
    assert(!scheduler.poll(20000,0,true).signal);
    config.alarmSounds = 3;
    config.alarms[0].mode = AlarmMode::always;
    config.alarms[0].minuteOfDay = 150; // DST repeated 02:30.
    config.alarms[0].sound = 3;
    config.alarms[0].volume = 30;
    config.alarms[1].mode = AlarmMode::once;
    config.alarms[1].minuteOfDay = 150;
    config.signal.interval = SignalInterval::halfHour;
    config.signalSounds = 1;
    config.signal.sound = 1;
    assert(scheduler.configure(config));
    auto events = scheduler.poll(20000,150,false);
    assert(!events.alarmMask && !events.signal);
    events = scheduler.poll(20000,150,true);
    assert(events.alarmMask == 3 && events.signal);
    events = scheduler.poll(20000,150,true);
    assert(!events.alarmMask && !events.signal);
    events = scheduler.poll(20000,180,true);
    assert(!events.alarmMask && events.signal);
    events = scheduler.poll(20000,120,true);
    assert(!events.alarmMask && !events.signal);
    events = scheduler.poll(20000,150,true);
    assert(!events.alarmMask && !events.signal);
    events = scheduler.poll(20001,151,true);
    assert(!events.alarmMask && !events.signal); // skipped minute, no catchup.
    events = scheduler.poll(20002,150,true);
    assert(events.alarmMask == 1 && events.signal);
    assert(scheduler.configure(config)); // Re-applying same config preserves once consumption.
    events = scheduler.poll(20003,150,true);
    assert(events.alarmMask == 1 && events.signal);
    AlertScheduler rebooted;
    assert(rebooted.configure(config));
    assert(rebooted.restoreState(scheduler.state()));
    events = rebooted.poll(20003,150,true);
    assert(!events.alarmMask && !events.signal);
    events = rebooted.poll(19999,150,true);
    assert(!events.alarmMask && !events.signal);
    assert(rebooted.rearmOnce(1));
    events = rebooted.poll(20004,150,true);
    assert(events.alarmMask == 3 && events.signal);
    assert(rebooted.rearmOnce(1)); // Explicit rearm starts a new one-shot, even today.
    events = rebooted.poll(20004,150,true);
    assert(events.alarmMask == 2 && !events.signal);
    assert(!rebooted.poll(20004,150,true).alarmMask);
    assert(!rebooted.rearmOnce(0));
    assert(!rebooted.rearmOnce(3));
    config.alarms[1].minuteOfDay = 151;
    assert(rebooted.configure(config));
    events = rebooted.poll(20004,151,true);
    assert(events.alarmMask == 2 && !events.signal);
    config.alarms[1].mode = AlarmMode::off;
    assert(rebooted.configure(config));
    config.alarms[1].mode = AlarmMode::once;
    assert(rebooted.configure(config));
    assert(rebooted.poll(20004,151,true).alarmMask == 2);
    assert(!rebooted.poll(20004,151,true).alarmMask);
    config.alarms[1].minuteOfDay = 1440;
    assert(!rebooted.configure(config));
    config.alarms[1].minuteOfDay = 151;
    config.alarms[0].volume = 31;
    assert(!rebooted.configure(config));
    config.alarms[0].volume = 30;
    config.alarms[0].sound = 4;
    assert(!rebooted.configure(config));
    config.alarms[0].sound = 3;
    config.signal.interval = SignalInterval(1);
    assert(!rebooted.configure(config));
    config.signal.interval = SignalInterval::fiveMinutes;
    config.signal.sound = 2;
    assert(!rebooted.configure(config));
    AlertState invalid;
    invalid.onceConsumedMask = 8;
    assert(!rebooted.restoreState(invalid));
    invalid.onceConsumedMask = 0;
    invalid.lastSignalMinute = UINT64_MAX-1;
    assert(!rebooted.restoreState(invalid));
}

static void testSignalIntervals() {
    const SignalInterval intervals[] = {SignalInterval::hour, SignalInterval::halfHour,
        SignalInterval::quarterHour, SignalInterval::tenMinutes, SignalInterval::fiveMinutes};
    for (auto interval : intervals) {
        AlertScheduler scheduler;
        AlertConfig config;
        config.signal.interval = interval;
        assert(scheduler.configure(config));
        unsigned count = 0;
        for (unsigned minute = 0; minute < 1440; ++minute) {
            if (scheduler.poll(10000000, minute, true).signal) ++count;
            assert(!scheduler.poll(10000000, minute, true).signal);
        }
        assert(count == 1440 / unsigned(interval));
        assert(scheduler.poll(10000001,0,true).signal);
    }
}

static void testWeekdays() {
    AlertScheduler scheduler;
    AlertConfig config;
    config.alarms[0].mode = AlarmMode::always;
    config.alarms[0].weekdays = 1u << 3; // Thursday 1970-01-01 and following Thursdays.
    config.alarms[1].mode = AlarmMode::always;
    config.alarms[1].weekdays = (1u << 0) | (1u << 6); // Mondays and Sundays.
    config.alarms[2].mode = AlarmMode::once;
    config.alarms[2].weekdays = 0; // Once does not depend on weekday.
    assert(scheduler.configure(config));
    for (unsigned day = 0; day < 14; ++day) {
        unsigned weekday = (day + 3) % 7;
        unsigned expected = weekday == 3 ? 1 : 0;
        if (weekday == 0 || weekday == 6) expected |= 2;
        if (!day) expected |= 4;
        assert(scheduler.poll(day,0,true).alarmMask == expected);
        assert(!scheduler.poll(day,0,true).alarmMask);
    }
    config.alarms[0].weekdays = 128;
    assert(!scheduler.configure(config));
    config.alarms[0].weekdays = 0;
    assert(scheduler.configure(config));
    assert(!scheduler.poll(14,0,true).alarmMask);
}

static void testLed() {
    LedPalette palette;
    assert(palette.color(0).red == 0);
    for (unsigned i = 0; i < LedPalette::size; ++i) {
        assert(palette.set(i,i,255-i,128));
        const auto color = palette.color(i);
        assert(color.red == i && color.green == 255-i && color.blue == 128);
    }
    assert(!palette.set(8,0,0,0));
    assert(!palette.set(0,256,1,1));
    assert(!palette.set(0,1,256,1));
    assert(!palette.set(0,1,1,256));
    assert(palette.color(0).green == 255);
    assert(palette.setHex(0,"#aBc123"));
    const auto color = palette.color(0);
    assert(color.red == 171 && color.green == 193 && color.blue == 35);
    assert(!palette.setHex(0,nullptr));
    assert(!palette.setHex(0,"#"));
    assert(!palette.setHex(0,"#f"));
    assert(!palette.setHex(0,"#aabbc"));
    assert(!palette.setHex(0,"#aabbcc "));
    assert(!palette.setHex(0,"#aabbcx"));
    assert(palette.color(0).red == color.red);
}

int main() {
    testAlerts();
    testSignalIntervals();
    testWeekdays();
    testLed();
}
