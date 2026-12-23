#pragma once
#include "rtc_policy.h"

namespace in12 {
template<class Bus>
bool readRtcRegisters(Bus& bus, uint8_t reg, uint8_t* out, uint8_t count,
                   RtcTransferDiagnostic* diagnostic = nullptr) {
    RtcTransferDiagnostic transfer;
    transfer.requested=count;
    bus.beginTransmission(0x68);
    if (bus.write(reg)==1) {
        // The DS3231M retains its register pointer across STOP. ESP8266 Wire
        // otherwise leaves the bus without STOP on a pointer-write NACK.
        transfer.endCode=bus.endTransmission();
        if (transfer.endCode==0) {
            transfer.received=bus.requestFrom(uint8_t(0x68),count);
            while (transfer.read<transfer.received && transfer.read<count) {
                const int value=bus.read();
                if (value<0) break;
                out[transfer.read++]=static_cast<uint8_t>(value);
            }
        }
    } else bus.endTransmission();
    if (diagnostic) *diagnostic=transfer;
    return transfer.ok();
}

}
