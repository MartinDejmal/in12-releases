#include "rescue_auth.h"
#include <stddef.h>
#include <string.h>

namespace in12 {
namespace {
bool lowerHex(const char* text, size_t count) {
    if (!text) return false;
    for (size_t i = 0; i < count; ++i) {
        const char c = text[i];
        if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f')) return false;
    }
    return text[count] == 0;
}
bool equal(const char* a, const char* b, size_t count) {
    unsigned difference = 0;
    for (size_t i = 0; i < count; ++i) difference |= static_cast<unsigned>(a[i] ^ b[i]);
    return difference == 0;
}
bool elapsed(uint32_t now, uint32_t since, uint32_t duration) {
    return uint32_t(now - since) >= duration;
}
bool validClient(uint32_t ip) {
    return ip && (ip >> 28) < 14;
}
}

void RescueSession::revoke() {
    active_ = false;
    issuedAt_ = peer_ = 0;
    volatile char* bytes = token_;
    for (size_t i = 0; i < sizeof token_; ++i) bytes[i] = 0;
}

void RescueSession::tick(uint32_t now) {
    if (active_ && elapsed(now, issuedAt_, sessionMs)) revoke();
    if (locked_) {
        if (elapsed(now, lockedAt_, lockMs)) {
            locked_ = false;
            attempts_ = 0;
        }
    } else if (attempts_ && elapsed(now, attemptsAt_, attemptWindowMs)) {
        attempts_ = 0;
    }
}

bool RescueSession::active(uint32_t now) {
    tick(now);
    return active_;
}

bool RescueSession::locked(uint32_t now) {
    tick(now);
    return locked_;
}

void RescueSession::recordFailure(uint32_t now) {
    if (!attempts_) attemptsAt_ = now;
    if (++attempts_ >= maxAttempts) {
        locked_ = true;
        lockedAt_ = now;
    }
}

RescueAuthResult RescueSession::authenticate(uint32_t now, uint32_t clientIp,
                                             const char* suppliedHash, const char* expectedHash,
                                             const char* generatedToken) {
    tick(now);
    if (!validClient(clientIp)) return RescueAuthResult::badClient;
    if (locked_) return RescueAuthResult::locked;
    if (!lowerHex(expectedHash,64)) return RescueAuthResult::badKey;
    if (!lowerHex(suppliedHash,64) || !equal(suppliedHash,expectedHash,64)) {
        recordFailure(now);
        return locked_ ? RescueAuthResult::locked : RescueAuthResult::badKey;
    }
    if (active_ && peer_ != clientIp) return RescueAuthResult::occupied;
    if (!lowerHex(generatedToken,32)) return RescueAuthResult::badToken;
    revoke();
    memcpy(token_,generatedToken,32);
    peer_ = clientIp;
    issuedAt_ = now;
    active_ = true;
    attempts_ = 0;
    return RescueAuthResult::ok;
}

bool RescueSession::authorized(uint32_t now, uint32_t clientIp, const char* token) {
    tick(now);
    return active_ && peer_ == clientIp && lowerHex(token,32) && equal(token,token_,32);
}
}
