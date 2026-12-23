#include "clock_time.h"
#include <assert.h>
#include <string.h>

using namespace in12;

static void equals(const CivilTime& a, const CivilTime& b) {
    assert(a.year==b.year && a.month==b.month && a.day==b.day &&
           a.hour==b.hour && a.minute==b.minute && a.second==b.second);
}

int main() {
    // Winter, 2026-12-19, month CE bit set by original firmware.
    const CivilTime local{2026,12,19,14,30,31};
    uint8_t rtc[7] = {0x31,0x30,0x14,0x06,0x19,0x92,0x26};
    CivilTime parsed{};
    assert(decodeLegacyRtc(rtc,0,parsed)==RtcReadResult::ok);
    equals(parsed,local);
    assert(decodeRtc(rtc,0,parsed)==RtcReadResult::badRegisters);
    EpochSeconds utc=1;
    assert(readRtc(rtc,0,RtcBasis::local,{60,DstRule::eu},utc)==RtcReadResult::badRegisters);
    assert(utc==1);
    assert(localToUtc(parsed,{60,DstRule::eu},utc)==RtcReadResult::ok);
    CivilTime actualUtc{};
    assert(fromEpoch(utc,actualUtc));
    equals(actualUtc,{2026,12,19,13,30,31});

    uint8_t modern[7];
    assert(encodeRtcUtc(utc,modern));
    assert(modern[5]==0x12 && modern[2]==0x13 && modern[3]==7);
    assert(decodeLegacyRtc(modern,0,parsed)==RtcReadResult::badRegisters);
    assert(decodeRtc(modern,0,parsed)==RtcReadResult::ok);
    equals(parsed,actualUtc);
    assert(encodeLegacyRtc(local,rtc));
    assert(rtc[0]==0x31 && rtc[1]==0x30 && rtc[2]==0x14 &&
           rtc[3]==6 && rtc[4]==0x19 && rtc[5]==0x92 && rtc[6]==0x26);

    // Every date in supported range, including legacy CE and weekday
    // conventions. Conversion uses local civil values, without a zone.
    EpochSeconds first,last;
    assert(toEpoch({2000,1,1,0,0,0},first));
    assert(toEpoch({2099,12,31,0,0,0},last));
    for (EpochSeconds epoch=first;epoch<=last;epoch+=86400) {
        CivilTime day;
        assert(fromEpoch(epoch+86399,day));
        assert(encodeLegacyRtc(day,rtc));
        assert((rtc[5]&0x80) && rtc[3]>=1 && rtc[3]<=7);
        assert(decodeLegacyRtc(rtc,0,parsed)==RtcReadResult::ok);
        equals(parsed,day);
        // Sunday=0 was emitted by SV1.2. Accept this historical encoding.
        if (rtc[3]==7) {
            rtc[3]=0;
            assert(decodeLegacyRtc(rtc,0,parsed)==RtcReadResult::ok);
            equals(parsed,day);
        }
    }
    assert(encodeLegacyRtc({2026,12,20,0,0,0},rtc) && rtc[3]==7);
    assert(encodeLegacyRtc({2026,12,21,0,0,0},rtc) && rtc[3]==1);
    assert(encodeLegacyRtc({2000,1,1,0,0,0},rtc) && rtc[5]==0x81 && rtc[6]==0);
    assert(decodeLegacyRtc(rtc,0,parsed)==RtcReadResult::ok && parsed.year==2000);

    // The original year-2000 writer produced invalid BCD 0xa0 with bit7=0.
    // Neither modern nor legacy validation accepts that historic defect.
    rtc[5]=0x01; rtc[6]=0xa0;
    assert(decodeRtc(rtc,0,parsed)==RtcReadResult::badRegisters);
    assert(decodeLegacyRtc(rtc,0,parsed)==RtcReadResult::badRegisters);
    rtc[5]=0x81;
    assert(decodeLegacyRtc(rtc,0,parsed)==RtcReadResult::badRegisters);

    assert(encodeLegacyRtc(local,rtc));
    const CivilTime unchanged=parsed;
    assert(decodeLegacyRtc(rtc,0x80,parsed)==RtcReadResult::oscillatorStopped);
    equals(parsed,unchanged);
    assert(decodeLegacyRtc(rtc,0x40,parsed)==RtcReadResult::badRegisters);
    rtc[5]=0xb2;
    assert(decodeLegacyRtc(rtc,0,parsed)==RtcReadResult::badRegisters);
    rtc[5]=0x92; rtc[3]=8;
    assert(decodeLegacyRtc(rtc,0,parsed)==RtcReadResult::badRegisters);
    rtc[3]=6; rtc[1]=0x6a;
    assert(decodeLegacyRtc(rtc,0,parsed)==RtcReadResult::badRegisters);
    assert(encodeLegacyRtc(local,rtc));
    rtc[4]=0x32;
    assert(decodeLegacyRtc(rtc,0,parsed)==RtcReadResult::badRegisters);
    assert(encodeLegacyRtc(local,rtc));
    uint8_t copy[7]; memcpy(copy,rtc,sizeof copy);
    assert(!encodeLegacyRtc({2100,1,1,0,0,0},rtc) && !memcmp(copy,rtc,sizeof rtc));
    assert(!encodeLegacyRtc({1999,12,31,0,0,0},rtc) && !memcmp(copy,rtc,sizeof rtc));
    assert(!encodeLegacyRtc({2025,2,29,0,0,0},rtc) && !memcmp(copy,rtc,sizeof rtc));

    // Legacy calendar reads may be valid even when current local DST
    // conversion is ambiguous or has no corresponding UTC instant.
    assert(encodeLegacyRtc({2026,10,25,2,30,0},rtc));
    assert(decodeLegacyRtc(rtc,0,parsed)==RtcReadResult::ok);
    assert(localToUtc(parsed,{60,DstRule::eu},utc)==RtcReadResult::ambiguousLocalTime);
    assert(encodeLegacyRtc({2026,3,29,2,30,0},rtc));
    assert(decodeLegacyRtc(rtc,0,parsed)==RtcReadResult::ok);
    assert(localToUtc(parsed,{60,DstRule::eu},utc)==RtcReadResult::nonexistentLocalTime);
}
