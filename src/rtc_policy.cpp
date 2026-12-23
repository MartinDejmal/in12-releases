#include "rtc_policy.h"
namespace in12 {
const char* basisName(RtcBasis basis) {
    return basis==RtcBasis::utc?"utc":basis==RtcBasis::local?"local":"unknown";
}
const char* evidenceName(RtcEvidence evidence) {
    switch (evidence) {
    case RtcEvidence::reference: return "reference";
    case RtcEvidence::manual: return "manual";
    case RtcEvidence::legacy: return "legacy";
    case RtcEvidence::pending: return "pending";
    case RtcEvidence::conflict: return "conflict";
    default: return "unknown";
    }
}
const char* rtcTransferName(const RtcTransferDiagnostic& d) {
    if (!d.requested) return "notRead";
    if (d.endCode<0) return "pointerBuffer";
    if (d.endCode) return "pointerTransfer";
    if (d.received!=d.requested) return "shortRequest";
    if (d.read!=d.requested) return "shortRead";
    return "ok";
}
const char* rtcReadName(RtcReadResult result) {
    switch (result) {
    case RtcReadResult::ok: return "ok";
    case RtcReadResult::oscillatorStopped: return "oscillatorStopped";
    case RtcReadResult::badRegisters: return "badRegisters";
    case RtcReadResult::unknownBasis: return "unknownBasis";
    case RtcReadResult::ambiguousLocalTime: return "ambiguousLocalTime";
    case RtcReadResult::nonexistentLocalTime: return "nonexistentLocalTime";
    case RtcReadResult::invalidTimeZone: return "invalidTimeZone";
    case RtcReadResult::ioError: return "ioError";
    default: return "notRead";
    }
}
RtcReadResult evaluateCalendarRead(RtcReadDiagnostic& d, CalendarSample& sample) {
    d.result = d.calendar.ok() && d.status.ok()
        ? decodeCalendar(d.regs,d.statusByte,sample) : RtcReadResult::ioError;
    return d.result;
}
RtcReadResult decodeCalendar(const uint8_t (&regs)[7], uint8_t status, CalendarSample& sample) {
    CalendarSample value;
    value.legacy=(regs[5]&0x80)!=0;
    const auto rc=value.legacy ? decodeLegacyRtc(regs,status,value.civil) : decodeRtc(regs,status,value.civil);
    if (rc==RtcReadResult::ok) sample=value;
    return rc;
}
void distrustCalendar(Settings& s, RtcEvidence why) {
    s.rtcBasis=RtcBasis::unknown;
    s.rtcOffset=noRtcOffset;
    s.rtcLegacy=false;
    s.rtcEvidence=why;
}
RtcReadResult selectCalendar(Settings& s, const CalendarSample& sample,
                             RtcBasis basis, RtcEvidence evidence) {
    if (basis==RtcBasis::unknown) {
        distrustCalendar(s,RtcEvidence::unknown);
        return RtcReadResult::ok;
    }
    EpochSeconds raw,utc;
    if (!toEpoch(sample.civil,raw)) return RtcReadResult::badRegisters;
    int16_t offset=0;
    if (basis==RtcBasis::local) {
        const auto rc=localToUtc(sample.civil,s.zone,utc);
        if (rc!=RtcReadResult::ok) return rc;
        offset=static_cast<int16_t>((raw-utc)/60);
    } else if (basis!=RtcBasis::utc) return RtcReadResult::unknownBasis;
    s.rtcBasis=basis;
    s.rtcOffset=offset;
    s.rtcEvidence=evidence;
    s.rtcLegacy=sample.legacy;
    return RtcReadResult::ok;
}
RtcReadResult calendarUtc(const Settings& s, const CalendarSample& sample, EpochSeconds& utc) {
    if (s.rtcBasis==RtcBasis::unknown || sample.legacy!=s.rtcLegacy ||
        s.rtcEvidence==RtcEvidence::pending || s.rtcEvidence==RtcEvidence::conflict)
        return RtcReadResult::unknownBasis;
    EpochSeconds raw;
    if (!toEpoch(sample.civil,raw)) return RtcReadResult::badRegisters;
    if (s.rtcBasis==RtcBasis::local && s.rtcOffset==noRtcOffset)
        return localToUtc(sample.civil,s.zone,utc); // old v1 record
    utc=raw-(s.rtcBasis==RtcBasis::utc ? 0 : s.rtcOffset*60);
    return RtcReadResult::ok;
}
bool compareCalendar(Settings& s, const CalendarSample& sample, EpochSeconds utc) {
    // A partially written calendar must be repaired or explicitly confirmed.
    if (s.rtcEvidence==RtcEvidence::pending) return false;
    EpochSeconds raw;
    if (!toEpoch(sample.civil,raw)) return false;
    // Allow slow drift, but never accept two candidate offsets at once.
    auto fits=[&](int offset) {
        const auto delta=raw-utc-offset*60;
        return delta>=-120 && delta<=120;
    };
    if (s.rtcBasis!=RtcBasis::unknown && s.rtcLegacy==sample.legacy &&
        s.rtcOffset!=noRtcOffset && fits(s.rtcOffset)) {
        if (s.rtcEvidence!=RtcEvidence::legacy) return false;
        s.rtcEvidence=RtcEvidence::reference;
        return true;
    }
    const int standard=s.zone.offsetMinutes;
    const int candidates[]={0,standard,standard+60};
    unsigned hits=0;
    int offset=0;
    for (unsigned i=0;i<(s.zone.dst==DstRule::off?2u:3u);++i) {
        if ((i && !candidates[i]) || !fits(candidates[i])) continue;
        offset=candidates[i];
        ++hits;
    }
    // Never silently reinterpret a manual choice. An unconfirmed legacy
    // calendar, however, may still be ticking at the previous DST offset.
    if (hits!=1 || s.rtcEvidence==RtcEvidence::manual ||
        (s.rtcBasis!=RtcBasis::unknown && s.rtcLegacy!=sample.legacy)) {
        if (s.rtcEvidence==RtcEvidence::conflict) return false;
        distrustCalendar(s,RtcEvidence::conflict);
        return true;
    }
    if (s.rtcEvidence==RtcEvidence::conflict) return false;
    s.rtcBasis=offset ? RtcBasis::local : RtcBasis::utc;
    s.rtcOffset=static_cast<int16_t>(offset);
    s.rtcLegacy=sample.legacy;
    s.rtcEvidence=RtcEvidence::reference;
    return true;
}
}
