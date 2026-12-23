#pragma once
#include "controls.h"

namespace in12 {
constexpr unsigned tickUs = 25;
constexpr unsigned slotTicks = 100;
constexpr unsigned dataPin = 12, clockPin = 15, latchPin = 13;
constexpr uint8_t blankDigit = 0xff;

struct DisplayFrame {
    uint8_t digits[4]; // left to right, blankDigit hides one tube
    uint8_t brightness; // 1..10, zero or invalid blanks the display
    bool colon;
};

inline DisplayFrame hhmm(unsigned h, unsigned m, unsigned level, bool colon) {
    if (h >= 24 || m >= 60 || level > 10) return {};
    return {{uint8_t(h / 10), uint8_t(h % 10), uint8_t(m / 10), uint8_t(m % 10)},
            uint8_t(level), colon};
}

// Pins::set(pin, high) runs in the timer interrupt on the target.
template<class Pins>
inline __attribute__((always_inline)) void shiftWord(Pins& pins, uint16_t word) {
    pins.set(latchPin, false);
    for (unsigned mask = 0x8000; mask; mask >>= 1) {
        pins.set(dataPin, (word & mask) != 0);
        pins.set(clockPin, true);
        pins.set(clockPin, false);
    }
    pins.set(latchPin, true);
}

// Capture under the ISR lock. Decode and format only after releasing it.
struct DisplaySnapshot {
    uint16_t words[4];
    detail::Fade fades[4];
    uint8_t duty;
    bool colon, service, pairing;
};

class DisplayScan {
    struct Pattern {
        uint16_t word[4];
        uint8_t target, speed;
        bool colon, pairing;
    };
    Pattern pending{}, active{};
    detail::Fade fades[4]{};
    detail::CathodeRun service;
    bool servicing = false;
    uint8_t on = 0;
    uint8_t slot = 0, phase = 0, duty = 0;

public:
    // Serialize all foreground calls with tick(). Speed is the UI level 0..12.
    void submit(const DisplayFrame& frame, unsigned speed = 0) {
        pending = {};
        if (!frame.brightness || frame.brightness > 10) return;
        for (unsigned i = 0; i < 4; ++i) {
            unsigned d = frame.digits[3-i];
            if (d == blankDigit) continue;
            if (d > 9) { pending = {}; return; }
            pending.word[i] = (0x4000u >> i) | (1u << d);
        }
        pending.colon = frame.colon;
        pending.speed = speed <= 12 ? speed : 0;
        pending.target = 10 * frame.brightness - 1;
    }

    void pairDigits(uint16_t code, bool colon=false) {
        service.stop();
        submit({{uint8_t(code/1000),uint8_t(code/100%10),uint8_t(code/10%10),
                 uint8_t(code%10)},5,colon});
        pending.pairing = true;
    }

    DisplaySnapshot snapshot() const {
        DisplaySnapshot v{};
        if (active.pairing || pending.pairing) {
            v.pairing = true;
            return v;
        }
        for (unsigned i = 0; i < 4; ++i) {
            v.words[i] = active.word[i];
            v.fades[i] = fades[i];
        }
        v.duty = duty;
        v.colon = active.colon;
        v.service = servicing;
        return v;
    }

    bool startService(const CathodeProgram& program) {
        return pending.target && !servicing && service.start(program);
    }
    void stopService() { service.stop(); }
    bool serviceRunning() const { return servicing || service.running(); }

    template<class Pins>
    inline __attribute__((always_inline)) void tick(Pins& pins, CathodeStats* stats = nullptr) {
        if (!phase) {
            if (!slot) {
                if (!pending.target) service.stop();
                const bool resume = servicing;
                servicing = service.running();
                if (servicing) service.frame(active.word);
                else for (unsigned i = 0; i < 4; ++i) active.word[i] = pending.word[i];
                active.speed = servicing || resume || active.pairing ? 0 : pending.speed;
                active.pairing = pending.pairing;
                active.colon = !servicing && pending.colon;
                active.target = pending.target;
                if (!active.target || !duty) duty = active.target;
                else if (duty < active.target) ++duty;
                else if (duty > active.target) --duty;
            }
            on = duty;
            uint16_t word = fades[slot].render(active.word[slot], active.speed, on);
            if (!slot && active.colon) word |= 0x0400;
            if (stats && !active.pairing) stats->recordWord(word, on);
            shiftWord(pins, word);
        } else if (phase == on) {
            shiftWord(pins, 0);
        }
        if (++phase == slotTicks) {
            phase = 0;
            slot = (slot + 1) & 3;
        }
    }

    // Timer must be stopped before reset.
    template<class Pins>
    void reset(Pins& pins) {
        shiftWord(pins, 0);
        *this = DisplayScan{};
    }
};

// ESP8266 foreground API. Reserve Timer1 exclusively until stopDisplay().
void blankAtBoot();
bool startDisplay();
void showDisplay(const DisplayFrame& frame, unsigned speed = 0);
void showPairDigits(uint16_t code, bool colon=false);
bool startCathodeService(const CathodeProgram& program);
void stopCathodeService();
bool cathodeServiceRunning();
void stopDisplay();
}
