#include "admin.h"
#include <stdio.h>
#include <string.h>

namespace in12 {
namespace {
bool exact(const char* value, const char* expected) {
    return value && strcmp(value, expected) == 0;
}

bool validHost(const char* host) {
    if (!host || !*host) return false;
    unsigned length = 0;
    for (; *host; ++host) {
        const char ch = *host;
        if (++length > 260) return false;
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
              (ch >= '0' && ch <= '9') || ch == '.' || ch == '-' || ch == ':'))
            return false;
    }
    return true;
}

bool hexToken(const char* token) {
    if (!token) return false;
    for (unsigned i = 0; i < 32; ++i) {
        const char ch = token[i];
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') ||
              (ch >= 'A' && ch <= 'F'))) return false;
    }
    return token[32] == '\0';
}

bool sameToken(const char* input, const char* stored) {
    if (!hexToken(input)) return false;
    unsigned difference = 0;
    for (unsigned i = 0; i < 32; ++i)
        difference |= static_cast<unsigned>(input[i] ^ stored[i]);
    return difference == 0;
}

bool matchesCode(const char* input, uint16_t code) {
    if (!input) return false;
    unsigned value = 0;
    for (unsigned i = 0; i < 4; ++i) {
        if (input[i] < '0' || input[i] > '9') return false;
        value = value * 10 + unsigned(input[i] - '0');
    }
    return input[4] == 0 && value == code;
}

enum Field {
    revisionField, ntpServerField, ntpEnabledField, hour24Field, offsetField, dstField,
    transitionField, brightnessField, autoField, thresholdsField, hysteresisField,
    preventionField, minuteField, daysField, positionField, digitField, cycleField,
    durationField, fieldCount
};

const char* const names[] = {
    "revision", "ntpServer", "ntpEnabled", "hour24", "offsetMinutes", "dst",
    "transition", "brightness", "autoBrightness", "thresholds", "hysteresis",
    "prevention", "minuteOfDay", "everyDays", "position", "digit", "cycleMs",
    "durationSeconds"
};
static_assert(sizeof names / sizeof names[0] == fieldCount, "field schema");

unsigned fieldIndex(const char* name) {
    for (unsigned i = 0; i < fieldCount; ++i)
        if (exact(name, names[i])) return i;
    return fieldCount;
}

bool digits(const char*& p, uint32_t limit, uint32_t& result) {
    const char* start = p;
    uint32_t value = 0;
    while (*p >= '0' && *p <= '9') {
        const uint32_t next = static_cast<uint32_t>(*p - '0');
        if (next > limit || value > (limit - next) / 10) return false;
        value = value * 10 + next;
        ++p;
    }
    if (p == start || (p - start > 1 && *start == '0')) return false;
    result = value;
    return true;
}

bool number(const char* value, uint32_t limit, uint32_t& result) {
    return digits(value, limit, result) && *value == '\0';
}

template<class T>
bool assignNumber(const char* text, uint32_t limit, T& result) {
    uint32_t value;
    if (!number(text, limit, value)) return false;
    result = static_cast<T>(value);
    return true;
}

bool boolean(const char* text, bool& result) {
    if (exact(text, "1")) result = true;
    else if (exact(text, "0")) result = false;
    else return false;
    return true;
}

bool offset(const char* text, int16_t& result) {
    const bool negative = *text == '-';
    if (negative) ++text;
    uint32_t value;
    if (!number(text, 840, value) || (negative && value == 0)) return false;
    result = static_cast<int16_t>(negative ? -int32_t(value) : int32_t(value));
    return true;
}

bool thresholds(const char* text, uint16_t (&result)[8]) {
    for (unsigned i = 0; i < 8; ++i) {
        uint32_t value;
        if (!digits(text, 1023, value)) return false;
        result[i] = static_cast<uint16_t>(value);
        if (i < 7 && *text++ != ',') return false;
    }
    return *text == '\0';
}

