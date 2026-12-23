#include "alert_settings.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace in12 {
namespace {
constexpr uint16_t soundLimit = 255;
constexpr unsigned fieldCount = 28;
const char* const names[] = {
    "revision",
    "mode1", "minute1", "days1", "sound1", "volume1",
    "mode2", "minute2", "days2", "sound2", "volume2",
    "mode3", "minute3", "days3", "sound3", "volume3",
    "interval", "signalSound", "signalVolume",
    "led0", "led1", "led2", "led3", "led4", "led5", "led6", "led7", "speakHour"
};
static_assert(sizeof names / sizeof names[0] == fieldCount, "alert field schema");

bool number(const char* text, uint32_t limit, uint32_t& result) {
    if (!text || !*text || (*text == '0' && text[1])) return false;
    uint32_t value = 0;
    for (; *text; ++text) {
        if (*text < '0' || *text > '9') return false;
        const uint32_t digit = unsigned(*text - '0');
        if (digit > limit || value > (limit - digit) / 10) return false;
        value = value * 10 + digit;
    }
    result = value;
    return true;
}

unsigned fieldIndex(const char* text) {
    for (unsigned i = 0; i < fieldCount; ++i)
        if (!strcmp(text, names[i])) return i;
    return fieldCount;
}

bool applyField(unsigned field, const char* text, AlertSettings& draft, uint32_t& revision) {
    if (!field) return number(text, UINT32_MAX, revision);
    if (field == 27) {
        if (strcmp(text,"0") && strcmp(text,"1")) return false;
        draft.alerts.signal.speakHour = text[0]=='1';
        return true;
    }
    if (field >= 19) return draft.leds.setHex(field - 19, text);
    uint32_t value;
    if (field <= 15) {
        AlarmConfig& alarm = draft.alerts.alarms[(field - 1) / 5];
        switch ((field - 1) % 5) {
            case 0:
                if (!number(text, 2, value)) return false;
                alarm.mode = static_cast<AlarmMode>(value);
                return true;
            case 1:
                if (!number(text, 1439, value)) return false;
                alarm.minuteOfDay = static_cast<uint16_t>(value);
                return true;
            case 2:
                if (!number(text, 127, value)) return false;
                alarm.weekdays = static_cast<uint8_t>(value);
                return true;
            case 3:
                if (!number(text, soundLimit, value)) return false;
                alarm.sound = static_cast<uint16_t>(value);
                return true;
            case 4:
                if (!number(text, 30, value)) return false;
                alarm.volume = static_cast<uint8_t>(value);
                return true;
        }
    }
    switch (field) {
        case 16:
            if (!number(text, 60, value)) return false;
            draft.alerts.signal.interval = static_cast<SignalInterval>(value);
            return true;
        case 17:
            if (!number(text, soundLimit, value)) return false;
            draft.alerts.signal.sound = static_cast<uint16_t>(value);
            return true;
        case 18:
            if (!number(text, 30, value)) return false;
            draft.alerts.signal.volume = static_cast<uint8_t>(value);
            return true;
    }
    return false;
}

bool append(char*& out, size_t& remaining, const char* format, ...) {
    va_list arguments;
    va_start(arguments, format);
    const int written = vsnprintf(out, remaining, format, arguments);
    va_end(arguments);
    if (written < 0 || static_cast<size_t>(written) >= remaining) return false;
    out += written;
    remaining -= static_cast<size_t>(written);
    return true;
}

// Same dual-slot protocol as settings.cpp, with a separate product-specific
// record type. Private helpers in settings.cpp are not exported. The distinct
// magic and commit marker prevent accidental interpretation as clock settings.
constexpr uint32_t magic = 0x32314c41; // AL12
constexpr uint32_t committed = 0x4b4f4c41; // ALOK
constexpr uint32_t clockMagic = 0x32314e49;
constexpr uint32_t clockMarker = 0x4b4f3231;
constexpr size_t headerSize = 12;
constexpr size_t payloadSize = 75;
constexpr size_t crcOffset = 312;
constexpr size_t markerOffset = 316;
static_assert(headerSize + payloadSize <= crcOffset && markerOffset + 4 == settingsSlotSize, "record layout");

uint32_t crc32(const uint8_t* data, size_t size) {
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (unsigned j = 0; j < 8; ++j)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
    }
    return ~crc;
}

