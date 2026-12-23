#pragma once
#include <stddef.h>
#include <stdint.h>
#include "clock_time.h"
#include "controls.h"

namespace in12 {

enum class RtcEvidence : uint8_t { unknown, reference, manual, legacy, conflict, pending };
constexpr int16_t noRtcOffset = 32767;

struct Settings {
    char ntpServer[254] = "time.nist.gov";
    bool ntpEnabled = true;
    bool hour24 = true;
    RtcBasis rtcBasis = RtcBasis::unknown;
    RtcEvidence rtcEvidence = RtcEvidence::unknown;
    int16_t rtcOffset = noRtcOffset; // fixed offset of the free-running calendar
    bool rtcLegacy = false;
    TimeZone zone = {60, DstRule::eu};
    uint8_t transition = 3;  // 0..12, UI level.
    BrightnessConfig brightness;
    PreventionConfig prevention;
    uint32_t lastStartedDay = PreventionScheduler::noDay;
};

bool validateSettings(const Settings& settings);
// The original SV1.2 form stores values 0,10,...,120.
bool importLegacyDct(unsigned dct, uint8_t& transition);

// Storage adapter: two independently erasable regions. Flash must use
// distinct erase sectors. flush() makes preceding writes durable, including
// after erase(). All operations report I/O failure explicitly.
constexpr unsigned settingsSlotCount = 2;
constexpr size_t settingsSlotSize = 320;
constexpr uint16_t settingsVersion = 2;

class SettingsStorage {
public:
    virtual ~SettingsStorage() {}
    virtual bool read(unsigned slot, size_t offset, uint8_t* data, size_t size) = 0;
    virtual bool erase(unsigned slot) = 0;
    virtual bool write(unsigned slot, size_t offset, const uint8_t* data, size_t size) = 0;
    virtual bool flush(unsigned slot) = 0;
};

enum class SettingsLoadResult { loaded, empty, corrupt, unsupported, ioError };
// Leaves destination unchanged unless a validated record is loaded.
SettingsLoadResult loadSettings(SettingsStorage& storage, Settings& settings);
// Uses the other slot and commits it only after durable, verified data.
bool saveSettings(SettingsStorage& storage, const Settings& settings);

}
