#include "manual_time.h"
#include <assert.h>
#include <string.h>

using namespace in12;

namespace {
class Form : public AdminForm {
public:
    const char* names[4] = {"revision","confirm","writeRtc","local"};
    const char* values[4] = {"7","1","1","2026-12-19T14:30:31"};
    size_t items = 4;
    size_t count() const override { return items; }
    bool read(size_t i,char* name,size_t nc,char* value,size_t vc) const override {
        if (i>=4 || strlen(names[i])>=nc || strlen(values[i])>=vc) return false;
        strcpy(name,names[i]);
        strcpy(value,values[i]);
        return true;
    }
};

class FakeRtc : public RtcBus {
public:
    uint8_t bytes[16] = {};
    unsigned operations = 0, failedOperation = 0;
    bool corrupt = false, stuckOsf = false, stuckEosc = false;
    bool clearBeforeVerification = false, calendarVerified = false;
    unsigned statusWrites = 0, calendarWrites = 0;
    bool advance = false;

    bool read(uint8_t reg,uint8_t* result,size_t count) override {
        if (++operations == failedOperation) return false;
        assert(reg+count <= sizeof bytes);
        memcpy(result,bytes+reg,count);
        if (reg==0 && count==7) {
            calendarVerified = true;
            if (corrupt) result[0] = 0x7f;
            if (advance) result[0] = 0x32;
        }
        return true;
    }
    bool write(uint8_t reg,const uint8_t* input,size_t count) override {
        if (++operations == failedOperation) return false;
        assert(reg+count <= sizeof bytes);
        if (reg==0x0f) {
            ++statusWrites;
            if (!calendarVerified) clearBeforeVerification = true;
            // Status register alarm flags are clear-on-zero, writing 1
            // leaves their existing value intact.
            const uint8_t alarms = bytes[15] & input[0] & 3;
            bytes[15] = (input[0] & 0x08) | alarms | (stuckOsf ? 0x80 : 0);
        } else if (reg==0x0e && stuckEosc) {
            bytes[14] = input[0] | 0x80;
        } else {
            if (reg==0) ++calendarWrites;
            memcpy(bytes+reg,input,count);
        }
        return true;
    }
};
}