void put16(uint8_t*& p, uint16_t value) {
    *p++ = static_cast<uint8_t>(value);
    *p++ = static_cast<uint8_t>(value >> 8);
}
void put32(uint8_t*& p, uint32_t value) {
    put16(p, static_cast<uint16_t>(value));
    put16(p, static_cast<uint16_t>(value >> 16));
}
void put64(uint8_t*& p, uint64_t value) {
    put32(p, static_cast<uint32_t>(value));
    put32(p, static_cast<uint32_t>(value >> 32));
}
uint16_t get16(const uint8_t*& p) {
    const uint16_t result = uint16_t(p[0]) | (uint16_t(p[1]) << 8);
    p += 2;
    return result;
}
uint32_t get32(const uint8_t*& p) {
    const uint32_t lo = get16(p);
    return lo | (uint32_t(get16(p)) << 16);
}
uint64_t get64(const uint8_t*& p) {
    const uint64_t lo = get32(p);
    return lo | (uint64_t(get32(p)) << 32);
}

void encode(const AlertSettings& s, uint32_t generation, uint8_t (&record)[settingsSlotSize]) {
    memset(record, 0, sizeof record);
    uint8_t* p = record;
    put32(p, magic);
    put16(p, alertSettingsVersion);
    put16(p, payloadSize);
    put32(p, generation);
    for (const auto& alarm : s.alerts.alarms) {
        *p++ = static_cast<uint8_t>(alarm.mode);
        put16(p, alarm.minuteOfDay);
        *p++ = alarm.weekdays;
        put16(p, alarm.sound);
        *p++ = alarm.volume;
    }
    *p++ = static_cast<uint8_t>(s.alerts.signal.interval);
    put16(p, s.alerts.signal.sound);
    *p++ = s.alerts.signal.volume;
    put16(p, s.alerts.alarmSounds);
    put16(p, s.alerts.signalSounds);
    for (unsigned i = 0; i < LedPalette::size; ++i) {
        const auto color = s.leds.color(i);
        *p++ = color.red;
        *p++ = color.green;
        *p++ = color.blue;
    }
    for (auto day : s.state.lastAlarmDay) put32(p, day);
    put64(p, s.state.lastSignalMinute);
    *p++ = s.state.onceConsumedMask;
    *p++ = s.alerts.signal.speakHour ? 1 : 0;
    p = record + crcOffset;
    put32(p, crc32(record, crcOffset));
    put32(p, committed);
}

bool decode(const uint8_t* p, AlertSettings& s, bool legacy) {
    const uint8_t* start = p;
    for (auto& alarm : s.alerts.alarms) {
        alarm.mode = static_cast<AlarmMode>(*p++);
        alarm.minuteOfDay = get16(p);
        alarm.weekdays = *p++;
        alarm.sound = get16(p);
        alarm.volume = *p++;
    }
    s.alerts.signal.interval = static_cast<SignalInterval>(*p++);
    s.alerts.signal.sound = get16(p);
    s.alerts.signal.volume = *p++;
    s.alerts.alarmSounds = get16(p);
    s.alerts.signalSounds = get16(p);
    for (unsigned i = 0; i < LedPalette::size; ++i) {
        const unsigned red = *p++, green = *p++, blue = *p++;
        if (!s.leds.set(i, red, green, blue)) return false;
    }
    for (auto& day : s.state.lastAlarmDay) day = get32(p);
    s.state.lastSignalMinute = get64(p);
    s.state.onceConsumedMask = *p++;
    if (*p > 1 || (legacy && *p)) return false;
    s.alerts.signal.speakHour = *p++ == 1;
    if (p != start + payloadSize) return false;
    for (; p < start + crcOffset - headerSize; ++p) if (*p) return false;
    return validateAlertSettings(s);
}

struct Slot {
    SettingsLoadResult result = SettingsLoadResult::ioError;
    uint32_t generation = 0;
    bool incomplete = false;
    bool foreign = false;
    AlertSettings settings;
};
void readSlot(SettingsStorage& storage, unsigned index, Slot& slot) {
    uint8_t record[settingsSlotSize];
    if (!storage.read(index, 0, record, sizeof record)) return;
    slot.result = SettingsLoadResult::empty;
    for (auto byte : record) if (byte != 0xff) { slot.result = SettingsLoadResult::corrupt; break; }
    if (slot.result == SettingsLoadResult::empty) return;
    const uint8_t* p = record;
    const uint32_t actualMagic = get32(p);
    const uint8_t* marker = record + markerOffset;
    const uint32_t actualMarker = get32(marker);
    slot.foreign = actualMagic == clockMagic || actualMarker == clockMarker;
    if (slot.foreign) return;
    slot.incomplete = actualMarker != committed;
    if (slot.incomplete || actualMagic != magic) return;
    const uint16_t version = get16(p);
    const uint16_t size = get16(p);
    slot.generation = get32(p);
    const uint8_t* tail = record + crcOffset;
    if (get32(tail) != crc32(record, crcOffset)) return;
    if (version != 1 && version != alertSettingsVersion) {
        slot.result = SettingsLoadResult::unsupported;
        return;
    }
    if (size == (version==1 ? 74 : payloadSize) && decode(p, slot.settings, version==1)) slot.result = SettingsLoadResult::loaded;
}

