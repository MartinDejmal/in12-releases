#include "led.h"
#include <string.h>

namespace in12 {
static uint8_t channel(uint8_t value) {
    return static_cast<uint8_t>((unsigned(value) * 101u) >> 8);
}

Ws2812Frame encodeWs2812(const LedPalette& palette) {
    static_assert(LedPalette::size == ws2812Count, "legacy palette size");
    Ws2812Frame frame{};
    for (unsigned i = 0; i < ws2812Count; ++i) {
        const auto color = palette.color(i);
        frame.bytes[3*i] = channel(color.green);
        frame.bytes[3*i+1] = channel(color.red);
        frame.bytes[3*i+2] = channel(color.blue);
    }
    return frame;
}

bool sameWs2812(const Ws2812Frame& lhs, const Ws2812Frame& rhs) {
    return memcmp(lhs.bytes, rhs.bytes, ws2812Bytes) == 0;
}
}
