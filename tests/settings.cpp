#include "settings.h"
#include <assert.h>
#include <limits.h>
#include <string.h>

using namespace in12;

struct MemoryStorage : SettingsStorage {
    uint8_t bytes[settingsSlotCount][settingsSlotSize];
    size_t budget = SIZE_MAX;
    unsigned ioErrorSlot = UINT_MAX;
    unsigned flushCalls = 0;
    unsigned failAtFlush = UINT_MAX;

    MemoryStorage() { memset(bytes, 0xff, sizeof bytes); }
    bool read(unsigned slot, size_t offset, uint8_t* data, size_t size) override {
        assert(slot < settingsSlotCount && offset + size <= settingsSlotSize);
        if (slot == ioErrorSlot) return false;
        memcpy(data, bytes[slot] + offset, size);
        return true;
    }
    bool erase(unsigned slot) override {
        assert(slot < settingsSlotCount);
        for (auto& b : bytes[slot]) {
            if (!budget) return false;
            --budget;
            b = 0xff;
        }
        return true;
    }
    bool write(unsigned slot, size_t offset, const uint8_t* data, size_t size) override {
        assert(slot < settingsSlotCount && offset + size <= settingsSlotSize);
        for (size_t i = 0; i < size; ++i) {
            if (!budget) return false;
            --budget;
            uint8_t& b = bytes[slot][offset + i];
            assert((b & data[i]) == data[i]); // Flash can only clear bits.
            b &= data[i];
        }
        return true;
    }
    bool flush(unsigned) override {
        return ++flushCalls != failAtFlush;
    }
};

static void set32(uint8_t* dest, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) {
        dest[i] = static_cast<uint8_t>(value);
        value >>= 8;
    }
}
static void fixCrc(uint8_t* record) {
    uint32_t crc = 0xffffffffu;
    for (unsigned i = 0; i < 312; ++i) {
        crc ^= record[i];
        for (unsigned j = 0; j < 8; ++j)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
    }
    set32(record + 312, ~crc);
}

static Settings configured() {
    Settings s;
    strcpy(s.ntpServer, "192.0.2.1");
    s.ntpEnabled = false;
    s.hour24 = false;
    s.rtcBasis = RtcBasis::local;
    s.rtcOffset = -300;
    s.rtcLegacy = true;
    s.rtcEvidence = RtcEvidence::legacy;
    s.zone = {-300, DstRule::us};
    s.transition = 12;
    s.brightness.manual = 8;
    s.brightness.autoMode = true;
    s.brightness.hysteresis = 11;
    for (unsigned i = 0; i < 8; ++i) s.brightness.thresholds[i] = 100 + 50 * i;
    s.prevention.enabled = true;
    s.prevention.everyDays = 3;
    s.prevention.minuteOfDay = 1095;
    s.prevention.program = {2, 8, 60000, 3600};
    s.lastStartedDay = 20700;
    return s;
}

static void equal(const Settings& a, const Settings& b) {
    assert(!strcmp(a.ntpServer, b.ntpServer));
    assert(a.ntpEnabled == b.ntpEnabled && a.hour24 == b.hour24);
    assert(a.rtcEvidence==b.rtcEvidence && a.rtcOffset==b.rtcOffset && a.rtcLegacy==b.rtcLegacy);
    assert(a.rtcBasis == b.rtcBasis && a.zone.offsetMinutes == b.zone.offsetMinutes &&
           a.zone.dst == b.zone.dst && a.transition == b.transition);
    assert(a.brightness.manual == b.brightness.manual &&
           a.brightness.autoMode == b.brightness.autoMode &&
           a.brightness.hysteresis == b.brightness.hysteresis);
    for (unsigned i = 0; i < 8; ++i)
        assert(a.brightness.thresholds[i] == b.brightness.thresholds[i]);
    assert(a.prevention.enabled == b.prevention.enabled &&
           a.prevention.everyDays == b.prevention.everyDays &&
           a.prevention.minuteOfDay == b.prevention.minuteOfDay);
    assert(a.prevention.program.position == b.prevention.program.position &&
           a.prevention.program.digit == b.prevention.program.digit &&
           a.prevention.program.cycleMs == b.prevention.program.cycleMs &&
           a.prevention.program.durationSeconds == b.prevention.program.durationSeconds);
    assert(a.lastStartedDay == b.lastStartedDay);
}