int main() {
    const TimeZone eu{60,DstRule::eu};
    FakeRtc original;
    original.bytes[15]=0x8b;
    assert(writeLegacyVerified(original,{2026,12,20,14,30,31})==RtcWriteResult::ok);
    assert(original.bytes[2]==0x14 && original.bytes[3]==7 && original.bytes[5]==0x92);
    assert(original.bytes[15]==11 && original.statusWrites==1 && !original.clearBeforeVerification);
    for (unsigned cut=1;cut<=original.operations;++cut) {
        FakeRtc broken;
        broken.bytes[15]=0x8b;
        broken.failedOperation=cut;
        assert(writeLegacyVerified(broken,{2026,12,20,14,30,31})!=RtcWriteResult::ok);
    }
    Form form;
    ManualTimeRequest request{1234,false};
    EpochSeconds expected;
    assert(toEpoch({2026,12,19,13,30,31},expected));
    assert(decodeManualTimeForm(form,7,eu,request)==ManualTimeResult::ok);
    assert(request.utc==expected && request.writeRtc);
    form.values[2]="0";
    assert(decodeManualTimeForm(form,7,eu,request)==ManualTimeResult::ok && !request.writeRtc);
    auto expect = [&](ManualTimeResult code) {
        request={1234,false};
        assert(decodeManualTimeForm(form,7,eu,request)==code);
        assert(request.utc==1234 && !request.writeRtc);
    };
    form.values[0]="6"; expect(ManualTimeResult::staleRevision);
    form.values[0]="4294967296"; expect(ManualTimeResult::invalidValue);
    form.values[0]="07"; expect(ManualTimeResult::invalidValue);
    form.values[0]="7";
    form.values[1]="0"; expect(ManualTimeResult::confirmationRequired);
    form.values[1]="1";
    form.values[2]="true"; expect(ManualTimeResult::invalidValue);
    form.values[2]="1";
    form.values[3]="2026-03-29T02:30:00"; expect(ManualTimeResult::nonexistentLocalTime);
    form.values[3]="2026-10-25T02:30:00"; expect(ManualTimeResult::ambiguousLocalTime);
    form.values[3]="2000-01-01T00:00:00"; expect(ManualTimeResult::outOfRtcRange);
    form.values[3]="2100-01-01T01:00:00"; expect(ManualTimeResult::outOfRtcRange);
    form.values[3]="2025-02-29T00:00:00"; expect(ManualTimeResult::invalidValue);
    form.values[3]="2026-12-19 14:30:31"; expect(ManualTimeResult::invalidValue);
    form.values[3]="2026-12-19T14:30"; expect(ManualTimeResult::invalidValue);
    form.values[3]="2026-12-19T14:30:31Z"; expect(ManualTimeResult::malformed);
    form.values[3]="2026-12-19T14:30:31";
    form.names[1]="revision"; expect(ManualTimeResult::duplicateField);
    form.names[1]="unexpected"; expect(ManualTimeResult::unknownField);
    form.names[1]="confirm";
    form.items=3; expect(ManualTimeResult::malformed);
    form.items=4;
    assert(decodeManualTimeForm(form,7,{841,DstRule::eu},request)==ManualTimeResult::invalidTimeZone);

    ManualClock clock;
    EpochSeconds now=1234;
    assert(!clock.read(0,now) && now==1234);
    const uint32_t start=UINT32_MAX-400;
    assert(clock.set(expected,start));
    assert(clock.read(start+999,now) && now==expected);
    assert(clock.read(start+1000,now) && now==expected+1);
    assert(clock.read(start+1550,now) && now==expected+1);
    assert(clock.read(start+2000,now) && now==expected+2);
    // Retains elapsed time across multiple wraps if periodically serviced.
    assert(clock.read(start+UINT32_MAX,now));
    assert(now==expected+UINT32_MAX/1000u);
    assert(clock.read(start+UINT32_MAX-1,now));
    assert(now==expected+(int64_t(UINT32_MAX)*2)/1000);
    assert(!clock.set(0,start));
    assert(clock.active());
    clock.stop();
    assert(!clock.read(start,now));

    FakeRtc rtc;
    rtc.bytes[14]=0xb7;
    rtc.bytes[15]=0x8b;
    assert(writeRtcVerified(rtc,expected)==RtcWriteResult::ok);
    assert(rtc.bytes[14]==0x17 && rtc.bytes[15]==0x0b);
    assert(!rtc.clearBeforeVerification && rtc.statusWrites==1 && rtc.calendarWrites==1);
    uint8_t regs[7];
    memcpy(regs,rtc.bytes,sizeof regs);
    EpochSeconds readback;
    assert(readRtc(regs,rtc.bytes[15],RtcBasis::utc,{0,DstRule::off},readback)==RtcReadResult::ok);
    assert(readback==expected);
    const unsigned operations=rtc.operations;
    for (unsigned fail=1;fail<=operations;++fail) {
        FakeRtc broken;
        broken.bytes[14]=0xb7;
        broken.bytes[15]=0x8b;
        broken.failedOperation=fail;
        assert(writeRtcVerified(broken,expected)==RtcWriteResult::ioError);
        assert(!broken.clearBeforeVerification);
    }
    FakeRtc corrupted;
    corrupted.corrupt=true;
    corrupted.bytes[15]=0x80;
    assert(writeRtcVerified(corrupted,expected)==RtcWriteResult::verifyFailed);
    assert(corrupted.bytes[15]&0x80);
    assert(corrupted.statusWrites==0);
    FakeRtc stuck;
    stuck.stuckOsf=true;
    stuck.bytes[15]=0x80;
    assert(writeRtcVerified(stuck,expected)==RtcWriteResult::oscillatorStopped);
    FakeRtc stuckControl;
    stuckControl.stuckEosc=true;
    stuckControl.bytes[14]=0x80;
    assert(writeRtcVerified(stuckControl,expected)==RtcWriteResult::oscillatorStopped);
    assert(!stuckControl.calendarWrites);
    FakeRtc valid;
    assert(writeRtcVerified(valid,expected)==RtcWriteResult::ok && !valid.statusWrites);
    FakeRtc advanced;
    advanced.advance=true;
    assert(writeRtcVerified(advanced,expected)==RtcWriteResult::ok);
    FakeRtc invalid;
    assert(writeRtcVerified(invalid,0)==RtcWriteResult::badTime && !invalid.operations);
}
