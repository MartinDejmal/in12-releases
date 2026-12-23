#pragma once
#include <Arduino.h>
#include "audio.h"

namespace in12 {
// UART0 on ESP-12E GPIO1 TX/GPIO3 RX. The original HV1.0 drawing exposes it only on J1.
// This adapter is inert even if instantiated unless the opt-in macro is present.
class EspAudioTransport : public AudioTransport {
    bool begun_ = false;
public:
    bool begin() {
#ifdef IN12_AUDIO_DFPLAYER
        if (!begun_) {
            Serial.begin(9600, SERIAL_8N1, SERIAL_FULL);
            Serial.setDebugOutput(false);
            begun_ = true;
        }
#endif
        return begun_;
    }
    bool send(const uint8_t* frame, size_t size) override {
#ifdef IN12_AUDIO_DFPLAYER
        if (begun_ && frame && size == audioFrameSize && Serial.availableForWrite() >= static_cast<int>(size))
            return Serial.write(frame, size) == size;
#else
        (void)frame; (void)size;
#endif
        return false;
    }
    bool readByte(uint8_t& byte) override {
#ifdef IN12_AUDIO_DFPLAYER
        if (begun_ && Serial.available() > 0) {
            const int value = Serial.read();
            if (value >= 0) { byte = static_cast<uint8_t>(value); return true; }
        }
#else
        (void)byte;
#endif
        return false;
    }
};
}
