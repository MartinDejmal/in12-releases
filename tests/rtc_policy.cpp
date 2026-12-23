#include "rtc_wire.h"
#include <cassert>
#include <cstring>

using namespace in12;
static EpochSeconds epoch(const CivilTime& t) {
    EpochSeconds value;
    assert(toEpoch(t,value));
    return value;
}
static CalendarSample original(const CivilTime& t) {
    uint8_t bytes[7];
    CalendarSample sample;
    assert(encodeLegacyRtc(t,bytes));
    assert(decodeCalendar(bytes,0,sample)==RtcReadResult::ok && sample.legacy);
    return sample;
}
static void checkWall(const Settings& s,const CivilTime& raw,unsigned hour,unsigned minute) {
    EpochSeconds utc;
    CivilTime local;
    assert(calendarUtc(s,original(raw),utc)==RtcReadResult::ok);
    assert(utcToLocal(utc,s.zone,local));
    assert(local.hour==hour && local.minute==minute);
}
struct WireProbe {
    uint8_t pointer=0, endCode=0, available=7, readable=7, index=0;
    bool stopped=false, accept=true;
    void beginTransmission(uint8_t address) { assert(address==0x68); stopped=false; index=0; }
    size_t write(uint8_t reg) { pointer=reg; return accept?1:0; }
    uint8_t endTransmission(bool stop=true) { assert(stop); stopped=true; return endCode; }
    uint8_t requestFrom(uint8_t address,uint8_t count) {
        assert(stopped && !endCode && accept && address==0x68);
        assert((pointer==0 && count==7) || (pointer==15 && count==1));
        return available;
    }
    int read() { return index<readable?++index:-1; }
};
static void testTransport() {
    WireProbe bus;
    RtcTransferDiagnostic d;
    uint8_t data[8]={};
    assert(readRtcRegisters(bus,0,data,7,&d) && d.ok() && data[6]==7 && !data[7]);
    bus.endCode=2;
    assert(!readRtcRegisters(bus,0,data,7,&d) && d.endCode==2 && !d.received && bus.stopped);
    bus.endCode=0;
    bus.available=5;
    assert(!readRtcRegisters(bus,0,data,7,&d) && d.read==5);
    bus.available=7;bus.readable=3;
    assert(!readRtcRegisters(bus,0,data,7,&d) && d.read==3);
    bus.available=1;
    assert(readRtcRegisters(bus,15,data,1,&d) && d.read==1);
    bus.accept=false;
    assert(!readRtcRegisters(bus,15,data,1,&d) && d.endCode==-1 && bus.stopped);
}
int main() {
    testTransport();
    Settings s;
    const auto winter=original({2026,12,19,14,30,31});
    RtcReadDiagnostic diagnostic;
    CalendarSample measured=original({2026,1,1,1,2,3});
    assert(!strcmp(rtcReadName(diagnostic.result),"notRead"));
    assert(!strcmp(rtcTransferName(diagnostic.calendar),"notRead"));
    assert(encodeLegacyRtc(winter.civil,diagnostic.regs));
    diagnostic.calendar.requested=7;
    assert(!strcmp(rtcTransferName(diagnostic.calendar),"pointerBuffer"));
    diagnostic.calendar.endCode=2;
    assert(!strcmp(rtcTransferName(diagnostic.calendar),"pointerTransfer"));
    assert(evaluateCalendarRead(diagnostic,measured)==RtcReadResult::ioError);
    assert(measured.civil.month==1);
    diagnostic.calendar.endCode=0;
    assert(!strcmp(rtcTransferName(diagnostic.calendar),"shortRequest"));
    diagnostic.calendar.received=7;
    diagnostic.calendar.read=6;
    assert(!strcmp(rtcTransferName(diagnostic.calendar),"shortRead"));
    diagnostic.calendar.read=7;
    assert(diagnostic.calendar.ok());
    diagnostic.status.requested=1;
    diagnostic.status.endCode=0;
    assert(evaluateCalendarRead(diagnostic,measured)==RtcReadResult::ioError);
    assert(measured.civil.month==1);
    diagnostic.status.received=diagnostic.status.read=1;
    diagnostic.statusByte=0x8b;
    assert(evaluateCalendarRead(diagnostic,measured)==RtcReadResult::oscillatorStopped);
    assert(!strcmp(rtcReadName(diagnostic.result),"oscillatorStopped"));
    assert(measured.civil.month==1);
    diagnostic.statusByte=0x4b;
    assert(evaluateCalendarRead(diagnostic,measured)==RtcReadResult::badRegisters);
    diagnostic.statusByte=0x0b;
    diagnostic.regs[1]=0x6a;
    assert(evaluateCalendarRead(diagnostic,measured)==RtcReadResult::badRegisters);
    assert(measured.civil.month==1);
    diagnostic.regs[1]=0x30;
    assert(evaluateCalendarRead(diagnostic,measured)==RtcReadResult::ok);
    assert(measured.legacy && epoch(measured.civil)==epoch(winter.civil));
    assert(!strcmp(rtcReadName(diagnostic.result),"ok"));
    EpochSeconds utc=0;
    assert(calendarUtc(s,winter,utc)==RtcReadResult::unknownBasis);
    assert(selectCalendar(s,winter,RtcBasis::local,RtcEvidence::legacy)==RtcReadResult::ok);
    assert(s.rtcOffset==60 && s.rtcLegacy && validateSettings(s));
    assert(calendarUtc(s,winter,utc)==RtcReadResult::ok);
    assert(utc==epoch({2026,12,19,13,30,31}));
    assert(compareCalendar(s,winter,utc+2) && s.rtcEvidence==RtcEvidence::reference);
    assert(!compareCalendar(s,winter,utc));
    // Hardware is free-running on UTC+1 throughout the year. Neither transition
    // writes to the original calendar or adds the zone twice.
    checkWall(s,{2026,3,29,1,59,59},1,59);
    checkWall(s,{2026,3,29,2,0,0},3,0);
    checkWall(s,{2026,10,25,1,59,59},2,59);
    checkWall(s,{2026,10,25,2,0,0},2,0);
    checkWall(s,{2026,7,1,23,30,0},0,30);
    Settings summer;
    assert(selectCalendar(summer,original({2026,7,1,14,0,0}),RtcBasis::local,RtcEvidence::manual)==RtcReadResult::ok);
    assert(summer.rtcOffset==120);
    checkWall(summer,{2026,12,19,14,30,31},13,30);
    assert(selectCalendar(summer,original({2026,10,25,2,30,0}),RtcBasis::local,RtcEvidence::manual)==RtcReadResult::ambiguousLocalTime);
    assert(selectCalendar(summer,original({2026,3,29,2,30,0}),RtcBasis::local,RtcEvidence::manual)==RtcReadResult::nonexistentLocalTime);
    assert(summer.rtcOffset==120);
    // Mismatched NTP may disable the fallback, never overwrite a manual choice.
    assert(compareCalendar(summer,winter,utc) && summer.rtcEvidence==RtcEvidence::conflict);
    assert(!compareCalendar(summer,winter,utc) && summer.rtcBasis==RtcBasis::unknown);
    distrustCalendar(summer,RtcEvidence::pending);
    assert(!compareCalendar(summer,winter,utc));
    assert(calendarUtc(summer,winter,utc)==RtcReadResult::unknownBasis);
    assert(selectCalendar(summer,winter,RtcBasis::unknown,RtcEvidence::manual)==RtcReadResult::ok);
    assert(compareCalendar(summer,winter,utc) && summer.rtcOffset==60);
    uint8_t bytes[7];
    assert(encodeRtcUtc(utc,bytes));
    CalendarSample modern;
    assert(decodeCalendar(bytes,0,modern)==RtcReadResult::ok && !modern.legacy);
    assert(calendarUtc(s,modern,utc)==RtcReadResult::unknownBasis);
    Settings blank;
    assert(compareCalendar(blank,modern,utc) && blank.rtcBasis==RtcBasis::utc && blank.rtcOffset==0);
    assert(decodeCalendar(bytes,0x80,modern)==RtcReadResult::oscillatorStopped);
    Settings ambiguous;
    ambiguous.zone={1,DstRule::off};
    assert(compareCalendar(ambiguous,modern,utc));
    assert(ambiguous.rtcEvidence==RtcEvidence::conflict);
    Settings recover;
    assert(compareCalendar(recover,original({2026,10,25,2,30,0}),epoch({2026,10,25,0,30,0})));
    assert(recover.rtcOffset==120);
    assert(!strcmp(basisName(recover.rtcBasis),"local") && !strcmp(evidenceName(recover.rtcEvidence),"reference"));
}
