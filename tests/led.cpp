#include "led.h"
#include <assert.h>

using namespace in12;

namespace {
struct FakeOutput {
    bool active = true, cpuSupported = true, restart = true;
    unsigned pauses = 0, outputs = 0, resumes = 0;
    bool paused = false;
    bool enabled() const { return active; }
    bool ready() const { return cpuSupported; }
    void pauseDisplay() {
        assert(!paused);
        ++pauses;
        paused = true;
    }
    void transmit(const Ws2812Frame& frame) {
        assert(paused && pauses == outputs + 1);
        assert(frame.bytes[0] <= 100 && frame.bytes[1] <= 100 && frame.bytes[2] <= 100);
        ++outputs;
    }
    bool resumeDisplay() {
        assert(paused && resumes + 1 == outputs);
        paused = false;
        ++resumes;
        return restart;
    }
};
}

int main() {
    LedPalette palette;
    Ws2812Frame black = encodeWs2812(palette);
    for (unsigned i = 0; i < ws2812Bytes; ++i) assert(!black.bytes[i]);

    assert(palette.set(0,255,128,64));
    assert(palette.set(7,2,40,255));
    const auto frame = encodeWs2812(palette);
    assert(frame.bytes[0] == 50 && frame.bytes[1] == 100 && frame.bytes[2] == 25);
    for (unsigned i = 3; i < 21; ++i) assert(!frame.bytes[i]);
    assert(frame.bytes[21] == 15 && frame.bytes[22] == 0 && frame.bytes[23] == 100);
    assert(!sameWs2812(frame, black) && sameWs2812(frame, encodeWs2812(palette)));
    for (unsigned v = 0; v <= 255; ++v) {
        assert(palette.set(3,v,v,v));
        const auto color = encodeWs2812(palette);
        for (unsigned i = 9; i < 12; ++i) assert(color.bytes[i] == ((v*101u)>>8));
    }

    FakeOutput hw;
    LedOutputController controller;
    bool started = true;
    hw.active = false;
    assert(controller.apply(palette,started,true,hw) == LedApplyResult::disabled);
    assert(started && hw.outputs == 0);
    hw.active = true;
    assert(controller.apply(palette,started,false,hw) == LedApplyResult::deferred);
    assert(started && hw.outputs == 0);
    started = false;
    assert(controller.apply(palette,started,true,hw) == LedApplyResult::deferred);
    assert(!started && hw.outputs == 0);
    started = true;
    hw.cpuSupported = false;
    assert(controller.apply(palette,started,true,hw) == LedApplyResult::unsupportedCpu);
    assert(started && hw.outputs == 0);
    hw.cpuSupported = true;
    assert(controller.apply(palette,started,true,hw) == LedApplyResult::applied);
    assert(started && hw.outputs == 1 && hw.pauses == hw.resumes);
    assert(controller.apply(palette,started,true,hw) == LedApplyResult::unchanged);
    assert(hw.outputs == 1);
    // Different logical RGB values can map to the same physical frame.
    assert(palette.set(1,1,1,1));
    assert(controller.apply(palette,started,true,hw) == LedApplyResult::unchanged);
    assert(hw.outputs == 1);
    assert(palette.set(1,128,0,0));
    hw.restart = false;
    assert(controller.apply(palette,started,true,hw) == LedApplyResult::displayRestartFailed);
    assert(!started && hw.outputs == 2 && hw.pauses == hw.resumes);
    assert(controller.apply(palette,started,true,hw) == LedApplyResult::unchanged);
    assert(hw.outputs == 2);
}
