#pragma once
#include "manual_time.h"
#include "rtc_policy.h"

namespace in12 {
enum class RtcAutoInit {
    waitingForBoot, noOsf, pending, waitingForNtp, badTime,
    pendingStorageFailed, ioError, verifyFailed, oscillatorStopped,
    finalStorageFailed, ok
};
const char* rtcAutoInitName(RtcAutoInit result);
// Caller supplies a fresh, validated NTP epoch after confirming the boot.
// A pending record is durable before any RTC write, and must be retained
// on failure. Do not retry a pending record automatically after reboot.
RtcAutoInit initializeRtcFromNtp(RtcBus& bus, const RtcReadDiagnostic& read,
                                Settings& config, EpochSeconds utc,
                                bool (*persist)(const Settings&));
}
