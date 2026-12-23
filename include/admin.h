#pragma once
#include "settings.h"
#include <string.h>

namespace in12 {
// ESP8266 String::clear() can leave the preceding request's bytes in c_str().
// Never read or authorize those bytes when a collected header is absent.
template<class StringType>
inline const char* requestHeader(const StringType& header) {
    if (!header.length()) return "";
    const char* value=header.c_str();
    return value && strlen(value)==header.length() ? value : nullptr;
}
// For changing requests the Origin must match the explicitly permitted host.
// The transport must not enable CORS or derive expectedHost from Origin.
bool adminHeaders(const char* xIn12, const char* origin, const char* expectedHost,
                  bool requireOrigin);

enum class PairResult { ok, badHeaders, closed, badCode, badToken, locked };
class AdminSession {
public:
    static constexpr uint32_t pairingMs = 60000;
    static constexpr uint32_t sessionMs = 900000;

    // Call exclusively from a physical button action. Code is 0000..9999.
    // A new pairing invalidates any previous code and session.
    bool openPairing(uint32_t now, uint16_t code);
    // A web request must not evict an administrator or reset the guesses.
    bool requestPairing(uint32_t now, uint16_t code);
    // For the local digitron display. Do not expose this through HTTP.
    bool pairingCode(uint32_t now, uint16_t& code);
    PairResult pair(uint32_t now, const char* code, const char* generatedToken,
                    const char* xIn12, const char* origin, const char* expectedHost);
    bool authorized(uint32_t now, const char* token, const char* xIn12,
                    const char* origin, const char* expectedHost, bool requireOrigin);
    void tick(uint32_t now);
    void revoke();

private:
    uint32_t startedPairing_ = 0, startedSession_ = 0;
    uint32_t limitedSince_ = 0;
    bool limited_ = false;
    uint16_t code_ = 0;
    uint8_t attempts_ = 0;
    bool pairing_ = false, session_ = false;
    char token_[33] = {};
};

// A form reader with explicit bounds. read() returns false if either name
// or value cannot be represented completely (embedded NUL, truncation, etc.).
class AdminForm {
public:
    virtual ~AdminForm() {}
    virtual size_t count() const = 0;
    virtual bool read(size_t index, char* name, size_t nameCap,
                      char* value, size_t valueCap) const = 0;
};
enum class SettingsFormResult { ok, malformed, unknownField, duplicateField,
                                invalidValue, staleRevision };
SettingsFormResult decodeSettingsForm(const AdminForm& form, uint32_t expectedRevision,
                                       const Settings& current, Settings& out);

enum class AdminStorage { ram, flash, blocked };
// No RTC basis, last-start marker, authentication token or network credentials.
bool settingsJson(const Settings& settings, uint32_t revision, AdminStorage storage,
                  char* out, size_t capacity);
}
