#pragma once
#include <stdint.h>

namespace in12 {
enum class RescueAuthResult : uint8_t { ok, badKey, badToken, badClient, locked, occupied };

// One local rescue session. The caller hashes the raw key to lowercase SHA-256
// hex, checks the request's interface/Origin and supplies a fresh 128-bit token.
// This object never needs to hold the original rescue key.
class RescueSession {
public:
    static constexpr uint32_t sessionMs = 600000;
    static constexpr uint32_t attemptWindowMs = 60000;
    static constexpr uint32_t lockMs = 60000;
    static constexpr unsigned maxAttempts = 5;

    RescueAuthResult authenticate(uint32_t now, uint32_t clientIp,
                                  const char* suppliedHash, const char* expectedHash,
                                  const char* generatedToken);
    bool authorized(uint32_t now, uint32_t clientIp, const char* token);
    bool active(uint32_t now);
    bool locked(uint32_t now);
    void tick(uint32_t now);
    // Revoke the session, while preserving the independent guess limit.
    void revoke();
private:
    uint32_t issuedAt_ = 0, peer_ = 0, attemptsAt_ = 0, lockedAt_ = 0;
    unsigned attempts_ = 0;
    bool active_ = false, locked_ = false;
    char token_[33] = {};
    void recordFailure(uint32_t now);
};
}
