#include "boot_guard.h"
#include <assert.h>

using namespace in12;

namespace {
class FakeRtc final : public BootStorage {
public:
    uint32_t data[bootGuardWords] = {};
    unsigned reads = 0, writes = 0;
    bool readFails = false, writeFails = false, corruptWrite = false;
    bool verifyReadFails = false;

    bool read(uint32_t (&words)[bootGuardWords]) override {
        ++reads;
        if (readFails || (verifyReadFails && writes)) return false;
        for (unsigned i=0;i<bootGuardWords;++i) words[i]=data[i];
        return true;
    }
    bool write(const uint32_t (&words)[bootGuardWords]) override {
        ++writes;
        if (writeFails) return false;
        for (unsigned i=0;i<bootGuardWords;++i) data[i]=words[i];
        if (corruptWrite) data[4]^=1;
        return true;
    }
};
}

int main() {
    FakeRtc rtc;
    BootGuard guard;
    guard.begin(rtc,BootReset::cold,0,42);
    assert(!guard.rescue() && guard.failures()==0 && guard.persistenceAvailable());
    assert(guard.recordStatus()==BootRecordStatus::fresh && rtc.writes==1 && rtc.reads==2);
    guard.begin(rtc,BootReset::warm,0,42);
    assert(!guard.rescue() && guard.failures()==1);
    guard.begin(rtc,BootReset::warm,0,42);
    assert(!guard.rescue() && guard.failures()==2);
    guard.begin(rtc,BootReset::warm,0,42);
    assert(guard.rescue() && guard.failures()==3 && guard.reason()==BootRescueReason::failedStarts);
    const auto latchedWrites = rtc.writes;
    guard.poll(0,true);
    guard.poll(60000,true);
    assert(!guard.healthy() && guard.rescue() && rtc.writes==latchedWrites);
    assert(guard.plannedRestart());
    guard.begin(rtc,BootReset::warm,0,42);
    assert(guard.rescue() && guard.failures()==3 && rtc.writes==latchedWrites);
    guard.begin(rtc,BootReset::cold,0,42); // Retained RTC latch despite power-on reason.
    assert(guard.rescue() && guard.failures()==3 && rtc.writes==latchedWrites);

    assert(guard.requestRetry());
    assert(guard.rescue() && guard.failures()==0); // Active boot remains rescue.
    assert(guard.plannedRestart());
    guard.begin(rtc,BootReset::warm,0,42);
    assert(!guard.rescue() && guard.failures()==0);
    assert(!guard.requestRetry());
    guard.begin(rtc,BootReset::warm,0,42);
    assert(guard.failures()==1);
    guard.begin(rtc,BootReset::cold,0,42);
    assert(!guard.rescue() && guard.failures()==0);

    // Interrupted observation does not mark a partly functioning boot healthy.
    const uint32_t start=UINT32_MAX-400;
    guard.poll(start,true);
    guard.poll(start+59999,true);
    assert(!guard.healthy());
    guard.poll(start+60000,false);
    guard.poll(start+60001,true);
    guard.poll(start+120000,true);
    assert(!guard.healthy());
    guard.poll(start+120001,true);
    assert(guard.healthy() && !guard.rescue() && guard.failures()==0);
    const auto healthyWrites=rtc.writes;
    guard.poll(start+180001,true);
    assert(rtc.writes==healthyWrites);
    guard.begin(rtc,BootReset::warm,0,42);
    assert(!guard.rescue() && guard.failures()==0);

    // Planned restart of a not-yet-healthy boot breaks the failure streak.
    guard.begin(rtc,BootReset::warm,0,42);
    assert(guard.failures()==1);
    assert(guard.plannedRestart());
    guard.begin(rtc,BootReset::warm,0,42);
    assert(!guard.rescue() && guard.failures()==0);

    // Display fault and manual rescue both latch. A committed update clears
    // old rescue state before booting a new image.
    assert(guard.requestRescue(BootRescueReason::display));
    assert(guard.rescue() && guard.reason()==BootRescueReason::display);
    guard.begin(rtc,BootReset::warm,0,42);
    assert(guard.rescue() && guard.reason()==BootRescueReason::display);
    assert(guard.requestRescue());
    assert(guard.reason()==BootRescueReason::manual);
    assert(guard.plannedRestart(true));
    assert(guard.rescue());
    guard.begin(rtc,BootReset::warm,0,42);
    assert(!guard.rescue() && guard.failures()==0);
    assert(guard.requestRescue());
    guard.begin(rtc,BootReset::warm,0,43);
    assert(!guard.rescue() && guard.recordStatus()==BootRecordStatus::firmwareChanged);

    // Missing RTC record (e.g. first boot from SV1.2) is allowed, even warm.
    FakeRtc empty;
    guard.begin(empty,BootReset::warm,0);
    assert(!guard.rescue() && guard.recordStatus()==BootRecordStatus::fresh);
    empty.data[4]^=1;
    guard.begin(empty,BootReset::warm,0);
    assert(guard.rescue() && guard.recordStatus()==BootRecordStatus::corrupt);
    assert(guard.reason()==BootRescueReason::storageUnavailable && guard.persistenceAvailable());
    guard.begin(empty,BootReset::warm,0);
    assert(guard.rescue() && guard.recordStatus()==BootRecordStatus::valid);
    assert(guard.requestRetry());
    guard.begin(empty,BootReset::warm,0);
    empty.data[4]^=1;
    guard.begin(empty,BootReset::cold,0);
    assert(!guard.rescue() && guard.recordStatus()==BootRecordStatus::corrupt && guard.failures()==0);

    // No repeated RTC writes after a read, write or verification failure.
    FakeRtc readError;
    readError.readFails=true;
    guard.begin(readError,BootReset::warm,0);
    assert(guard.rescue() && !guard.persistenceAvailable() && readError.writes==0);
    assert(guard.recordStatus()==BootRecordStatus::unavailable);
    assert(!guard.requestRetry());
    assert(!guard.requestRescue(BootRescueReason::display));
    assert(guard.rescue() && guard.reason()==BootRescueReason::display);
    assert(!guard.plannedRestart(true) && readError.writes==0);
    FakeRtc writeError;
    writeError.writeFails=true;
    guard.begin(writeError,BootReset::cold,0);
    assert(guard.rescue() && !guard.persistenceAvailable() && writeError.writes==1);
    guard.poll(60001,true);
    assert(!guard.requestRescue() && !guard.requestRetry());
    assert(writeError.writes==1);
    FakeRtc corruptWrite;
    corruptWrite.corruptWrite=true;
    guard.begin(corruptWrite,BootReset::cold,0);
    assert(guard.rescue() && !guard.persistenceAvailable() && corruptWrite.writes==1);
    FakeRtc verifyReadError;
    verifyReadError.verifyReadFails=true;
    guard.begin(verifyReadError,BootReset::cold,0);
    assert(guard.rescue() && !guard.persistenceAvailable() && verifyReadError.writes==1);

    // Failure while marking health leaves the running display healthy in RAM.
    FakeRtc lateError;
    guard.begin(lateError,BootReset::cold,0);
    lateError.writeFails=true;
    guard.poll(0,true);
    guard.poll(60000,true);
    assert(guard.healthy() && !guard.rescue() && !guard.persistenceAvailable());
    guard.poll(99999,true);
    assert(lateError.writes==2);

    // Failure to store a retry never leaves the current rescue boot.
    FakeRtc retryError;
    guard.begin(retryError,BootReset::cold,0);
    assert(guard.requestRescue());
    retryError.writeFails=true;
    assert(!guard.requestRetry());
    assert(guard.rescue() && !guard.persistenceAvailable());
    assert(!guard.requestRetry());
    retryError.writeFails=false;
    guard.begin(retryError,BootReset::warm,0);
    assert(guard.rescue() && guard.reason()==BootRescueReason::manual);
}
