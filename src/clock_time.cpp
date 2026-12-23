#include "clock_time.h"
#include "display.h"

namespace in12 {
namespace {
constexpr unsigned minYear = 1900;
constexpr unsigned maxYear = 2199;
constexpr EpochSeconds secondsPerDay = 86400;

bool leap(unsigned year) {
    return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

unsigned monthDays(unsigned year, unsigned month) {
    static const uint8_t lengths[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    return lengths[month - 1] + (month == 2 && leap(year));
}

bool validCivil(const CivilTime& time) {
    return time.year >= minYear && time.year <= maxYear &&
        time.month >= 1 && time.month <= 12 &&
        time.day >= 1 && time.day <= monthDays(time.year, time.month) &&
        time.hour < 24 && time.minute < 60 && time.second < 60;
}

int32_t yearStartDays(unsigned year) {
    // January 1 of year 1 was day zero. Subtract the origin of Unix time.
    const int32_t y = static_cast<int32_t>(year) - 1;
    return y * 365 + y / 4 - y / 100 + y / 400 - 719162;
}

int32_t civilDays(const CivilTime& civil) {
    int32_t days = yearStartDays(civil.year);
    for (unsigned month = 1; month < civil.month; ++month)
        days += monthDays(civil.year, month);
    return days + civil.day - 1;
}

// 0 = Sunday, 6 = Saturday.
unsigned weekday(unsigned year, unsigned month, unsigned day) {
    const CivilTime civil{static_cast<uint16_t>(year),
                         static_cast<uint8_t>(month), static_cast<uint8_t>(day), 0, 0, 0};
    const int32_t shifted = (civilDays(civil) + 4) % 7;
    return static_cast<unsigned>(shifted < 0 ? shifted + 7 : shifted);
}

unsigned lastSunday(unsigned year, unsigned month) {
    const unsigned last = monthDays(year, month);
    return last - weekday(year, month, last);
}

unsigned nthSunday(unsigned year, unsigned month, unsigned index) {
    return 1 + (7 - weekday(year, month, 1)) % 7 + (index - 1) * 7;
}

EpochSeconds transition(unsigned year, unsigned month, unsigned day, unsigned hour,
                        int16_t beforeOffset) {
    const CivilTime local{static_cast<uint16_t>(year), static_cast<uint8_t>(month),
                          static_cast<uint8_t>(day), static_cast<uint8_t>(hour), 0, 0};
    return civilDays(local) * secondsPerDay + hour * 3600 - beforeOffset * 60;
}

bool validZone(const TimeZone& zone) {
    return zone.offsetMinutes >= -840 && zone.offsetMinutes <= 840 &&
        (zone.dst == DstRule::off || zone.dst == DstRule::eu || zone.dst == DstRule::us);
}

bool daylightActive(EpochSeconds utc, const TimeZone& zone, unsigned year) {
    if (zone.dst == DstRule::off) return false;
    EpochSeconds start, end;
    if (zone.dst == DstRule::eu) {
        start = transition(year, 3, lastSunday(year, 3), 1, 0);
        end = transition(year, 10, lastSunday(year, 10), 1, 0);
    } else {
        start = transition(year, 3, nthSunday(year, 3, 2), 2, zone.offsetMinutes);
        end = transition(year, 11, nthSunday(year, 11, 1), 2, zone.offsetMinutes + 60);
    }
    return utc >= start && utc < end;
}

bool sameCivil(const CivilTime& a, const CivilTime& b) {
    return a.year == b.year && a.month == b.month && a.day == b.day &&
        a.hour == b.hour && a.minute == b.minute && a.second == b.second;
}

bool bcd(uint8_t value, uint8_t limit, uint8_t& decoded) {
    if ((value & 0x0f) > 9 || (value >> 4) > 9) return false;
    const unsigned number = (value >> 4) * 10 + (value & 0x0f);
    if (number > limit) return false;
    decoded = static_cast<uint8_t>(number);
    return true;
}

uint8_t asBcd(uint8_t value) {
    return static_cast<uint8_t>((value / 10) * 16 + value % 10);
}
}

bool toEpoch(const CivilTime& civil, EpochSeconds& epoch) {
    if (!validCivil(civil)) return false;
    epoch = civilDays(civil) * secondsPerDay + civil.hour * 3600 +
        civil.minute * 60 + civil.second;
    return true;
}

bool fromEpoch(EpochSeconds epoch, CivilTime& civil) {
    if (epoch < yearStartDays(minYear) * secondsPerDay ||
        epoch >= yearStartDays(maxYear + 1) * secondsPerDay) return false;
    int32_t days = static_cast<int32_t>(epoch / secondsPerDay);
    int32_t seconds = static_cast<int32_t>(epoch % secondsPerDay);
    if (seconds < 0) {
        seconds += secondsPerDay;
        --days;
    }
    unsigned year = minYear;
    while (days >= yearStartDays(year + 1)) ++year;
    days -= yearStartDays(year);
    unsigned month = 1;
    while (days >= static_cast<int32_t>(monthDays(year, month))) {
        days -= monthDays(year, month);
        ++month;
    }
    civil = {static_cast<uint16_t>(year), static_cast<uint8_t>(month),
             static_cast<uint8_t>(days + 1), static_cast<uint8_t>(seconds / 3600),
             static_cast<uint8_t>((seconds % 3600) / 60), static_cast<uint8_t>(seconds % 60)};
    return true;
}

bool utcToLocal(EpochSeconds utc, const TimeZone& zone, CivilTime& civil,
                int16_t* activeOffsetMinutes) {
    CivilTime current;
    if (!validZone(zone) || !fromEpoch(utc, current)) return false;
    // DST periods are in March-October/November, so UTC and local year agree
    // around both transitions even with offsets on the date line.
    const int16_t offset = zone.offsetMinutes + (daylightActive(utc, zone, current.year) ? 60 : 0);
    if (!fromEpoch(utc + offset * 60, current)) return false;
    civil = current;
    if (activeOffsetMinutes) *activeOffsetMinutes = offset;
    return true;
}

RtcReadResult localToUtc(const CivilTime& local, const TimeZone& zone, EpochSeconds& utc) {
    if (!validZone(zone)) return RtcReadResult::invalidTimeZone;
    EpochSeconds epoch;
    if (!toEpoch(local, epoch)) return RtcReadResult::badRegisters;
    unsigned matches = 0;
    EpochSeconds matched = 0;
    const unsigned candidates = zone.dst == DstRule::off ? 1 : 2;
    for (unsigned trial = 0; trial < candidates; ++trial) {
        const EpochSeconds candidate = epoch - (zone.offsetMinutes + static_cast<int>(trial) * 60) * 60;
        CivilTime converted;
        if (utcToLocal(candidate, zone, converted) && sameCivil(local, converted)) {
            ++matches;
            matched = candidate;
        }
    }
    if (matches == 0) return RtcReadResult::nonexistentLocalTime;
    if (matches > 1) return RtcReadResult::ambiguousLocalTime;
    utc = matched;
    return RtcReadResult::ok;
}

RtcReadResult decodeRtc(const uint8_t (&regs)[7], uint8_t status, CivilTime& civil) {
    if (status & 0x80) return RtcReadResult::oscillatorStopped;
    if (status & 0x70) return RtcReadResult::badRegisters;
    if ((regs[0] & 0x80) || (regs[1] & 0x80) || (regs[2] & 0x80) ||
        regs[3] < 1 || regs[3] > 7 || (regs[4] & 0xc0) || (regs[5] & 0xe0))
        return RtcReadResult::badRegisters;
    CivilTime value{};
    uint8_t shortYear;
    if (!bcd(regs[0], 59, value.second) || !bcd(regs[1], 59, value.minute) ||
        !bcd(regs[4], 31, value.day) || !bcd(regs[5], 12, value.month) ||
        !bcd(regs[6], 99, shortYear)) return RtcReadResult::badRegisters;
    value.year = 2000 + shortYear;
    if (regs[2] & 0x40) {
        if (!bcd(regs[2] & 0x1f, 12, value.hour) || value.hour == 0)
            return RtcReadResult::badRegisters;
        value.hour = value.hour % 12 + ((regs[2] & 0x20) ? 12 : 0);
    } else if (!bcd(regs[2], 23, value.hour)) {
        return RtcReadResult::badRegisters;
    }
    if (!validCivil(value)) return RtcReadResult::badRegisters;
    civil = value;
    return RtcReadResult::ok;
}

RtcReadResult decodeLegacyRtc(const uint8_t (&regs)[7], uint8_t status, CivilTime& local) {
    if (status & 0x80) return RtcReadResult::oscillatorStopped;
    if (!(regs[5] & 0x80)) return RtcReadResult::badRegisters;
    uint8_t normalized[7];
    for (unsigned i = 0; i < 7; ++i) normalized[i] = regs[i];
    normalized[5] &= 0x7f;
    // The old NTP writer can store zero for Sunday; date validation is
    // independent of the weekday register. Do not normalize other errors.
    if (!normalized[3]) normalized[3] = 7;
    return decodeRtc(normalized, status, local);
}

bool encodeLegacyRtc(const CivilTime& local, uint8_t (&regs)[7]) {
    EpochSeconds civilEpoch;
    // Treat civil time as a calendar value, without applying a time zone.
    // The modern encoder validates the date and restricts years to 2000-2099.
    if (!toEpoch(local, civilEpoch) || !encodeRtcUtc(civilEpoch, regs)) return false;
    regs[5] |= 0x80;
    // Use valid ISO-style weekday values on the DS3231 (Monday=1, Sunday=7).
    // The old firmware's NTP Sunday=0 is tolerated on read only.
    regs[3] = regs[3] == 1 ? 7 : static_cast<uint8_t>(regs[3] - 1);
    return true;
}

RtcReadResult readRtc(const uint8_t (&regs)[7], uint8_t status, RtcBasis basis,
                      const TimeZone& zone, EpochSeconds& utc) {
    CivilTime civil;
    const RtcReadResult result = decodeRtc(regs, status, civil);
    if (result != RtcReadResult::ok) return result;
    if (basis == RtcBasis::unknown) return RtcReadResult::unknownBasis;
    if (basis == RtcBasis::local) return localToUtc(civil, zone, utc);
    if (basis != RtcBasis::utc) return RtcReadResult::unknownBasis;
    return toEpoch(civil, utc) ? RtcReadResult::ok : RtcReadResult::badRegisters;
}

bool encodeRtcUtc(EpochSeconds utc, uint8_t (&regs)[7]) {
    CivilTime civil;
    if (!fromEpoch(utc, civil) || civil.year < 2000 || civil.year > 2099) return false;
    regs[0] = asBcd(civil.second);
    regs[1] = asBcd(civil.minute);
    regs[2] = asBcd(civil.hour);
    regs[3] = static_cast<uint8_t>(weekday(civil.year, civil.month, civil.day) + 1);
    regs[4] = asBcd(civil.day);
    regs[5] = asBcd(civil.month);
    regs[6] = asBcd(static_cast<uint8_t>(civil.year - 2000));
    return true;
}

uint8_t statusWithoutOsf(uint8_t status) {
    return (status & 0x08) | 0x03;
}

bool clockFrame(EpochSeconds utc, const TimeZone& zone, bool hour24,
                uint8_t brightness, bool colon, DisplayFrame& frame) {
    CivilTime local;
    if (brightness > 10 || !utcToLocal(utc, zone, local)) return false;
    unsigned hour = local.hour;
    if (!hour24) hour = hour % 12 ? hour % 12 : 12;
    frame = hhmm(hour, local.minute, brightness, colon);
    return true;
}
}
