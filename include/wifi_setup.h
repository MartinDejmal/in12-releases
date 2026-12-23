#pragma once
#include "admin.h"

namespace in12 {
struct WifiProfile {
    char ssid[33];
    char password[64];
    bool remember;
};

bool validWifiSsid(const char* ssid);
void clearWifiProfile(WifiProfile& profile);

enum class WifiFormResult { ok, closed, malformed, unknownField, duplicateField,
                            invalidValue, confirmationRequired };
enum class WifiSetupState { inactive, recovery, testing, succeeded, expired };
enum class WifiSetupEvent { none, expired, testTimedOut, connected, testFailed };

// State machine for a single foreground executor. All timestamps are the
// current millis() value; poll regularly, including while testing the new AP.
class WifiSetup {
public:
    static constexpr uint32_t holdMs = 3000;
    static constexpr uint32_t recoveryMs = 300000;
    static constexpr uint32_t testMs = 25000;

    // Normalized physical button inputs. Returns true once per simultaneous
    // hold and opens the recovery window. Release either button to rearm.
    bool updateButtons(uint32_t now, bool pressed1, bool pressed2);
    // One automatic window per outage, rearmed by a stable station connection.
    bool updateConnection(uint32_t now, bool connected);
    bool open(uint32_t now);
    WifiSetupEvent poll(uint32_t now);
    bool beginTest(uint32_t now);
    WifiSetupEvent testFinished(uint32_t now, bool connected);
    WifiSetupState state() const { return state_; }
    uint32_t remainingMs(uint32_t now) const;
    uint32_t testRemainingMs(uint32_t now) const;
    bool canTest(uint32_t now) const;
    void close();

private:
    WifiSetupState state_ = WifiSetupState::inactive;
    uint32_t heldSince_ = 0, openedAt_ = 0, testAt_ = 0;
    uint32_t changedAt_ = 0;
    bool observing_ = false, connected_ = false, offered_ = false;
    bool held_ = false, consumed_ = false;
};

// A valid profile is returned only during the recovery window, with time
// remaining to test the connection. Credentials are kept solely in RAM.
WifiFormResult decodeWifiSetupForm(const AdminForm& form, const WifiSetup& setup,
                                    uint32_t now, WifiProfile& out);
}
