#include "rtc_auto_init.h"
#include <assert.h>
#include <string.h>
using namespace in12;

namespace {
Settings saved;
unsigned saves=0, failSave=0;
bool persist(const Settings& s) {
    assert(validateSettings(s));
    if (++saves==failSave) return false;
    saved=s;
    return true;
}
class FakeRtc : public RtcBus {
public:
    uint8_t bytes[16]={};
    unsigned writes=0, operations=0, failOperation=0;
    bool read(uint8_t reg,uint8_t* data,size_t n) override {
        if (++operations==failOperation) return false;
        memcpy(data,bytes+reg,n);
        return true;
    }
    bool write(uint8_t reg,const uint8_t* data,size_t n) override {
        if (++operations==failOperation) return false;
        assert(saved.rtcEvidence==RtcEvidence::pending && saves==1);
        ++writes;
        if (reg==15) bytes[15]=(data[0]&8)|(bytes[15]&data[0]&3);
        else memcpy(bytes+reg,data,n);
        return true;
    }
};
RtcReadDiagnostic osf() {
    RtcReadDiagnostic d;
    d.calendar.endCode=d.status.endCode=0;
    d.calendar.requested=d.calendar.received=d.calendar.read=7;
    d.status.requested=d.status.received=d.status.read=1;
    d.statusByte=0x8b;
    d.result=RtcReadResult::oscillatorStopped;
    return d;
}
void reset() { saved=Settings{}; saves=failSave=0; }
}
int main() {
    EpochSeconds utc;
    assert(toEpoch({2026,10,25,0,30,31},utc));
    unsigned operations;
    for (int hour=0;hour<2;++hour) {
        reset();
        Settings config;
        FakeRtc bus;
        bus.bytes[15]=0x8b;
        const EpochSeconds sample=utc+hour*3600;
        assert(initializeRtcFromNtp(bus,osf(),config,sample,persist)==RtcAutoInit::ok);
        assert(saves==2 && config.rtcEvidence==RtcEvidence::reference && config.rtcLegacy);
        assert(config.rtcBasis==RtcBasis::local && config.rtcOffset==120-hour*60);
        assert(bus.bytes[2]==0x02 && bus.bytes[3]==7 && bus.bytes[5]==0x90 && bus.bytes[15]==11);
        uint8_t regs[7];
        memcpy(regs,bus.bytes,7);
        CalendarSample calendar;
        EpochSeconds verified;
        assert(decodeCalendar(regs,bus.bytes[15],calendar)==RtcReadResult::ok);
        assert(calendarUtc(saved,calendar,verified)==RtcReadResult::ok && verified==sample);
        operations=bus.operations;
    }
    reset();
    FakeRtc noOsf;
    Settings config;
    RtcReadDiagnostic read=osf();
    read.statusByte=0;
    assert(initializeRtcFromNtp(noOsf,read,config,utc,persist)==RtcAutoInit::noOsf);
    read=osf(); read.calendar.endCode=2;
    assert(initializeRtcFromNtp(noOsf,read,config,utc,persist)==RtcAutoInit::noOsf);
    assert(!noOsf.operations && !saves);
    assert(initializeRtcFromNtp(noOsf,osf(),config,0,persist)==RtcAutoInit::badTime);
    assert(!noOsf.operations && !saves);
    failSave=1;
    assert(initializeRtcFromNtp(noOsf,osf(),config,utc,persist)==RtcAutoInit::pendingStorageFailed);
    assert(!noOsf.operations && config.rtcEvidence==RtcEvidence::pending);
    for (unsigned cut=1;cut<=operations;++cut) {
        reset(); config=Settings{};
        FakeRtc broken;
        broken.bytes[15]=0x80;
        broken.failOperation=cut;
        assert(initializeRtcFromNtp(broken,osf(),config,utc,persist)==RtcAutoInit::ioError);
        assert(config.rtcEvidence==RtcEvidence::pending && saved.rtcEvidence==RtcEvidence::pending);
        const unsigned prior=broken.operations;
        assert(initializeRtcFromNtp(broken,osf(),saved,utc,persist)==RtcAutoInit::pending);
        assert(broken.operations==prior && saves==1);
    }
    reset(); config=Settings{};
    FakeRtc finalSave;
    finalSave.bytes[15]=0x80;
    failSave=2;
    assert(initializeRtcFromNtp(finalSave,osf(),config,utc,persist)==RtcAutoInit::finalStorageFailed);
    assert(config.rtcEvidence==RtcEvidence::pending && saved.rtcEvidence==RtcEvidence::pending);
    assert(finalSave.bytes[15]==0);
}
