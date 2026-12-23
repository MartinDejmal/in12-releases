#include "wifi_setup.h"
#include <string.h>

namespace in12 {
namespace {
void wipe(void* data, size_t size) {
    volatile uint8_t* bytes = static_cast<volatile uint8_t*>(data);
    while (size--) *bytes++ = 0;
}

bool printable(uint32_t code) {
    if (code < 0x20 || (code >= 0x7f && code <= 0x9f) ||
        (code >= 0xd800 && code <= 0xdfff) || code > 0x10ffff ||
        (code >= 0xfdd0 && code <= 0xfdef) || (code & 0xffff) >= 0xfffe)
        return false;
    // Reject line separators and common invisible directional controls.
    if (code == 0x061c || code == 0x200b || code == 0x200e || code == 0x200f ||
        (code >= 0x2028 && code <= 0x202e) || code == 0x2060 ||
        (code >= 0x2066 && code <= 0x206f) || code == 0xfeff)
        return false;
    return true;
}

bool passwordValid(const char* password) {
    if (!password) return false;
    unsigned length = 0;
    while (*password) {
        const unsigned byte = static_cast<uint8_t>(*password++);
        if (++length > 63 || byte < 0x20 || byte > 0x7e) return false;
    }
    return length >= 8;
}

bool active(WifiSetupState state) {
    return state == WifiSetupState::recovery || state == WifiSetupState::testing ||
           state == WifiSetupState::succeeded;
}

uint32_t remaining(uint32_t now, uint32_t started, uint32_t duration) {
    const uint32_t elapsed = now - started;
    return elapsed >= duration ? 0 : duration - elapsed;
}

enum Field { ssidField, passwordField, rememberField, confirmField, countFields };
const char* const names[] = {"ssid", "password", "remember", "confirm"};

struct FormScratch {
    WifiProfile draft{};
    char value[64] = {};
    ~FormScratch() {
        clearWifiProfile(draft);
        wipe(value, sizeof value);
    }
};
}

bool validWifiSsid(const char* ssid) {
    if (!ssid || !*ssid) return false;
    const uint8_t* next = reinterpret_cast<const uint8_t*>(ssid);
    unsigned length = 0;
    while (*next) {
        const uint8_t first = *next++;
        if (++length > 32) return false;
        uint32_t code = 0, minimum = 0;
        unsigned continuation = 0;
        if (first < 0x80) {
            code = first;
        } else if (first >= 0xc2 && first <= 0xdf) {
            code = first & 0x1f;
            minimum = 0x80;
            continuation = 1;
        } else if (first >= 0xe0 && first <= 0xef) {
            code = first & 0x0f;
            minimum = 0x800;
            continuation = 2;
        } else if (first >= 0xf0 && first <= 0xf4) {
            code = first & 7;
            minimum = 0x10000;
            continuation = 3;
        } else return false;
        while (continuation--) {
            const uint8_t byte = *next;
            if ((byte & 0xc0) != 0x80 || ++length > 32) return false;
            ++next;
            code = (code << 6) | (byte & 0x3f);
        }
        if (code < minimum || !printable(code)) return false;
    }
    return true;
}

void clearWifiProfile(WifiProfile& profile) {
    wipe(&profile, sizeof profile);
}

bool WifiSetup::updateButtons(uint32_t now, bool pressed1, bool pressed2) {
    if (!pressed1 || !pressed2) {
        held_ = consumed_ = false;
        return false;
    }
    if (!held_) {
        held_ = true;
        heldSince_ = now;
        consumed_ = active(state_);
        return false;
    }
    if (consumed_ || uint32_t(now - heldSince_) < holdMs) return false;
    consumed_ = true;
    return open(now);
}

bool WifiSetup::updateConnection(uint32_t now,bool connected) {
    if (!observing_ || connected_ != connected) {
        changedAt_ = now;
        observing_ = true;
        connected_ = connected;
    }
    if (active(state_) || uint32_t(now-changedAt_) < 30000) return false;
    if (connected) offered_ = false;
    return !connected && !offered_ && open(now);
}

bool WifiSetup::open(uint32_t now) {
    if (active(state_)) return false;
    offered_ = true;
    state_ = WifiSetupState::recovery;
    openedAt_ = now;
    return true;
}

WifiSetupEvent WifiSetup::poll(uint32_t now) {
    if (!active(state_)) return WifiSetupEvent::none;
    if (!remainingMs(now)) {
        state_ = WifiSetupState::expired;
        return WifiSetupEvent::expired;
    }
    if (state_ == WifiSetupState::testing && !testRemainingMs(now)) {
        state_ = WifiSetupState::recovery;
        return WifiSetupEvent::testTimedOut;
    }
    return WifiSetupEvent::none;
}

bool WifiSetup::beginTest(uint32_t now) {
    if (!canTest(now)) return false;
    state_ = WifiSetupState::testing;
    testAt_ = now;
    return true;
}

WifiSetupEvent WifiSetup::testFinished(uint32_t now, bool connected) {
    if (state_ != WifiSetupState::testing) return WifiSetupEvent::none;
    const auto timeout = poll(now);
    if (timeout != WifiSetupEvent::none) return timeout;
    if (connected) {
        state_ = WifiSetupState::succeeded;
        return WifiSetupEvent::connected;
    }
    state_ = WifiSetupState::recovery;
    return WifiSetupEvent::testFailed;
}

uint32_t WifiSetup::remainingMs(uint32_t now) const {
    return active(state_) ? remaining(now, openedAt_, recoveryMs) : 0;
}

uint32_t WifiSetup::testRemainingMs(uint32_t now) const {
    if (state_ != WifiSetupState::testing) return 0;
    const uint32_t window = remainingMs(now);
    const uint32_t test = remaining(now, testAt_, testMs);
    return window < test ? window : test;
}

bool WifiSetup::canTest(uint32_t now) const {
    return state_ == WifiSetupState::recovery && remainingMs(now) >= testMs;
}

void WifiSetup::close() {
    state_ = WifiSetupState::inactive;
    // Closing a window while buttons are held must not re-open it.
    if (held_) consumed_ = true;
}

WifiFormResult decodeWifiSetupForm(const AdminForm& form, const WifiSetup& setup,
                                    uint32_t now, WifiProfile& out) {
    if (!setup.canTest(now)) return WifiFormResult::closed;
    if (form.count() != countFields) return WifiFormResult::malformed;
    FormScratch scratch;
    bool confirmed = false;
    unsigned seen = 0;
    for (unsigned i = 0; i < countFields; ++i) {
        char name[16] = {};
        wipe(scratch.value, sizeof scratch.value);
        if (!form.read(i, name, sizeof name, scratch.value, sizeof scratch.value) ||
            !memchr(name, 0, sizeof name) || !memchr(scratch.value, 0, sizeof scratch.value))
            return WifiFormResult::malformed;
        unsigned field = 0;
        while (field < countFields && strcmp(name, names[field])) ++field;
        if (field == countFields) return WifiFormResult::unknownField;
        if (seen & (1u << field)) return WifiFormResult::duplicateField;
        seen |= 1u << field;
        const char* value = scratch.value;
        switch (field) {
            case ssidField:
                if (!validWifiSsid(value)) return WifiFormResult::invalidValue;
                memcpy(scratch.draft.ssid, value, strlen(value) + 1);
                break;
            case passwordField:
                if (!passwordValid(value)) return WifiFormResult::invalidValue;
                memcpy(scratch.draft.password, value, strlen(value) + 1);
                break;
            case rememberField:
                if (strcmp(value, "0") && strcmp(value, "1")) return WifiFormResult::invalidValue;
                scratch.draft.remember = !strcmp(value, "1");
                break;
            case confirmField:
                confirmed = !strcmp(value, "1");
                break;
        }
    }
    if (!confirmed) return WifiFormResult::confirmationRequired;
    out = scratch.draft;
    return WifiFormResult::ok;
}
}