bool applyField(unsigned field, const char* value, Settings& draft, uint32_t& revision) {
    switch (field) {
        case revisionField: return number(value, UINT32_MAX, revision);
        case ntpServerField:
            if (strlen(value) >= sizeof draft.ntpServer) return false;
            memset(draft.ntpServer, 0, sizeof draft.ntpServer);
            memcpy(draft.ntpServer, value, strlen(value));
            return true;
        case ntpEnabledField: return boolean(value, draft.ntpEnabled);
        case hour24Field: return boolean(value, draft.hour24);
        case offsetField: return offset(value, draft.zone.offsetMinutes);
        case dstField:
            if (exact(value, "eu")) draft.zone.dst = DstRule::eu;
            else if (exact(value, "us")) draft.zone.dst = DstRule::us;
            else if (exact(value, "off")) draft.zone.dst = DstRule::off;
            else return false;
            return true;
        case transitionField: return assignNumber(value, 12, draft.transition);
        case brightnessField: return assignNumber(value, 10, draft.brightness.manual);
        case autoField: return boolean(value, draft.brightness.autoMode);
        case thresholdsField: return thresholds(value, draft.brightness.thresholds);
        case hysteresisField: return assignNumber(value, 1023, draft.brightness.hysteresis);
        case preventionField: return boolean(value, draft.prevention.enabled);
        case minuteField: return assignNumber(value, 1439, draft.prevention.minuteOfDay);
        case daysField: return assignNumber(value, UINT16_MAX, draft.prevention.everyDays);
        case positionField: return assignNumber(value, UINT8_MAX, draft.prevention.program.position);
        case digitField: return assignNumber(value, UINT8_MAX, draft.prevention.program.digit);
        case cycleField: return number(value, UINT32_MAX, draft.prevention.program.cycleMs);
        case durationField: return number(value, UINT32_MAX, draft.prevention.program.durationSeconds);
        default: return false;
    }
}

const char* jsonBool(bool value) {
    return value ? "true" : "false";
}
}

bool adminHeaders(const char* xIn12, const char* origin, const char* expectedHost, bool requireOrigin) {
    if (!exact(xIn12, "1")) return false;
    if (!requireOrigin) return true;
    return validHost(expectedHost) && origin && strncmp(origin, "http://", 7) == 0 &&
           exact(origin + 7, expectedHost);
}

void AdminSession::revoke() {
    pairing_ = session_ = false;
    code_ = 0;
    attempts_ = 0;
    memset(token_, 0, sizeof token_);
}

void AdminSession::tick(uint32_t now) {
    if (limited_ && uint32_t(now - limitedSince_) >= 300000) limited_ = false;
    if (pairing_ && uint32_t(now - startedPairing_) >= pairingMs) {
        pairing_ = false;
        code_ = 0;
        attempts_ = 0;
    }
    if (session_ && uint32_t(now - startedSession_) >= sessionMs) {
        session_ = false;
        memset(token_, 0, sizeof token_);
    }
}

bool AdminSession::openPairing(uint32_t now, uint16_t code) {
    revoke();
    if (code > 9999) return false;
    startedPairing_ = now;
    code_ = code;
    pairing_ = true;
    return true;
}

bool AdminSession::requestPairing(uint32_t now, uint16_t code) {
    tick(now);
    if (pairing_ || limited_ || code > 9999) return false;
    startedPairing_ = now;
    attempts_ = 0;
    code_ = code;
    pairing_ = true;
    return true;
}

bool AdminSession::pairingCode(uint32_t now, uint16_t& code) {
    tick(now);
    if (!pairing_) return false;
    code = code_;
    return true;
}

PairResult AdminSession::pair(uint32_t now, const char* code, const char* generatedToken,
                              const char* xIn12, const char* origin, const char* expectedHost) {
    tick(now);
    if (!adminHeaders(xIn12, origin, expectedHost, true)) return PairResult::badHeaders;
    if (!pairing_) return PairResult::closed;
    if (!matchesCode(code, code_)) {
        if (++attempts_ >= 3) {
            pairing_ = false;
            code_ = 0;
            limited_ = true;
            limitedSince_ = now;
            return PairResult::locked;
        }
        return PairResult::badCode;
    }
    if (!hexToken(generatedToken)) return PairResult::badToken;
    revoke();
    memcpy(token_, generatedToken, 32);
    startedSession_ = now;
    session_ = true;
    return PairResult::ok;
}

