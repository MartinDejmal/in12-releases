#include "display_view.h"
#include <Arduino.h>
#include <interrupts.h>

namespace in12 {
namespace {
struct Pins {
    inline __attribute__((always_inline)) void set(unsigned pin, bool high) {
        if (high) GPOS = 1u << pin;
        else GPOC = 1u << pin;
    }
};
Pins pins;
DisplayScan scan;
CathodeStats stats;
bool running = false;

void IRAM_ATTR refresh() {
    scan.tick(pins, &stats);
}
}

// Latch zero even on a rescue boot. Do not start the timer or scan tubes.
void blankAtBoot() {
    if (running) return;
    GPOC = (1u << dataPin) | (1u << clockPin) | (1u << latchPin);
    pinMode(latchPin, OUTPUT);
    pinMode(clockPin, OUTPUT);
    pinMode(dataPin, OUTPUT);
    scan.reset(pins);
}

bool startDisplay() {
    if (running) return true;
    if (timer1_enabled()) return false;
    blankAtBoot();
    timer1_isr_init();
    timer1_attachInterrupt(refresh);
    timer1_enable(TIM_DIV16, TIM_EDGE, TIM_LOOP);
    timer1_write(5 * tickUs);
    running = true;
    return true;
}

void showDisplay(const DisplayFrame& frame, unsigned speed) {
    if (!running) return;
    esp8266::InterruptLock lock;
    scan.submit(frame, speed);
}

void showPairDigits(uint16_t code, bool colon) {
    if (!running || code > 9999) return;
    esp8266::InterruptLock lock;
    scan.pairDigits(code,colon);
}

bool startCathodeService(const CathodeProgram& program) {
    esp8266::InterruptLock lock;
    return running && scan.startService(program);
}

void stopCathodeService() {
    esp8266::InterruptLock lock;
    scan.stopService();
}

bool cathodeServiceRunning() {
    esp8266::InterruptLock lock;
    return running && scan.serviceRunning();
}

uint64_t cathodeTicks(unsigned position, unsigned digit) {
    esp8266::InterruptLock lock;
    return stats.ticks(position, digit);
}

DisplaySnapshot readDisplay() {
    esp8266::InterruptLock lock;
    return scan.snapshot();
}

void stopDisplay() {
    if (!running) return;
    timer1_disable();
    timer1_detachInterrupt();
    scan.reset(pins);
    running = false;
}
}
