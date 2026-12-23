#pragma once
#include "boot_guard.h"
#include <Arduino.h>
#include <user_interface.h>

namespace in12 {
static_assert(bootRtcOffsetWords >= 32, "RTC words reserved by eboot");
static_assert(bootRtcOffsetWords + bootGuardWords <= 128, "RTC user memory bounds");

class EspBootRtc final : public BootStorage {
public:
    bool read(uint32_t (&words)[bootGuardWords]) override {
        return ESP.rtcUserMemoryRead(bootRtcOffsetWords, words, sizeof words);
    }

    bool write(const uint32_t (&words)[bootGuardWords]) override {
        // Arduino 3.1.2 expects a non-const, word-aligned buffer.
        uint32_t copy[bootGuardWords];
        for (unsigned i = 0; i < bootGuardWords; ++i) copy[i] = words[i];
        return ESP.rtcUserMemoryWrite(bootRtcOffsetWords, copy, sizeof copy);
    }
};

inline BootReset espBootReset() {
    const auto* info = ESP.getResetInfoPtr();
    return info && info->reason >= REASON_WDT_RST && info->reason <= REASON_EXT_SYS_RST
        ? BootReset::warm : BootReset::cold;
}
}
