#include "display.h"
#include <cassert>
#include <initializer_list>
using namespace in12;

// Decode the bus independently from the driver, sampling rising edges.
struct Chain {
    bool data = false, clock = false, latch = true;
    unsigned bits = 0, writes = 0, out = 0xffff, shift = 0;
    void set(unsigned pin, bool high) {
        if (pin == 13) {
            assert(!clock && latch != high);
            if (high) {
                assert(bits == 16);
                out = shift;
                ++writes;
                bits = shift = 0;
            }
            latch = high;
        } else if (pin == 12) {
            assert(!latch && !clock);
            data = high;
        } else {
            assert(pin == 15 && !latch && clock != high);
            if (high) {
                shift = 2 * shift + data;
                ++bits;
            }
            clock = high;
        }
    }
};

static void frame(DisplayScan& scan, Chain& bus, const unsigned (&words)[4], unsigned duty) {
    for (unsigned i = 0; i < 400; ++i) {
        unsigned before = bus.writes;
        scan.tick(bus);
        unsigned phase = i % 100;
        assert(bus.out == (phase < duty ? words[i/100] : 0));
        assert(bus.writes == before + (phase == 0 || phase == duty));
    }
}

#include "effects.h"

int main() {
    testEffects();
    static_assert(tickUs * slotTicks * 4 == 10000, "frame duration");
    Chain bus;
    DisplayScan scan;
    scan.reset(bus);
    assert(bus.out == 0);
    const unsigned time[] = {0x4408, 0x2004, 0x1002, 0x0801}; // 01:23
    const unsigned midnight[] = {0x4001, 0x2001, 0x1001, 0x0801};
    scan.submit(hhmm(1,23,5,true));
    frame(scan,bus,time,49);
    scan.submit(hhmm(0,0,10,false));
    for (unsigned n = 50; n <= 99; ++n) frame(scan,bus,midnight,n);
    frame(scan,bus,midnight,99);
    scan.submit(hhmm(0,0,1,false));
    frame(scan,bus,midnight,98);
    scan.tick(bus);
    scan.submit(hhmm(1,23,5,true));
    for (unsigned n = 1; n < 400; ++n) {
        scan.tick(bus);
        assert(bus.out == (n % 100 < 97 ? midnight[n/100] : 0));
    }
    frame(scan,bus,time,96);
    scan.tick(bus);
    scan.reset(bus);
    assert(bus.out == 0);
    const unsigned blank[4] = {};
    frame(scan,bus,blank,0);
    for (auto invalid : {hhmm(24,0,1,true), hhmm(0,60,1,true), hhmm(1,2,0,true),
                         hhmm(1,2,11,true), DisplayFrame{{0,1,10,3},5,true}}) {
        scan.submit(invalid);
        frame(scan,bus,blank,0);
    }
    for (uint8_t d = 0; d < 10; ++d) {
        scan.reset(bus);
        scan.submit({{d,d,d,d},uint8_t(d+1),false});
        const unsigned k = 1u << d;
        const unsigned expected[] = {0x4000+k,0x2000+k,0x1000+k,0x800+k};
        frame(scan,bus,expected,9+10*d);
    }
    for (unsigned minute = 0; minute < 1440; ++minute) {
        const unsigned h = minute / 60, m = minute % 60;
        const bool colon = minute % 2;
        const unsigned expected[] = {
            0x4000u | (colon ? 0x400u : 0u) | (1u << (m % 10)),
            0x2000u | (1u << (m / 10)),
            0x1000u | (1u << (h % 10)),
            0x0800u | (1u << (h / 10))
        };
        scan.submit(hhmm(h,m,10,colon));
        frame(scan,bus,expected,99);
    }
    scan.submit({{blankDigit,9,8,7},10,true});
    const unsigned partial[] = {0x4480,0x2100,0x1200,0};
    frame(scan,bus,partial,99);
}