int main() {
    Settings initial, changed = configured(), loaded;
    assert(initial.rtcBasis == RtcBasis::unknown && !initial.prevention.enabled);
    assert(validateSettings(initial) && validateSettings(changed));
    uint8_t transition = 7;
    for (unsigned raw = 0; raw <= 120; raw += 10) {
        assert(importLegacyDct(raw, transition));
        assert(transition == raw / 10);
    }
    assert(!importLegacyDct(5, transition) && transition == 12);
    assert(!importLegacyDct(130, transition) && transition == 12);

    Settings invalid = initial;
    memset(invalid.ntpServer, 'a', sizeof invalid.ntpServer);
    assert(!validateSettings(invalid));
    invalid = initial; strcpy(invalid.ntpServer, "https://time.nist.gov");
    assert(!validateSettings(invalid));
    invalid = initial; invalid.zone.offsetMinutes = 841;
    assert(!validateSettings(invalid));
    invalid = initial; invalid.zone.dst = static_cast<DstRule>(9);
    assert(!validateSettings(invalid));
    invalid = initial; invalid.rtcBasis = static_cast<RtcBasis>(9);
    assert(!validateSettings(invalid));
    invalid = initial; invalid.transition = 13;
    assert(!validateSettings(invalid));
    invalid = initial; invalid.brightness.manual = 11;
    assert(!validateSettings(invalid));
    invalid = initial; invalid.brightness.thresholds[2] = invalid.brightness.thresholds[1];
    assert(!validateSettings(invalid));
    invalid = initial; invalid.prevention.minuteOfDay = 1440;
    assert(!validateSettings(invalid));
    invalid = initial; invalid.prevention.everyDays = 0;
    assert(!validateSettings(invalid));
    invalid = initial; invalid.prevention.program.durationSeconds = 600;
    assert(!validateSettings(invalid));
    invalid = initial; invalid.lastStartedDay = UINT32_MAX - 1;
    assert(!validateSettings(invalid));

    MemoryStorage storage;
    loaded = changed;
    assert(loadSettings(storage, loaded) == SettingsLoadResult::empty);
    equal(loaded, changed);
    assert(!saveSettings(storage, invalid));
    assert(saveSettings(storage, initial));
    assert(loadSettings(storage, loaded) == SettingsLoadResult::loaded);
    equal(loaded, initial);
    assert(saveSettings(storage, changed));
    assert(loadSettings(storage, loaded) == SettingsLoadResult::loaded);
    equal(loaded, changed);

    unsigned flushes=storage.flushCalls;
    assert(saveSettings(storage,changed) && storage.flushCalls==flushes);
    MemoryStorage old=storage;
    old.bytes[1][4]=1;
    old.bytes[1][266]=0;
    old.bytes[1][267]=0;
    old.bytes[1][268]=1;
    fixCrc(old.bytes[1]);
    assert(loadSettings(old,loaded)==SettingsLoadResult::loaded);
    assert(loaded.rtcBasis==RtcBasis::utc && loaded.rtcOffset==0 && !loaded.rtcLegacy);
    assert(!loaded.ntpEnabled && !loaded.hour24 && loaded.transition==changed.transition);
    assert(saveSettings(old,changed));
    assert(loadSettings(old,loaded)==SettingsLoadResult::loaded);
    equal(loaded,changed);
    // Every interruption point in the erase+write sequence must preserve
    // the last completed settings, except when the new commit has succeeded.
    for (size_t cut = 0; cut < 2 * settingsSlotSize; ++cut) {
        MemoryStorage interrupted = storage;
        interrupted.budget = cut;
        assert(!saveSettings(interrupted, initial));
        assert(loadSettings(interrupted, loaded) == SettingsLoadResult::loaded);
        equal(loaded, changed);
        interrupted.budget = SIZE_MAX;
        assert(saveSettings(interrupted, initial));
        assert(loadSettings(interrupted, loaded) == SettingsLoadResult::loaded);
        equal(loaded, initial);
    }
    // With no earlier settings, a torn first write can be retried.
    for (size_t cut = 0; cut < 2 * settingsSlotSize; ++cut) {
        MemoryStorage interrupted;
        interrupted.budget = cut;
        assert(!saveSettings(interrupted, initial));
        assert(loadSettings(interrupted, loaded) == SettingsLoadResult::empty);
        interrupted.budget = SIZE_MAX;
        assert(saveSettings(interrupted, initial));
        assert(loadSettings(interrupted, loaded) == SettingsLoadResult::loaded);
        equal(loaded, initial);
    }
    for (unsigned phase = 1; phase <= 3; ++phase) {
        MemoryStorage interrupted = storage;
        interrupted.failAtFlush = interrupted.flushCalls + phase;
        assert(!saveSettings(interrupted, initial));
        assert(loadSettings(interrupted, loaded) == SettingsLoadResult::loaded);
        // I/O can report failure even after the commit is already durable.
        equal(loaded, phase == 3 ? initial : changed);
    }

    MemoryStorage corrupt = storage;
    for (size_t byte = 0; byte < settingsSlotSize; ++byte) {
        corrupt = storage;
        corrupt.bytes[1][byte] ^= 1;
        assert(loadSettings(corrupt, loaded) == SettingsLoadResult::loaded);
        equal(loaded, initial);
    }
    // A newer schema with valid CRC and commit must survive this firmware.
    MemoryStorage future = storage;
    future.bytes[1][4] = 3;
    fixCrc(future.bytes[1]);
    assert(loadSettings(future, loaded) == SettingsLoadResult::unsupported);
    equal(loaded, initial);
    assert(!saveSettings(future, initial));
    // Invalid payload with valid CRC is also rejected.
    MemoryStorage payload = storage;
    payload.bytes[1][12 + 254] = 12; // reserved basis
    fixCrc(payload.bytes[1]);
    assert(loadSettings(payload, loaded) == SettingsLoadResult::loaded);
    equal(loaded, initial);
    // Generation zero is newer after UINT32_MAX.
    MemoryStorage wrapped = storage;
    set32(wrapped.bytes[0] + 8, UINT32_MAX);
    set32(wrapped.bytes[1] + 8, 0);
    fixCrc(wrapped.bytes[0]);
    fixCrc(wrapped.bytes[1]);
    assert(loadSettings(wrapped, loaded) == SettingsLoadResult::loaded);
    equal(loaded, changed);
    assert(saveSettings(wrapped, initial));
    assert(loadSettings(wrapped, loaded) == SettingsLoadResult::loaded);
    equal(loaded, initial);

    storage.ioErrorSlot = 1;
    assert(loadSettings(storage, loaded) == SettingsLoadResult::loaded);
    equal(loaded, initial);
    assert(!saveSettings(storage, changed));
    storage.ioErrorSlot = UINT_MAX;
    storage.bytes[0][7] ^= 1;
    storage.bytes[1][6] ^= 1;
    assert(loadSettings(storage, loaded) == SettingsLoadResult::corrupt);
    assert(!saveSettings(storage, initial));
}
