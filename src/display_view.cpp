#include "display_view.h"
#include <stdio.h>

namespace in12 {
static int digit(uint16_t word) {
    for (int i = 0; i < 10; ++i)
        if ((word & 1023) == (1 << i)) return i;
    return -1;
}

bool displayJson(const DisplaySnapshot& v, TimeSource source, char* out, size_t capacity) {
    if (!out || !capacity) return false;
    if (v.pairing) {
        const int n = snprintf(out,capacity,
            R"({"digits":[-1,-1,-1,-1],"previous":[-1,-1,-1,-1],"blend":[1,1,1,1],)"
            R"("colon":false,"brightness":0,"service":false,"source":"","valid":false,"pairing":true})");
        return n >= 0 && size_t(n) < capacity;
    }
    int digits[4], previous[4], blend[4];
    for (unsigned i = 0; i < 4; ++i) {
        const auto& f = v.fades[3-i];
        const auto w = v.words[3-i];
        digits[i] = previous[i] = digit(w);
        blend[i] = 100;
        // A slot may still contain the last frame's fade when sampled.
        if (!v.service && w && f.to == w && f.level && f.from && f.from != w) {
            previous[i] = digit(f.from);
            const int pos = int(f.elapsed) - f.level;
            blend[i] = pos <= 0 ? 0 : pos >= 10*f.level ? 100 : 10*pos/f.level;
        }
    }
    const char* name = source == TimeSource::rtc ? "RTC" : source == TimeSource::ntp ?
        "NTP" : source == TimeSource::manual ? "manual" : "";
    const int n = snprintf(out, capacity,
        R"({"digits":[%d,%d,%d,%d],"previous":[%d,%d,%d,%d],"blend":[%d.%02d,%d.%02d,%d.%02d,%d.%02d],)"
        R"("colon":%s,"brightness":%u,"service":%s,"source":"%s","valid":%s})",
        digits[0],digits[1],digits[2],digits[3], previous[0],previous[1],previous[2],previous[3],
        blend[0]/100,blend[0]%100,blend[1]/100,blend[1]%100,
        blend[2]/100,blend[2]%100,blend[3]/100,blend[3]%100,
        v.colon ? "true":"false", unsigned((v.duty+9)/10), v.service ? "true":"false",
        name, *name ? "true":"false");
    return n >= 0 && size_t(n) < capacity;
}
}