bool AdminSession::authorized(uint32_t now, const char* token, const char* xIn12,
                              const char* origin, const char* expectedHost, bool requireOrigin) {
    tick(now);
    return session_ && adminHeaders(xIn12, origin, expectedHost, requireOrigin) &&
           sameToken(token, token_);
}

SettingsFormResult decodeSettingsForm(const AdminForm& form, uint32_t expectedRevision,
                                       const Settings& current, Settings& out) {
    if (form.count() != fieldCount) return SettingsFormResult::malformed;
    Settings draft = current;  // Preserve private RTC basis and last-start marker.
    uint32_t revision = 0, seen = 0;
    for (unsigned i = 0; i < fieldCount; ++i) {
        char name[24] = {}, value[sizeof draft.ntpServer] = {};
        if (!form.read(i, name, sizeof name, value, sizeof value) ||
            !memchr(name, 0, sizeof name) || !memchr(value, 0, sizeof value))
            return SettingsFormResult::malformed;
        const unsigned field = fieldIndex(name);
        if (field == fieldCount) return SettingsFormResult::unknownField;
        if (seen & (uint32_t(1) << field)) return SettingsFormResult::duplicateField;
        seen |= uint32_t(1) << field;
        if (!applyField(field, value, draft, revision)) return SettingsFormResult::invalidValue;
    }
    if (revision != expectedRevision) return SettingsFormResult::staleRevision;
    if (!validateSettings(draft)) return SettingsFormResult::invalidValue;
    out = draft;
    return SettingsFormResult::ok;
}

bool settingsJson(const Settings& s, uint32_t revision, AdminStorage storage,
                  char* out, size_t capacity) {
    if (!out || !capacity) return false;
    out[0] = 0;
    if (!validateSettings(s)) return false;
    const char* storageText = nullptr;
    switch (storage) {
        case AdminStorage::ram: storageText = "ram"; break;
        case AdminStorage::flash: storageText = "flash"; break;
        case AdminStorage::blocked: storageText = "blocked"; break;
        default: return false;
    }
    const char* dst = s.zone.dst == DstRule::eu ? "eu" : s.zone.dst == DstRule::us ? "us" : "off";
    const auto& t = s.brightness.thresholds;
    const int written = snprintf(out, capacity,
        "{\"revision\":%lu,\"storage\":\"%s\",\"ntpServer\":\"%s\",\"ntpEnabled\":%s,"
        "\"hour24\":%s,\"offsetMinutes\":%d,\"dst\":\"%s\",\"transition\":%u,"
        "\"brightness\":%u,\"autoBrightness\":%s,\"thresholds\":\"%u,%u,%u,%u,%u,%u,%u,%u\","
        "\"hysteresis\":%u,\"prevention\":%s,\"minuteOfDay\":%u,\"everyDays\":%u,"
        "\"position\":%u,\"digit\":%u,\"cycleMs\":%lu,\"durationSeconds\":%lu}",
        static_cast<unsigned long>(revision), storageText, s.ntpServer, jsonBool(s.ntpEnabled),
        jsonBool(s.hour24), static_cast<int>(s.zone.offsetMinutes), dst, unsigned(s.transition),
        unsigned(s.brightness.manual), jsonBool(s.brightness.autoMode),
        unsigned(t[0]), unsigned(t[1]), unsigned(t[2]), unsigned(t[3]),
        unsigned(t[4]), unsigned(t[5]), unsigned(t[6]), unsigned(t[7]),
        unsigned(s.brightness.hysteresis), jsonBool(s.prevention.enabled),
        unsigned(s.prevention.minuteOfDay), unsigned(s.prevention.everyDays),
        unsigned(s.prevention.program.position), unsigned(s.prevention.program.digit),
        static_cast<unsigned long>(s.prevention.program.cycleMs),
        static_cast<unsigned long>(s.prevention.program.durationSeconds));
    if (written < 0 || static_cast<size_t>(written) >= capacity) {
        out[0] = 0;
        return false;
    }
    return true;
}
}