bool complete(const Slot& slot) {
    return slot.result == SettingsLoadResult::loaded || slot.result == SettingsLoadResult::unsupported;
}
struct Selection { SettingsLoadResult result; unsigned index; };
Selection choose(const Slot (&slots)[2]) {
    if (complete(slots[0]) && complete(slots[1])) {
        const uint32_t distance = slots[1].generation - slots[0].generation;
        if (!distance || distance == 0x80000000u) return {SettingsLoadResult::corrupt, 0};
        const unsigned index = distance < 0x80000000u ? 1 : 0;
        return {slots[index].result, index};
    }
    if (complete(slots[0])) return {slots[0].result, 0};
    if (complete(slots[1])) return {slots[1].result, 1};
    if (slots[0].result == SettingsLoadResult::ioError || slots[1].result == SettingsLoadResult::ioError)
        return {SettingsLoadResult::ioError, 0};
    if (slots[0].result == SettingsLoadResult::empty && slots[1].result == SettingsLoadResult::empty)
        return {SettingsLoadResult::empty, 0};
    if (slots[0].incomplete && slots[1].result == SettingsLoadResult::empty) return {SettingsLoadResult::empty, 0};
    if (slots[1].incomplete && slots[0].result == SettingsLoadResult::empty) return {SettingsLoadResult::empty, 1};
    return {SettingsLoadResult::corrupt, 0};
}
}

AlertSettings::AlertSettings() {
    alerts.alarmSounds = alerts.signalSounds = soundLimit;
    for (auto& alarm : alerts.alarms) {
        alarm.minuteOfDay = 420;
        alarm.volume = 10;
    }
}

bool validateAlertSettings(const AlertSettings& s) {
    if (s.alerts.alarmSounds != soundLimit || s.alerts.signalSounds != soundLimit) return false;
    for (unsigned i = 0; i < 3; ++i) {
        const auto& alarm = s.alerts.alarms[i];
        if (alarm.mode == AlarmMode::always && !alarm.weekdays) return false;
        if ((s.state.onceConsumedMask & (1u << i)) &&
            (alarm.mode != AlarmMode::once || s.state.lastAlarmDay[i] == UINT32_MAX)) return false;
    }
    AlertScheduler scheduler;
    return scheduler.configure(s.alerts) && scheduler.restoreState(s.state);
}

SettingsFormResult decodeAlertSettingsForm(const AdminForm& form, uint32_t expectedRevision,
                                           const AlertSettings& current, AlertSettings& out) {
    if (form.count() != fieldCount) return SettingsFormResult::malformed;
    if (!validateAlertSettings(current)) return SettingsFormResult::invalidValue;
    AlertSettings draft = current;
    uint32_t seen = 0, revision = 0;
    for (unsigned i = 0; i < fieldCount; ++i) {
        char name[24] = {}, value[16] = {};
        if (!form.read(i, name, sizeof name, value, sizeof value) ||
            !memchr(name, 0, sizeof name) || !memchr(value, 0, sizeof value)) return SettingsFormResult::malformed;
        const unsigned field = fieldIndex(name);
        if (field == fieldCount) return SettingsFormResult::unknownField;
        const uint32_t bit = uint32_t(1) << field;
        if (seen & bit) return SettingsFormResult::duplicateField;
        seen |= bit;
        if (!applyField(field, value, draft, revision)) return SettingsFormResult::invalidValue;
    }
    if (revision != expectedRevision) return SettingsFormResult::staleRevision;
    // Reuse scheduler configuration transitions to preserve/reset per-alarm state.
    AlertScheduler scheduler;
    if (!scheduler.configure(current.alerts) || !scheduler.restoreState(current.state) ||
        !scheduler.configure(draft.alerts)) return SettingsFormResult::invalidValue;
    draft.state = scheduler.state();
    if (!validateAlertSettings(draft)) return SettingsFormResult::invalidValue;
    out = draft;
    return SettingsFormResult::ok;
}

