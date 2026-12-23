#pragma once
#include "admin.h"

namespace in12 {
enum class ManualTimeResult {
    ok, malformed, unknownField, duplicateField, invalidValue, staleRevision,
    confirmationRequired, ambiguousLocalTime, nonexistentLocalTime,
    invalidTimeZone, outOfRtcRange
};
struct ManualTimeRequest {
    EpochSeconds utc;
    bool writeRtc;
};

// Complete revisioned POST. Output remains unchanged after any rejection.
ManualTimeResult decodeManualTimeForm(const AdminForm& form, uint32_t expectedRevision,
                                       const TimeZone& zone, ManualTimeRequest& out);

// Manual time progresses independently of NTP or RTC. Supply millis()
// regularly (at least once per full rollover period), including when no
// display update is needed, to retain a monotonic UTC epoch.
class ManualClock {
public:
    bool set(EpochSeconds utc, uint32_t now);
    bool read(uint32_t now, EpochSeconds& utc);
    void stop() { active_ = false; }
    bool active() const { return active_; }

private:
    EpochSeconds seconds_ = 0;
    uint32_t lastMs_ = 0;
    uint16_t remainingMs_ = 0;
    bool active_ = false;
};

// DS3231M at address 0x68. The adapter implements a bounded read/write of
// the supplied contiguous register range.
class RtcBus {
public:
    virtual ~RtcBus() {}
    virtual bool read(uint8_t reg, uint8_t* data, size_t count) = 0;
    virtual bool write(uint8_t reg, const uint8_t* data, size_t count) = 0;
};

enum class RtcWriteResult { ok, badTime, ioError, verifyFailed, oscillatorStopped };
// The caller must persist unknown RTC basis before writing. Only after a
// successful return can the confirmed UTC basis be recorded. Failures can
// leave partially updated registers and must never establish RTC validity.
RtcWriteResult writeRtcVerified(RtcBus& bus, EpochSeconds utc);
// Legacy SV1.2 calendar. Validate wall time before issuing any I2C write.
RtcWriteResult writeLegacyVerified(RtcBus& bus, const CivilTime& local);
}
