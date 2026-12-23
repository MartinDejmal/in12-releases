#include "clock_time.h"
#include "display.h"
#include <assert.h>
#include <limits.h>
#include <stdint.h>

using namespace in12;

static EpochSeconds epoch(uint16_t year, uint8_t month, uint8_t day,
                          uint8_t hour, uint8_t minute, uint8_t second = 0) {
    EpochSeconds out = 0;
    assert(toEpoch({year,month,day,hour,minute,second},out));
    return out;
}

static void expectCivil(const CivilTime& civil, uint16_t year, uint8_t month, uint8_t day,
                        uint8_t hour, uint8_t minute, uint8_t second = 0) {
    assert(civil.year == year && civil.month == month && civil.day == day);
    assert(civil.hour == hour && civil.minute == minute && civil.second == second);
}

static void checkLocal(EpochSeconds utc, TimeZone zone, uint8_t day,
                       uint8_t hour, uint8_t minute, int16_t offset) {
    CivilTime local{};
    int16_t active = 100;
    assert(utcToLocal(utc,zone,local,&active));
    assert(local.day == day && local.hour == hour && local.minute == minute);
    assert(active == offset);
}

int main() {
    assert(epoch(1970,1,1,0,0) == 0);
    assert(epoch(1969,12,31,23,59,59) == -1);
    assert(epoch(2000,1,1,0,0) == 946684800);
    assert(epoch(2038,1,19,3,14,8) == 2147483648LL);
    assert(epoch(2099,12,31,23,59,59) == 4102444799LL);
    assert(epoch(2026,1,1,0,0) == 1767225600);

    CivilTime date{};
    assert(fromEpoch(-1,date));
    expectCivil(date,1969,12,31,23,59,59);
    assert(fromEpoch(2147483648LL,date));
    expectCivil(date,2038,1,19,3,14,8);
    EpochSeconds value = 123;
    assert(!toEpoch({1900,2,29,0,0,0},value));
    assert(!toEpoch({2100,2,29,0,0,0},value));
    assert(!toEpoch({2025,2,29,0,0,0},value));
    assert(!toEpoch({2024,2,0,0,0,0},value));
    assert(!toEpoch({2024,6,31,0,0,0},value));
    assert(!toEpoch({2024,1,1,24,0,0},value));
    assert(!toEpoch({2024,1,1,0,60,0},value));
    assert(!toEpoch({2024,1,1,0,0,60},value));
    assert(value == 123);
    assert(!fromEpoch(INT64_MIN,date));
    assert(!fromEpoch(INT64_MAX,date));
    expectCivil(date,2038,1,19,3,14,8);

    // Every civil day in supported range, including 1900 and 2100.
    EpochSeconds begin = epoch(1900,1,1,0,0);
    EpochSeconds end = epoch(2199,12,31,23,59,59);
    for (EpochSeconds instant = begin; instant <= end; instant += 86400) {
        assert(fromEpoch(instant,date));
        value = 0;
        assert(toEpoch(date,value));
        assert(value == instant);
        if (date.year >= 2000 && date.year <= 2099) {
            uint8_t regs[7];
            assert(encodeRtcUtc(instant + 86399,regs));
            assert(readRtc(regs,0,RtcBasis::utc,{0,DstRule::off},value) == RtcReadResult::ok);
            assert(value == instant + 86399);
        }
    }

    const TimeZone eu{60,DstRule::eu};
    checkLocal(epoch(2026,3,29,0,59),eu,29,1,59,60);
    checkLocal(epoch(2026,3,29,1,0),eu,29,3,0,120);
    checkLocal(epoch(2026,10,25,0,59),eu,25,2,59,120);
    checkLocal(epoch(2026,10,25,1,0),eu,25,2,0,60);
    checkLocal(epoch(2026,12,31,23,30),eu,1,0,30,60);
    assert(localToUtc({2026,3,29,2,0,0},eu,value) == RtcReadResult::nonexistentLocalTime);
    assert(localToUtc({2026,10,25,2,0,0},eu,value) == RtcReadResult::ambiguousLocalTime);
    assert(localToUtc({2026,3,29,3,0,0},eu,value) == RtcReadResult::ok);
    assert(value == epoch(2026,3,29,1,0));
    assert(localToUtc({2026,10,25,3,0,0},eu,value) == RtcReadResult::ok);
    assert(value == epoch(2026,10,25,2,0));

    const TimeZone us{-300,DstRule::us};
    checkLocal(epoch(2026,3,8,6,59),us,8,1,59,-300);
    checkLocal(epoch(2026,3,8,7,0),us,8,3,0,-240);
    checkLocal(epoch(2026,11,1,5,59),us,1,1,59,-240);
    checkLocal(epoch(2026,11,1,6,0),us,1,1,0,-300);
    assert(localToUtc({2026,3,8,2,30,0},us,value) == RtcReadResult::nonexistentLocalTime);
    assert(localToUtc({2026,11,1,1,30,0},us,value) == RtcReadResult::ambiguousLocalTime);
    assert(localToUtc({2026,11,1,2,0,0},us,value) == RtcReadResult::ok);
    assert(value == epoch(2026,11,1,7,0));

    const TimeZone fixed{330,DstRule::off};
    checkLocal(epoch(2026,6,1,0,0),fixed,1,5,30,330);
    checkLocal(epoch(2026,6,1,23,45),fixed,2,5,15,330);
    assert(!utcToLocal(0,{841,DstRule::off},date));
    assert(!utcToLocal(INT64_MAX,eu,date));
    assert(localToUtc({2026,1,1,0,0,0},{-841,DstRule::eu},value) ==
           RtcReadResult::invalidTimeZone);

    uint8_t rtc[7] = {0x59,0x45,0x23,3,0x29,0x02,0x24};
    assert(decodeRtc(rtc,0,date) == RtcReadResult::ok);
    expectCivil(date,2024,2,29,23,45,59);
    assert(readRtc(rtc,0,RtcBasis::utc,eu,value) == RtcReadResult::ok);
    assert(value == epoch(2024,2,29,23,45,59));
    assert(readRtc(rtc,0,RtcBasis::unknown,eu,value) == RtcReadResult::unknownBasis);
    assert(value == epoch(2024,2,29,23,45,59));
    assert(readRtc(rtc,0,RtcBasis::local,eu,value) == RtcReadResult::ok);
    assert(value == epoch(2024,2,29,22,45,59));
    assert(readRtc(rtc,0x80,RtcBasis::utc,eu,value) == RtcReadResult::oscillatorStopped);

    rtc[2] = 0x52; // 12 AM
    assert(decodeRtc(rtc,0,date) == RtcReadResult::ok && date.hour == 0);
    rtc[2] = 0x72; // 12 PM
    assert(decodeRtc(rtc,0,date) == RtcReadResult::ok && date.hour == 12);
    rtc[2] = 0x61; // 1 PM
    assert(decodeRtc(rtc,0,date) == RtcReadResult::ok && date.hour == 13);
    rtc[2] = 0x40; // 0 AM is invalid
    assert(decodeRtc(rtc,0,date) == RtcReadResult::badRegisters);
    rtc[2] = 0x24;
    assert(decodeRtc(rtc,0,date) == RtcReadResult::badRegisters);
    rtc[2] = 0x19;
    rtc[0] = 0x1a;
    assert(decodeRtc(rtc,0,date) == RtcReadResult::badRegisters);
    rtc[0] = 0x59;
    rtc[3] = 0;
    assert(decodeRtc(rtc,0,date) == RtcReadResult::badRegisters);
    rtc[3] = 7;
    rtc[5] = 0x82;
    assert(decodeRtc(rtc,0,date) == RtcReadResult::badRegisters);
    rtc[5] = 0x02;
    rtc[6] = 0x25;
    assert(decodeRtc(rtc,0,date) == RtcReadResult::badRegisters);
    assert(decodeRtc(rtc,0x7f,date) == RtcReadResult::badRegisters);

    assert(encodeRtcUtc(epoch(2026,12,19,14,30,31),rtc));
    assert(rtc[0] == 0x31 && rtc[1] == 0x30 && rtc[2] == 0x14 && rtc[3] == 7 &&
           rtc[4] == 0x19 && rtc[5] == 0x12 && rtc[6] == 0x26);
    assert(!encodeRtcUtc(epoch(1999,12,31,23,59),rtc));
    assert(!encodeRtcUtc(epoch(2100,1,1,0,0),rtc));
    assert(rtc[6] == 0x26);
    assert(statusWithoutOsf(0x88) == 0x0b);
    assert(statusWithoutOsf(0x84) == 0x03);

    DisplayFrame frame{};
    assert(clockFrame(epoch(2026,12,19,23,0),eu,false,5,true,frame));
    assert(frame.digits[0] == 1 && frame.digits[1] == 2 && frame.digits[2] == 0 &&
           frame.digits[3] == 0 && frame.brightness == 5 && frame.colon);
    assert(clockFrame(epoch(2026,12,19,12,45),eu,true,5,false,frame));
    assert(frame.digits[0] == 1 && frame.digits[1] == 3 && frame.digits[2] == 4 &&
           frame.digits[3] == 5 && !frame.colon);
    assert(clockFrame(epoch(2026,12,19,12,45),eu,false,5,false,frame));
    assert(frame.digits[0] == 0 && frame.digits[1] == 1 && frame.digits[2] == 4 &&
           frame.digits[3] == 5);
    assert(!clockFrame(0,{0,DstRule::off},true,11,false,frame));
    assert(frame.digits[1] == 1);
}
