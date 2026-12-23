#pragma once
#include "settings.h"

namespace in12 {
struct CalendarSample {
    CivilTime civil{};
    bool legacy = false;
};
struct RtcTransferDiagnostic {
    int8_t endCode = -1; // Wire.endTransmission result, -1 if not called.
    uint8_t requested = 0, received = 0, read = 0;
    bool ok() const {
        return requested && endCode==0 && received==requested && read==requested;
    }
};
struct RtcReadDiagnostic {
    RtcTransferDiagnostic calendar, status;
    uint8_t regs[7] = {}, statusByte = 0;
    RtcReadResult result = RtcReadResult::notRead;
};
// A sample remains unusable if either transfer fails or OSF is set.
RtcReadResult evaluateCalendarRead(RtcReadDiagnostic& diagnostic, CalendarSample& sample);
const char* rtcTransferName(const RtcTransferDiagnostic& diagnostic);
const char* rtcReadName(RtcReadResult result);
RtcReadResult decodeCalendar(const uint8_t (&regs)[7], uint8_t status, CalendarSample& sample);
void distrustCalendar(Settings& settings, RtcEvidence why);
RtcReadResult selectCalendar(Settings& settings, const CalendarSample& sample,
                             RtcBasis basis, RtcEvidence evidence);
RtcReadResult calendarUtc(const Settings& settings, const CalendarSample& sample, EpochSeconds& utc);
// Called only with a fresh validated NTP sample. Never writes the DS3231M.
bool compareCalendar(Settings& settings, const CalendarSample& sample, EpochSeconds utc);
const char* basisName(RtcBasis basis);
const char* evidenceName(RtcEvidence evidence);
}
