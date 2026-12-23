#include "settings.h"
#include "ntp_server.h"
#include <string.h>

namespace in12 {
namespace {
constexpr uint32_t magic = 0x32314e49; // "IN12" in little endian
constexpr uint32_t committed = 0x4b4f3231; // "12OK"
constexpr size_t headerSize = 12;
constexpr size_t payloadSize = 300;
constexpr size_t crcOffset = 312;
constexpr size_t markerOffset = 316;
static_assert(headerSize + payloadSize + 8 == settingsSlotSize, "record layout");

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
uint16_t get16(const uint8_t*& p) {
    const uint16_t value = uint16_t(p[0]) | (uint16_t(p[1]) << 8);
    p += 2;
    return value;
}
uint32_t get32(const uint8_t*& p) {
    const uint32_t lo = get16(p);
    return lo | (uint32_t(get16(p)) << 16);
}
bool getBool(const uint8_t*& p, bool& value) {
    const uint8_t raw = *p++;
    if (raw > 1) return false;
    value = raw != 0;
    return true;
}

void encode(const Settings& s, uint32_t generation, uint8_t (&record)[settingsSlotSize]) {
    uint8_t* p = record;
    put32(p, magic);
    put16(p, settingsVersion);
    put16(p, payloadSize);
    put32(p, generation);
    memset(p, 0, sizeof(s.ntpServer));
    memcpy(p, s.ntpServer, strlen(s.ntpServer));
    p += sizeof(s.ntpServer);
    // Schema 2 retains every subsequent offset, including CRC and commit.
    *p++ = unsigned(s.ntpEnabled) | (unsigned(s.hour24)<<1) |
        (unsigned(s.rtcBasis)<<2) | (unsigned(s.rtcEvidence)<<4) | (unsigned(s.rtcLegacy)<<7);
    put16(p, static_cast<uint16_t>(s.rtcOffset));
    put16(p, static_cast<uint16_t>(s.zone.offsetMinutes));
    *p++ = static_cast<uint8_t>(s.zone.dst);
    *p++ = s.transition;
    for (auto v : s.brightness.thresholds) put16(p, v);
    *p++ = s.brightness.manual;
    *p++ = s.brightness.autoMode;
    put16(p, s.brightness.hysteresis);
    *p++ = s.prevention.enabled;
    put16(p, s.prevention.minuteOfDay);
    put16(p, s.prevention.everyDays);
    *p++ = s.prevention.program.position;
    *p++ = s.prevention.program.digit;
    put32(p, s.prevention.program.cycleMs);
    put32(p, s.prevention.program.durationSeconds);
    put32(p, s.lastStartedDay);
    put32(p, crc32(record, crcOffset));
    put32(p, committed);
}

bool decode(const uint8_t* p, uint16_t version, Settings& s) {
    memcpy(s.ntpServer, p, sizeof(s.ntpServer));
    p += sizeof(s.ntpServer);
    if (version==1) {
        if (!getBool(p, s.ntpEnabled) || !getBool(p, s.hour24)) return false;
        s.rtcBasis = static_cast<RtcBasis>(*p++);
        s.rtcLegacy = false;
        s.rtcEvidence = s.rtcBasis==RtcBasis::unknown ? RtcEvidence::unknown : RtcEvidence::manual;
        s.rtcOffset = s.rtcBasis==RtcBasis::utc ? 0 : noRtcOffset;
    } else {
        const uint8_t flags=*p++;
        s.ntpEnabled = flags & 1;
        s.hour24 = flags & 2;
        s.rtcBasis = static_cast<RtcBasis>((flags>>2)&3);
        s.rtcEvidence = static_cast<RtcEvidence>((flags>>4)&7);
        s.rtcLegacy = flags & 128;
        const unsigned raw = get16(p);
        s.rtcOffset = static_cast<int16_t>(raw < 32768 ? int(raw) : int(raw)-65536);
    }
    const unsigned offset = get16(p);
    s.zone.offsetMinutes = static_cast<int16_t>(offset < 32768 ? int(offset) : int(offset) - 65536);
    const unsigned dst = *p++;
    if (dst > 2) return false;
    s.zone.dst = static_cast<DstRule>(dst);
    s.transition = *p++;
    for (auto& v : s.brightness.thresholds) v = get16(p);
    s.brightness.manual = *p++;
    if (!getBool(p, s.brightness.autoMode)) return false;
    s.brightness.hysteresis = get16(p);
    if (!getBool(p, s.prevention.enabled)) return false;
    s.prevention.minuteOfDay = get16(p);
    s.prevention.everyDays = get16(p);
    s.prevention.program.position = *p++;
    s.prevention.program.digit = *p++;
    s.prevention.program.cycleMs = get32(p);
    s.prevention.program.durationSeconds = get32(p);
    s.lastStartedDay = get32(p);
    return validateSettings(s);
}

struct Slot {
    SettingsLoadResult result;
    uint32_t generation;
    bool incomplete;
    Settings settings;
};

void readSlot(SettingsStorage& storage, unsigned index, Slot& slot) {
    uint8_t record[settingsSlotSize];
    slot.result = SettingsLoadResult::ioError;
    slot.incomplete = false;
    if (!storage.read(index, 0, record, sizeof record)) return;
    slot.result = SettingsLoadResult::empty;
    for (auto byte : record) {
        if (byte != 0xff) {
            slot.result = SettingsLoadResult::corrupt;
            break;
        }
    }
    if (slot.result == SettingsLoadResult::empty) return;
    const uint8_t* marker = record + markerOffset;
    slot.incomplete = get32(marker) != committed;
    if (slot.incomplete) return;
    const uint8_t* p = record;
    if (get32(p) != magic) return;
    const uint16_t version = get16(p);
    const uint16_t size = get16(p);
    slot.generation = get32(p);
    const uint8_t* tail = record + crcOffset;
    if (get32(tail) != crc32(record, crcOffset) || get32(tail) != committed) return;
    if (version != 1 && version != settingsVersion) {
        slot.result = SettingsLoadResult::unsupported;
        return;
    }
    if (size != payloadSize || !decode(p, version, slot.settings)) return;
    slot.result = SettingsLoadResult::loaded;
}

// A slot of a newer schema is committed data even if it cannot be decoded.
bool complete(const Slot& slot) {
    return slot.result == SettingsLoadResult::loaded ||
           slot.result == SettingsLoadResult::unsupported;
}

struct Selection {
    SettingsLoadResult result;
    unsigned index;
};

Selection choose(const Slot (&slots)[2]) {
    if (complete(slots[0]) && complete(slots[1])) {
        uint32_t distance = slots[1].generation - slots[0].generation;
        // Ambiguous sequence numbers are abnormal and require explicit recovery.
        if (!distance || distance == 0x80000000u)
            return {SettingsLoadResult::corrupt, 0};
        unsigned index = distance < 0x80000000u ? 1 : 0;
        return {slots[index].result, index};
    }
    // A readable valid copy can be used after losing access to its partner.
    if (complete(slots[0])) return {slots[0].result, 0};
    if (complete(slots[1])) return {slots[1].result, 1};
    if (slots[0].result == SettingsLoadResult::ioError ||
        slots[1].result == SettingsLoadResult::ioError)
        return {SettingsLoadResult::ioError, 0};
    if (slots[0].result == SettingsLoadResult::empty &&
        slots[1].result == SettingsLoadResult::empty)
        return {SettingsLoadResult::empty, 0};
    // Interrupted first write: an uncommitted copy and an erased partner.
    if (slots[0].incomplete && slots[1].result == SettingsLoadResult::empty)
        return {SettingsLoadResult::empty, 0};
    if (slots[1].incomplete && slots[0].result == SettingsLoadResult::empty)
        return {SettingsLoadResult::empty, 1};
    return {SettingsLoadResult::corrupt, 0};
}
}

bool validateSettings(const Settings& s) {
    if (!memchr(s.ntpServer, 0, sizeof(s.ntpServer)) ||
        classifyNtpServer(s.ntpServer) == ServerKind::invalid ||
        s.transition > 12) return false;
    if (s.rtcBasis != RtcBasis::unknown && s.rtcBasis != RtcBasis::utc &&
        s.rtcBasis != RtcBasis::local) return false;
    if (s.rtcEvidence>RtcEvidence::pending ||
        (s.rtcOffset!=noRtcOffset && (s.rtcOffset < -840 || s.rtcOffset > 900))) return false;
    if (s.rtcBasis==RtcBasis::unknown) {
        if (s.rtcOffset!=noRtcOffset || s.rtcLegacy ||
            (s.rtcEvidence!=RtcEvidence::unknown && s.rtcEvidence!=RtcEvidence::conflict &&
             s.rtcEvidence!=RtcEvidence::pending)) return false;
    } else if (s.rtcEvidence==RtcEvidence::pending || s.rtcEvidence==RtcEvidence::conflict ||
               (s.rtcBasis==RtcBasis::utc && s.rtcOffset!=0 && s.rtcOffset!=noRtcOffset) ||
               (s.rtcEvidence==RtcEvidence::legacy && (!s.rtcLegacy || s.rtcBasis!=RtcBasis::local))) return false;
    if (s.zone.offsetMinutes < -840 || s.zone.offsetMinutes > 840 ||
        (s.zone.dst != DstRule::off && s.zone.dst != DstRule::us &&
         s.zone.dst != DstRule::eu)) return false;
    BrightnessControl brightness;
    PreventionScheduler prevention;
    if (!brightness.configure(s.brightness) || !prevention.configure(s.prevention)) return false;
    CivilTime day;
    return s.lastStartedDay == PreventionScheduler::noDay ||
           fromEpoch(static_cast<EpochSeconds>(s.lastStartedDay) * 86400, day);
}

bool importLegacyDct(unsigned dct, uint8_t& transition) {
    if (dct > 120 || dct % 10) return false;
    transition = static_cast<uint8_t>(dct / 10);
    return true;
}

SettingsLoadResult loadSettings(SettingsStorage& storage, Settings& settings) {
    Slot slots[2];
    readSlot(storage, 0, slots[0]);
    readSlot(storage, 1, slots[1]);
    const Selection selection = choose(slots);
    if (selection.result == SettingsLoadResult::loaded)
        settings = slots[selection.index].settings;
    return selection.result;
}

bool saveSettings(SettingsStorage& storage, const Settings& settings) {
    if (!validateSettings(settings)) return false;
    Slot slots[2];
    readSlot(storage, 0, slots[0]);
    readSlot(storage, 1, slots[1]);
    // Do not write to a medium with a read failure or overwrite future schema
    // data until migration is deliberately implemented.
    for (const Slot& slot : slots)
        if (slot.result == SettingsLoadResult::ioError ||
            slot.result == SettingsLoadResult::unsupported) return false;
    const Selection selection = choose(slots);
    // If both copies are corrupt, the caller must explicitly reset storage.
    if (selection.result != SettingsLoadResult::loaded &&
        selection.result != SettingsLoadResult::empty) return false;
    const bool exists = selection.result == SettingsLoadResult::loaded;
    const unsigned target = exists ? 1 - selection.index : selection.index;
    const uint32_t generation = exists ? slots[selection.index].generation + 1 : 0;
    // Only the foreground executor saves. Keep buffers out of the small ESP stack.
    static uint8_t record[settingsSlotSize], verify[settingsSlotSize];
    encode(settings, generation, record);
    if (exists) {
        encode(slots[selection.index].settings, generation, verify);
        if (!memcmp(record, verify, settingsSlotSize)) return true;
    }
    if (!storage.erase(target) || !storage.flush(target) ||
        !storage.write(target, 0, record, markerOffset) || !storage.flush(target) ||
        !storage.read(target, 0, verify, settingsSlotSize) ||
        memcmp(record, verify, markerOffset)) return false;
    for (size_t i = markerOffset; i < settingsSlotSize; ++i)
        if (verify[i] != 0xff) return false;
    if (!storage.write(target, markerOffset, record + markerOffset, 4) ||
        !storage.flush(target) ||
        !storage.read(target, 0, verify, settingsSlotSize)) return false;
    return memcmp(record, verify, settingsSlotSize) == 0;
}

}
