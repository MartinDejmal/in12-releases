#include "manual_time.h"
#include <string.h>

namespace in12 {
namespace {
bool equal(const char* lhs, const char* rhs) {
    return strcmp(lhs, rhs) == 0;
}

bool decimal(const char* text, unsigned length, uint32_t& result) {
    if (!length) return false;
    uint32_t value = 0;
    for (unsigned i = 0; i < length; ++i) {
        if (text[i] < '0' || text[i] > '9') return false;
        const unsigned digit = unsigned(text[i] - '0');
        if (value > (UINT32_MAX - digit) / 10) return false;
        value = value * 10 + digit;
    }
    result = value;
    return true;
}

bool dateText(const char* text, CivilTime& date) {
    if (strlen(text) != 19 || text[4] != '-' || text[7] != '-' ||
        text[10] != 'T' || text[13] != ':' || text[16] != ':') return false;
    uint32_t year, month, day, hour, minute, second;
    if (!decimal(text, 4, year) || !decimal(text + 5, 2, month) ||
        !decimal(text + 8, 2, day) || !decimal(text + 11, 2, hour) ||
        !decimal(text + 14, 2, minute) || !decimal(text + 17, 2, second))
        return false;
    date = {static_cast<uint16_t>(year), static_cast<uint8_t>(month),
            static_cast<uint8_t>(day), static_cast<uint8_t>(hour),
            static_cast<uint8_t>(minute), static_cast<uint8_t>(second)};
    return true;
}

bool rtcDate(const CivilTime& time) {
    return time.year >= 2000 && time.year <= 2099;
}

bool rtcEpoch(EpochSeconds utc) {
    CivilTime time;
    return fromEpoch(utc, time) && rtcDate(time);
}

bool readbackTime(RtcBus& bus, EpochSeconds expected, RtcWriteResult& result, bool legacy) {
    uint8_t data[7];
    if (!bus.read(0, data, sizeof data)) {
        result = RtcWriteResult::ioError;
        return false;
    }
    EpochSeconds readback;
    // The calendar is compared before clearing the previous OSF.
    CivilTime civil;
    const auto rc=legacy ? decodeLegacyRtc(data,0,civil) : decodeRtc(data,0,civil);
    if (rc!=RtcReadResult::ok || !toEpoch(civil,readback) ||
        readback < expected || readback > expected + 1 ||
        (legacy && data[3] != ((readback/86400+3)%7+1))) {
        result = RtcWriteResult::verifyFailed;
        return false;
    }
    return true;
}

enum Field { localField, writeRtcField, confirmField, revisionField, countFields };
const char* const names[] = {"local", "writeRtc", "confirm", "revision"};
}

ManualTimeResult decodeManualTimeForm(const AdminForm& form, uint32_t expectedRevision,
                                       const TimeZone& zone, ManualTimeRequest& out) {
    if (form.count() != countFields) return ManualTimeResult::malformed;
    CivilTime local{};
    bool writeRtc = false, confirmed = false;
    uint32_t seen = 0, revision = 0;
    for (unsigned i = 0; i < countFields; ++i) {
        char name[16] = {}, value[20] = {};
        if (!form.read(i, name, sizeof name, value, sizeof value) ||
            !memchr(name, 0, sizeof name) || !memchr(value, 0, sizeof value))
            return ManualTimeResult::malformed;
        unsigned field = 0;
        while (field < countFields && !equal(name, names[field])) ++field;
        if (field == countFields) return ManualTimeResult::unknownField;
        if (seen & (1u << field)) return ManualTimeResult::duplicateField;
        seen |= 1u << field;
        switch (field) {
            case localField:
                if (!dateText(value, local)) return ManualTimeResult::invalidValue;
                break;
            case writeRtcField:
                if (!equal(value, "0") && !equal(value, "1")) return ManualTimeResult::invalidValue;
                writeRtc = equal(value, "1");
                break;
            case confirmField:
                confirmed = equal(value, "1");
                break;
            case revisionField: {
                const unsigned length = strlen(value);
                if (length > 10 || (length > 1 && *value == '0') ||
                    !decimal(value, length, revision))
                    return ManualTimeResult::invalidValue;
                break;
            }
        }
    }
    if (revision != expectedRevision) return ManualTimeResult::staleRevision;
    if (!confirmed) return ManualTimeResult::confirmationRequired;
    if (!rtcDate(local)) return ManualTimeResult::outOfRtcRange;
    EpochSeconds utc;
    switch (localToUtc(local, zone, utc)) {
        case RtcReadResult::ok: break;
        case RtcReadResult::ambiguousLocalTime: return ManualTimeResult::ambiguousLocalTime;
        case RtcReadResult::nonexistentLocalTime: return ManualTimeResult::nonexistentLocalTime;
        case RtcReadResult::invalidTimeZone: return ManualTimeResult::invalidTimeZone;
        default: return ManualTimeResult::invalidValue;
    }
    if (!rtcEpoch(utc)) return ManualTimeResult::outOfRtcRange;
    out = {utc, writeRtc};
    return ManualTimeResult::ok;
}

bool ManualClock::set(EpochSeconds utc, uint32_t now) {
    if (!rtcEpoch(utc)) return false;
    seconds_ = utc;
    lastMs_ = now;
    remainingMs_ = 0;
    active_ = true;
    return true;
}

bool ManualClock::read(uint32_t now, EpochSeconds& utc) {
    if (!active_) return false;
    const uint32_t elapsed = now - lastMs_;
    lastMs_ = now;
    seconds_ += elapsed / 1000u;
    remainingMs_ += elapsed % 1000u;
    if (remainingMs_ >= 1000) {
        ++seconds_;
        remainingMs_ -= 1000;
    }
    utc = seconds_;
    return true;
}

static RtcWriteResult writeCalendar(RtcBus& bus, EpochSeconds expected,
                                    const uint8_t (&registers)[7], bool legacy) {
    uint8_t control, status;
    if (!bus.read(0x0e, &control, 1)) return RtcWriteResult::ioError;
    // EOSC=1 stops the oscillator on battery backup. Enable it as part of
    // establishing valid RTC time. Do not trigger a temperature conversion.
    if (control & 0x80) {
        const uint8_t enabled = control & 0x5f;
        if (!bus.write(0x0e, &enabled, 1) || !bus.read(0x0e, &control, 1))
            return RtcWriteResult::ioError;
        if (control & 0x80) return RtcWriteResult::oscillatorStopped;
        if ((control & 0xdf) != enabled) return RtcWriteResult::verifyFailed;
    }
    if (!bus.write(0, registers, sizeof registers)) return RtcWriteResult::ioError;
    RtcWriteResult result;
    if (!readbackTime(bus, expected, result, legacy)) return result;
    if (!bus.read(0x0f, &status, 1)) return RtcWriteResult::ioError;
    if (status & 0x70) return RtcWriteResult::verifyFailed;
    const uint8_t enable32k = status & 0x08;
    if (status & 0x80) {
        const uint8_t clear = statusWithoutOsf(status);
        if (!bus.write(0x0f, &clear, 1)) return RtcWriteResult::ioError;
    }
    if (!readbackTime(bus, expected, result, legacy)) return result;
    if (!bus.read(0x0f, &status, 1)) return RtcWriteResult::ioError;
    if (status & 0x80) return RtcWriteResult::oscillatorStopped;
    if ((status & 0x70) || (status & 0x08) != enable32k) return RtcWriteResult::verifyFailed;
    return RtcWriteResult::ok;
}
RtcWriteResult writeRtcVerified(RtcBus& bus, EpochSeconds utc) {
    uint8_t regs[7];
    if (!encodeRtcUtc(utc,regs)) return RtcWriteResult::badTime;
    return writeCalendar(bus,utc,regs,false);
}
RtcWriteResult writeLegacyVerified(RtcBus& bus, const CivilTime& local) {
    uint8_t regs[7];
    EpochSeconds expected;
    if (!toEpoch(local,expected) || !encodeLegacyRtc(local,regs)) return RtcWriteResult::badTime;
    return writeCalendar(bus,expected,regs,true);
}
}
