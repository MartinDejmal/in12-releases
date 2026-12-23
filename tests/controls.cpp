#include "controls.h"
#include <cassert>
using namespace in12;

static void testBrightness() {
    BrightnessControl control;
    BrightnessConfig c;
    assert(control.update(1023) == 5);
    c.manual = 0;
    assert(control.configure(c));
    assert(control.update(300) == 0);
    c.manual = 11;
    assert(!control.configure(c));
    assert(control.level() == 0);
    c.autoMode = true;
    c.manual = 5;
    c.hysteresis = 0;
    assert(control.configure(c));
    for (unsigned adc = 0; adc <= 1023; ++adc) {
        uint8_t expected = 1;
        for (auto threshold : c.thresholds) if (adc >= threshold) ++expected;
        assert(control.update(adc) == expected);
    }
    for (int adc = 1023; adc >= 0; --adc) {
        uint8_t expected = 1;
        for (auto threshold : c.thresholds) if (adc >= threshold) ++expected;
        assert(control.update(adc) == expected);
    }
    c.hysteresis = 3;
    assert(control.configure(c));
    assert(control.update(1024) == 5); // Invalid ADC sample keeps fallback/current value.
    assert(control.update(9) == 1);
    assert(control.update(12) == 1);
    assert(control.update(13) == 2);
    assert(control.update(7) == 2);
    assert(control.update(6) == 1);
    assert(control.update(1023) == 9);
    assert(control.update(0) == 1);
    c.thresholds[2] = 20;
    assert(!control.configure(c));
    assert(control.update(1023) == 9);
    c.thresholds[2] = 60;
    c.thresholds[0] = 0;
    c.hysteresis = 0;
    assert(control.configure(c));
    assert(control.update(0) == 2);
    assert(control.update(30) == 3);
    assert(control.update(0) == 2);
    c.hysteresis = 1023;
    assert(control.configure(c));
    assert(control.update(1) == 2);
    assert(control.update(1023) == 9);
    assert(control.update(0) == 2);
}

static void testButtons() {
    Buttons b;
    using E = ButtonEvent;
    assert(b.update(0, false, false).button1 == E::none);
    assert(b.update(10, true, false).button1 == E::none);
    assert(b.update(19, false, false).button1 == E::none);
    assert(b.update(27, true, false).button1 == E::none);
    assert(b.update(52, true, false).button1 == E::none);
    assert(b.update(80, false, true).button1 == E::none);
    assert(b.update(95, true, true).button1 == E::none);
    assert(b.update(100, false, true).button1 == E::none);
    assert(b.update(125, false, true).button1 == E::shortPress);
    assert(b.update(780, false, true).button2 == E::longPress);
    assert(b.update(900, false, true).button2 == E::none);
    assert(b.update(910, false, false).button2 == E::none);
    assert(b.update(935, false, false).button2 == E::none);

    Buttons simultaneous;
    assert(simultaneous.update(100, true, true).button1 == E::none);
    simultaneous.update(125, true, true);
    auto event = simultaneous.update(800, true, true);
    assert(event.button1 == E::longPress && event.button2 == E::longPress);
    event = simultaneous.update(801, true, true);
    assert(event.button1 == E::none && event.button2 == E::none);

    Buttons wrap;
    wrap.update(UINT32_MAX-40, true, false);
    wrap.update(UINT32_MAX-15, true, false);
    assert(wrap.update(15, false, false).button1 == E::none);
    assert(wrap.update(40, false, false).button1 == E::shortPress);
    Buttons delayed;
    delayed.update(50,true,false);
    delayed.update(100,true,false);
    delayed.update(800,false,false);
    assert(delayed.update(825,false,false).button1 == E::longPress);
}

static void testPrevention() {
    PreventionScheduler s;
    PreventionConfig c;
    assert(!s.due(20000, 180, true));
    c.enabled = true;
    assert(s.configure(c));
    assert(s.program().durationSeconds == 900);
    assert(!s.due(20000, 180, false));
    assert(!s.due(20000, 179, true));
    assert(!s.due(20000, 1440, true));
    assert(!s.due(UINT32_MAX, 180, true));
    assert(s.due(20000, 180, true));
    assert(s.due(20000, 181, true)); // A refusal by the service does not consume today's run.
    s.markStarted(20000);
    assert(!s.due(20000, 180, true));
    assert(!s.due(20000, 1200, true));
    assert(!s.due(19999, 900, true));
    assert(!s.due(20001, 179, true));
    assert(s.due(20001, 181, true));
    c.everyDays = 3;
    assert(s.configure(c));
    assert(!s.due(20002, 180, true));
    assert(s.due(20003, 1400, true));
    assert(s.due(20010, 500, true)); // Clock advanced several days, one catch-up today.
    s.markStarted(20010);
    assert(!s.due(20004, 1000, true)); // Clock returned, never repeat previous days.
    assert(!s.due(20012, 180, true));
    assert(s.due(20013, 180, true));
    uint32_t saved = s.lastStartedDay();
    PreventionScheduler restarted;
    assert(restarted.configure(c));
    restarted.restoreLastStartedDay(saved);
    assert(!restarted.due(20010, 1300, true));
    assert(restarted.due(20013, 180, true));
    c.everyDays = 0;
    assert(!restarted.configure(c));
    c.everyDays = 1;
    c.minuteOfDay = 1440;
    assert(!restarted.configure(c));
    c.minuteOfDay = 180;
    c.program.durationSeconds = 12;
    assert(!restarted.configure(c));
    c.program.durationSeconds = 900;
    c.enabled = false;
    assert(restarted.configure(c));
    assert(!restarted.due(20013, 180, true));
}

static void testStats() {
    CathodeStats stats;
    for (unsigned position = 0; position < 4; ++position) {
        for (unsigned digit = 0; digit < 10; ++digit) {
            uint16_t word = (0x0800u << position) | (1u << digit);
            unsigned duty = 9+digit;
            stats.recordWord(word | 0x0400, duty);
            stats.recordWord(word, duty);
            assert(stats.ticks(position,digit) == 2*duty);
        }
    }
    stats.recordWord(0x0801, 0);
    stats.recordWord(0x0801, 100);
    stats.recordWord(0x7801, 99);
    stats.recordWord(0x0803, 99);
    stats.recordWord(0x0800, 99);
    stats.recordWord(0x0401, 99);
    assert(stats.ticks(0,0) == 18);
    assert(stats.ticks(4,0) == 0);
    assert(stats.ticks(0,10) == 0);
    for (uint32_t count = 0; count < 45000000; ++count) stats.recordWord(0x0801,99);
    assert(stats.ticks(0,0) == 4455000018ull); // Longer than a uint32_t lifetime.
    stats.reset();
    for (unsigned position = 0; position < 4; ++position)
        for (unsigned digit = 0; digit < 10; ++digit)
            assert(stats.ticks(position,digit) == 0);
}

int main() {
    testBrightness();
    testButtons();
    testPrevention();
    testStats();
}
