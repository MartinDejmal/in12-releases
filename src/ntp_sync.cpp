#include "ntp_sync.h"
#include <string.h>

namespace in12 {
namespace {
constexpr uint32_t retryMinMs = 60000;
constexpr uint32_t retryMaxMs = 3600000;
constexpr uint32_t denyMs = 86400000;
constexpr int64_t ntpEpochDifference = 2208988800LL;
constexpr int64_t eraLength = 4294967296LL;
// The useful range is less than one NTP era. Exactly one decoding can fit.
constexpr int64_t minUnix = 1577836800LL;  // 2020-01-01
constexpr int64_t maxUnix = 4102444800LL;  // 2100-01-01 (exclusive)

bool reached(uint32_t now, uint32_t deadline) {
    return uint32_t(now - deadline) < 0x80000000u;
}

uint32_t read32(const uint8_t* bytes) {
    return (uint32_t(bytes[0]) << 24) | (uint32_t(bytes[1]) << 16) |
        (uint32_t(bytes[2]) << 8) | uint32_t(bytes[3]);
}

uint64_t read64(const uint8_t* bytes) {
    return (uint64_t(read32(bytes)) << 32) | read32(bytes + 4);
}

void write64(uint8_t* bytes, uint64_t value) {
    for (unsigned i = 0; i < 8; ++i) {
        bytes[7 - i] = static_cast<uint8_t>(value);
        value >>= 8;
    }
}

bool timestampMs(const uint8_t* bytes, int64_t& timeMs) {
    // All-zero is the protocol's unset value, including exactly the era wrap.
    if (!read64(bytes)) return false;
    int64_t seconds = int64_t(read32(bytes)) - ntpEpochDifference;
    if (seconds < minUnix) seconds += eraLength;
    if (seconds < minUnix || seconds >= maxUnix) return false;
    const uint64_t milliseconds = (uint64_t(read32(bytes + 4)) * 1000u) >> 32;
    timeMs = seconds * 1000 + static_cast<int64_t>(milliseconds);
    return true;
}

uint32_t rateHoldoff(uint8_t poll) {
    // Negative signed polling exponent appears as a byte >= 128.
    uint32_t requested = retryMaxMs;
    if (poll >= 12 && poll < 17) requested = (uint32_t(1) << poll) * 1000u;
    if (poll >= 17 && poll < 128) requested = denyMs;
    return requested > denyMs ? denyMs : requested;
}
}

void NtpSync::setEnabled(bool enabled, uint32_t now) {
    if (enabled == enabled_) return;
    enabled_ = enabled;
    pending_ = false;
    holdoff_ = false;
    retryMs_ = retryMinMs;
    nextMs_ = now;
}

void NtpSync::setOnline(bool online, uint32_t now) {
    if (online == online_) return;
    online_ = online;
    if (!online) {
        if (pending_) fail(now, NtpResult::network);
        return;
    }
    if (!holdoff_) nextMs_ = now;
}

bool NtpSync::due(uint32_t now) const {
    return enabled_ && online_ && !pending_ && reached(now, nextMs_);
}

bool NtpSync::requestNow(uint32_t now) {
    if (!enabled_ || !online_ || pending_ || (holdoff_ && !reached(now, nextMs_)))
        return false;
    nextMs_ = now;
    return true;
}

bool NtpSync::begin(uint32_t now, uint32_t serverIpv4, uint64_t nonce,
                    uint8_t (&request)[ntpPacketSize]) {
    const unsigned firstOctet = serverIpv4 >> 24;
    if (!due(now) || !nonce || nonce == nonce_ ||
        firstOctet == 0 || firstOctet >= 224) return false;
    memset(request, 0, ntpPacketSize);
    request[0] = 0x23; // LI=0, version 4, mode 3 (unicast client).
    request[2] = 6;    // Poll field 64 s, actual scheduling is local.
    request[3] = 0xec; // Precision exponent -20.
    write64(request + 40, nonce);
    server_ = serverIpv4;
    nonce_ = nonce;
    sentMs_ = now;
    pending_ = true;
    holdoff_ = false;
    return true;
}

void NtpSync::fail(uint32_t now, NtpResult result, uint32_t holdoffMs) {
    pending_ = false;
    lastResult_ = result;
    holdoff_ = holdoffMs != 0;
    nextMs_ = now + (holdoff_ ? holdoffMs : retryMs_);
    if (retryMs_ < retryMaxMs) {
        retryMs_ *= 2;
        if (retryMs_ > retryMaxMs) retryMs_ = retryMaxMs;
    }
}

void NtpSync::poll(uint32_t now) {
    if (pending_ && uint32_t(now - sentMs_) >= ntpResponseTimeoutMs)
        fail(now, NtpResult::timeout);
}

void NtpSync::networkFailure(uint32_t now) {
    if (pending_ || due(now)) fail(now, NtpResult::network);
}

NtpResult NtpSync::receive(uint32_t now, uint32_t sourceIpv4, uint16_t sourcePort,
                           const uint8_t* bytes, size_t size, NtpSample& sample) {
    if (!pending_) return NtpResult::unsolicited;
    poll(now);
    if (!pending_) return NtpResult::timeout;
    if (sourceIpv4 != server_ || sourcePort != ntpPort) return NtpResult::wrongEndpoint;
    if (!bytes || size < ntpPacketSize) return NtpResult::malformed;
    const unsigned mode = bytes[0] & 7;
    const unsigned version = (bytes[0] >> 3) & 7;
    if (mode != 4 || (version != 3 && version != 4)) return NtpResult::notServer;
    if (read64(bytes + 24) != nonce_) return NtpResult::badOriginate;

    if (!bytes[1]) {
        const bool denied = memcmp(bytes + 12, "DENY", 4) == 0 ||
            memcmp(bytes + 12, "RSTR", 4) == 0;
        const NtpResult result = denied ? NtpResult::denied : NtpResult::kissOfDeath;
        const bool rate = memcmp(bytes + 12, "RATE", 4) == 0;
        fail(now, result, denied ? denyMs : (rate ? rateHoldoff(bytes[2]) : retryMaxMs));
        return result;
    }
    if ((bytes[0] >> 6) == 3 || bytes[1] >= 16) {
        fail(now, NtpResult::unsynchronized);
        return NtpResult::unsynchronized;
    }

    int64_t receivedAt, transmittedAt;
    const uint32_t elapsed = now - sentMs_;
    // Root dispersion is unsigned 16.16 seconds. Reject servers reporting
    // extreme uncertainty. Four milliseconds allow packet timestamp rounding.
    if (!timestampMs(bytes + 32, receivedAt) || !timestampMs(bytes + 40, transmittedAt) ||
        transmittedAt < receivedAt || transmittedAt - receivedAt > elapsed + 4 ||
        read32(bytes + 8) > (16u << 16)) {
        fail(now, NtpResult::implausible);
        return NtpResult::implausible;
    }
    const int64_t networkMs = elapsed - (transmittedAt - receivedAt);
    const int64_t estimateMs = transmittedAt + (networkMs > 0 ? networkMs / 2 : 0);
    if (estimateMs / 1000 >= maxUnix) {
        fail(now, NtpResult::implausible);
        return NtpResult::implausible;
    }
    sample = {estimateMs / 1000, static_cast<uint16_t>(estimateMs % 1000), elapsed};
    pending_ = false;
    retryMs_ = retryMinMs;
    nextMs_ = now + ntpSuccessIntervalMs;
    hasSuccess_ = true;
    lastSuccessMs_ = now;
    lastResult_ = NtpResult::ok;
    return NtpResult::ok;
}
}
