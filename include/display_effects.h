#pragma once
#include <stdint.h>

namespace in12 {
// SV1.2 /p. Position 1 is the rightmost tube. Zero selects all positions.
constexpr uint8_t autoSelect = 0xff;
struct CathodeProgram {
    uint8_t position; // 0, 1..4 or autoSelect
    uint8_t digit;    // 0..9 or autoSelect
    uint32_t cycleMs;
    uint32_t durationSeconds;
};

namespace detail {
#define IN12_INLINE inline __attribute__((always_inline))

// Bounded division for the two slope changes. The LX106 ISR cannot call
// flash-resident compiler helpers. Numerator <= 9900, divisor >= 1.
IN12_INLINE unsigned slope(unsigned duty, unsigned frames) {
    unsigned remainder = duty * 100, result = 0;
    for (unsigned bit = 8192; bit; bit >>= 1) {
        if (remainder >= frames * bit) {
            remainder -= frames * bit;
            result |= bit;
        }
    }
    return result;
}

struct Fade {
    uint16_t from, to, scale;
    uint8_t level, elapsed;

    IN12_INLINE uint16_t render(uint16_t word, unsigned speed, uint8_t& on) {
        if (word != to || speed != level) {
            from = to;
            to = word;
            level = speed;
            elapsed = 0;
        }
        if (!speed || !from || !to || from == to) return to;
        const unsigned n = 10 * speed;
        const unsigned t = elapsed++;
        if (t == 0) scale = slope(on, speed);
        if (t == speed) scale = slope(on, n);
        unsigned weight;
        uint16_t selected;
        if (t < speed) {
            selected = from;
            if (!(t & 1)) return selected;
            weight = speed - t;
        } else if (t < speed + n) {
            const unsigned k = t - speed;
            selected = (k & 1) ? to : from;
            weight = (k & 1) ? k : n - k;
        } else {
            const unsigned k = t - speed - n;
            if (k + 1 == n) from = to;
            selected = to;
            if (!(k & 1)) return selected;
            weight = k;
        }
        // Exact floor(x/100) for x <= 9900, plus the original one-tick bias.
        unsigned ticks = 1 + ((weight * scale * 5243u) >> 19);
        on = ticks > 99 ? 99 : ticks;
        return selected;
    }
};

class CathodeRun {
    uint32_t remaining = 0, interval = 0, untilStep = 0;
    uint8_t position = 0, digit = 0;
    bool move = false, count = false;
public:
    bool start(const CathodeProgram& p) {
        if (remaining || (p.position > 4 && p.position != autoSelect) ||
            (p.digit > 9 && p.digit != autoSelect)) return false;
        switch (p.cycleMs) {
            case 100: case 500: case 1000: case 10000: case 60000:
            case 600000: case 1800000: break;
            default: return false;
        }
        switch (p.durationSeconds) {
            case 900: case 1800: case 3600: case 7200: case 10800:
            case 21600: case 32400: case 43200: break;
            default: return false;
        }
        move = p.position == autoSelect;
        count = p.digit == autoSelect;
        position = move ? 1 : p.position;
        digit = count ? 0 : p.digit;
        remaining = p.durationSeconds * 100;
        interval = p.cycleMs / 10;
        untilStep = 0;
        return true;
    }
    IN12_INLINE void stop() { remaining = 0; }
    IN12_INLINE bool running() const { return remaining != 0; }

    // One call per complete 10 ms frame. Never energize multiple anodes.
    IN12_INLINE void frame(uint16_t* words) {
        if (!untilStep) {
            if (count && ++digit == 10) digit = 0;
            if (move && (!count || !digit) && ++position == 5) position = 1;
            untilStep = interval;
        }
        for (unsigned i = 0; i < 4; ++i)
            words[i] = (!position || position == i + 1)
                ? (0x4000u >> i) | (1u << digit) : 0;
        --untilStep;
        --remaining;
    }
};
#undef IN12_INLINE
}
}