bool alertSettingsJson(const AlertSettings& s, uint32_t revision, AdminStorage storage,
                       char* out, size_t capacity, bool audioEnabled, bool ledEnabled) {
    if (!out || !capacity) return false;
    out[0] = 0;
    if (!validateAlertSettings(s)) return false;
    const char* storageText = nullptr;
    switch (storage) {
        case AdminStorage::ram: storageText = "ram"; break;
        case AdminStorage::flash: storageText = "flash"; break;
        case AdminStorage::blocked: storageText = "blocked"; break;
        default: return false;
    }
    char* cursor = out;
    size_t remaining = capacity;
    bool ok = append(cursor, remaining, "{\"revision\":%lu,\"storage\":\"%s\"", static_cast<unsigned long>(revision), storageText);
    for (unsigned i = 0; i < 3 && ok; ++i) {
        const auto& alarm = s.alerts.alarms[i];
        const unsigned n = i + 1;
        ok = append(cursor, remaining, ",\"mode%u\":%u,\"minute%u\":%u,\"days%u\":%u,\"sound%u\":%u,\"volume%u\":%u",
                    n, unsigned(alarm.mode), n, unsigned(alarm.minuteOfDay), n, unsigned(alarm.weekdays),
                    n, unsigned(alarm.sound), n, unsigned(alarm.volume));
    }
    ok = ok && append(cursor, remaining, ",\"interval\":%u,\"signalSound\":%u,\"signalVolume\":%u",
                      unsigned(s.alerts.signal.interval), unsigned(s.alerts.signal.sound), unsigned(s.alerts.signal.volume));
    for (unsigned i = 0; i < LedPalette::size && ok; ++i) {
        const auto color = s.leds.color(i);
        ok = append(cursor, remaining, ",\"led%u\":\"#%02x%02x%02x\"", i, unsigned(color.red), unsigned(color.green), unsigned(color.blue));
    }
    ok = ok && append(cursor, remaining, R"(,"speakHour":%s)", s.alerts.signal.speakHour?"true":"false");
    ok = ok && append(cursor, remaining, R"(,"audioEnabled":%s,"ledEnabled":%s)",
                       audioEnabled?"true":"false", ledEnabled?"true":"false");
    ok = ok && append(cursor, remaining, ",\"consumed\":%u}", unsigned(s.state.onceConsumedMask));
    if (!ok) out[0] = 0;
    return ok;
}

SettingsLoadResult loadAlertSettings(SettingsStorage& storage, AlertSettings& settings) {
    Slot slots[2];
    readSlot(storage, 0, slots[0]);
    readSlot(storage, 1, slots[1]);
    const Selection selection = choose(slots);
    if (selection.result == SettingsLoadResult::loaded) settings = slots[selection.index].settings;
    return selection.result;
}

bool saveAlertSettings(SettingsStorage& storage, const AlertSettings& settings) {
    if (!validateAlertSettings(settings)) return false;
    Slot slots[2];
    readSlot(storage, 0, slots[0]);
    readSlot(storage, 1, slots[1]);
    for (const Slot& slot : slots)
        if (slot.foreign || slot.result == SettingsLoadResult::ioError || slot.result == SettingsLoadResult::unsupported) return false;
    const Selection selection = choose(slots);
    if (selection.result != SettingsLoadResult::loaded && selection.result != SettingsLoadResult::empty) return false;
    const bool exists = selection.result == SettingsLoadResult::loaded;
    const unsigned target = exists ? 1 - selection.index : selection.index;
    const uint32_t generation = exists ? slots[selection.index].generation + 1 : 0;
    static uint8_t record[settingsSlotSize], verify[settingsSlotSize];
    encode(settings, generation, record);
    if (exists) {
        encode(slots[selection.index].settings, generation, verify);
        if (!memcmp(record, verify, settingsSlotSize)) return true;
    }
    if (!storage.erase(target) || !storage.flush(target) ||
        !storage.write(target, 0, record, markerOffset) || !storage.flush(target) ||
        !storage.read(target, 0, verify, settingsSlotSize) || memcmp(record, verify, markerOffset)) return false;
    for (size_t i = markerOffset; i < settingsSlotSize; ++i) if (verify[i] != 0xff) return false;
    if (!storage.write(target, markerOffset, record + markerOffset, 4) || !storage.flush(target) ||
        !storage.read(target, 0, verify, settingsSlotSize)) return false;
    return memcmp(record, verify, settingsSlotSize) == 0;
}
}
