#include "rtc_auto_init.h"

namespace in12 {
const char* rtcAutoInitName(RtcAutoInit result) {
    switch (result) {
    case RtcAutoInit::waitingForBoot: return "waitingForBoot";
    case RtcAutoInit::noOsf: return "noOsf";
    case RtcAutoInit::pending: return "pending";
    case RtcAutoInit::waitingForNtp: return "waitingForNtp";
    case RtcAutoInit::badTime: return "badTime";
    case RtcAutoInit::pendingStorageFailed: return "pendingStorageFailed";
    case RtcAutoInit::ioError: return "ioError";
    case RtcAutoInit::verifyFailed: return "verifyFailed";
    case RtcAutoInit::oscillatorStopped: return "oscillatorStopped";
    case RtcAutoInit::finalStorageFailed: return "finalStorageFailed";
    case RtcAutoInit::ok: return "ok";
    }
    return "unknown";
}
RtcAutoInit initializeRtcFromNtp(RtcBus& bus, const RtcReadDiagnostic& read,
                                Settings& config, EpochSeconds utc,
                                bool (*persist)(const Settings&)) {
    if (config.rtcEvidence==RtcEvidence::pending) return RtcAutoInit::pending;
    if (!read.calendar.ok() || !read.status.ok() ||
        read.result!=RtcReadResult::oscillatorStopped || !(read.statusByte&0x80))
        return RtcAutoInit::noOsf;
    CivilTime local;
    int16_t offset;
    uint8_t regs[7];
    if (!utcToLocal(utc,config.zone,local,&offset) || !encodeLegacyRtc(local,regs))
        return RtcAutoInit::badTime;

    Settings next=config;
    distrustCalendar(next,RtcEvidence::pending);
    // Fail closed in RAM even if durable persistence or the display restart fails.
    config=next;
    if (!persist(next)) return RtcAutoInit::pendingStorageFailed;
    switch (writeLegacyVerified(bus,local)) {
    case RtcWriteResult::badTime: return RtcAutoInit::badTime;
    case RtcWriteResult::ioError: return RtcAutoInit::ioError;
    case RtcWriteResult::verifyFailed: return RtcAutoInit::verifyFailed;
    case RtcWriteResult::oscillatorStopped: return RtcAutoInit::oscillatorStopped;
    case RtcWriteResult::ok: break;
    }
    // UTC gives the exact occurrence during the autumn overlap. The RTC
    // retains the fixed active offset even after the next DST transition.
    next.rtcBasis=RtcBasis::local;
    next.rtcEvidence=RtcEvidence::reference;
    next.rtcOffset=offset;
    next.rtcLegacy=true;
    if (!persist(next)) return RtcAutoInit::finalStorageFailed;
    config=next;
    return RtcAutoInit::ok;
}
}
