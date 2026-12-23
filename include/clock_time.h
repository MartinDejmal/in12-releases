#pragma once
#include <stdint.h>

namespace in12 {
struct DisplayFrame;

using EpochSeconds = int64_t;
struct CivilTime {
    uint16_t year;
    uint8_t month, day, hour, minute, second;
};
enum class DstRule { off, eu, us };
struct TimeZone {
    int16_t offsetMinutes;  // Standard offset, before DST.
    DstRule dst;
};
enum class RtcBasis { unknown, utc, local };
enum class RtcReadResult {
    ok, oscillatorStopped, badRegisters, unknownBasis,
    ambiguousLocalTime, nonexistentLocalTime, invalidTimeZone,
    notRead, ioError
};

// Gregorian calendar, Unix epoch (seconds since 1970-01-01 UTC).
// Civil conversions cover 1900-2199. RTC storage covers 2000-2099.
// All output arguments retain their original value on failure.
bool toEpoch(const CivilTime& civil, EpochSeconds& epoch);
bool fromEpoch(EpochSeconds epoch, CivilTime& civil);
bool utcToLocal(EpochSeconds utc, const TimeZone& zone, CivilTime& civil,
                int16_t* activeOffsetMinutes = nullptr);

// Rejects a repeated or skipped wall-clock time at the DST boundary.
RtcReadResult localToUtc(const CivilTime& local, const TimeZone& zone, EpochSeconds& utc);

// DS3231M at I2C address 0x68. Read 0x00-0x06 in a single burst
// and 0x0F separately. The weekday field is range-checked only.
RtcReadResult decodeRtc(const uint8_t (&regs)[7], uint8_t status, CivilTime& civil);
// SV1.2 stores local civil time with century bit 1 for years 2000-2099.
// Preserve the modern zero-century representation and its validation.
// Legacy read accepts historical weekday 0, legacy write uses Monday=1..Sunday=7.
RtcReadResult decodeLegacyRtc(const uint8_t (&regs)[7], uint8_t status, CivilTime& local);
bool encodeLegacyRtc(const CivilTime& local, uint8_t (&regs)[7]);
RtcReadResult readRtc(const uint8_t (&regs)[7], uint8_t status, RtcBasis basis,
                      const TimeZone& zone, EpochSeconds& utc);

// Write the seven UTC registers in a single burst. Clear OSF only after
// successful write and read-back verification. statusWithoutOsf preserves
// EN32kHz and any pending alarm flags (write-one leaves those flags intact).
bool encodeRtcUtc(EpochSeconds utc, uint8_t (&regs)[7]);
uint8_t statusWithoutOsf(uint8_t status);

// Formats the locally displayed hours and minutes from UTC.
bool clockFrame(EpochSeconds utc, const TimeZone& zone, bool hour24,
                uint8_t brightness, bool colon, DisplayFrame& frame);
}
