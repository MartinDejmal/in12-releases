#pragma once
#include "clock_time.h"
#include <stddef.h>

namespace in12 {
constexpr size_t ntpPacketSize = 48;
constexpr uint16_t ntpPort = 123;
constexpr uint32_t ntpResponseTimeoutMs = 3000;
constexpr uint32_t ntpSuccessIntervalMs = 21600000;

struct NtpSample {
    EpochSeconds utc;
    uint16_t millisecond;
    uint32_t roundTripMs;
};

enum class NtpResult {
    none, ok, unsolicited, wrongEndpoint, malformed, notServer, badOriginate,
    unsynchronized, kissOfDeath, denied, implausible, timeout, network
};

// Time and network policy for a nonblocking IPv4 SNTP client. All time
// arguments named now use a monotonic 32-bit millisecond counter.
// IPv4 is canonical 0xAABBCCDD for A.B.C.D, independent of host byte order.
class NtpSync {
public:
    void setEnabled(bool enabled, uint32_t now);
    void setOnline(bool online, uint32_t now);
    bool due(uint32_t now) const;
    bool pending() const { return pending_; }
    bool requestNow(uint32_t now);

    // Nonzero, freshly random transaction ID (supplied by the adapter).
    // Only call once DNS has resolved, or immediately for an IPv4 literal.
    bool begin(uint32_t now, uint32_t serverIpv4, uint64_t nonce,
               uint8_t (&request)[ntpPacketSize]);
    // Call while waiting on UDP or when periodically servicing the client.
    void poll(uint32_t now);
    // DNS, bind or send failure. Keep the RTC clock running independently.
    void networkFailure(uint32_t now);
    NtpResult receive(uint32_t now, uint32_t sourceIpv4, uint16_t sourcePort,
                      const uint8_t* bytes, size_t size, NtpSample& sample);

    NtpResult lastResult() const { return lastResult_; }
    bool hasSuccess() const { return hasSuccess_; }
    uint32_t lastSuccessMs() const { return lastSuccessMs_; }
    uint32_t nextAttemptMs() const { return nextMs_; }

private:
    bool enabled_ = false, online_ = false, pending_ = false;
    bool hasSuccess_ = false, holdoff_ = false;
    uint32_t nextMs_ = 0, sentMs_ = 0, server_ = 0, lastSuccessMs_ = 0;
    uint32_t retryMs_ = 60000;
    uint64_t nonce_ = 0;
    NtpResult lastResult_ = NtpResult::none;

    void fail(uint32_t now, NtpResult result, uint32_t holdoffMs = 0);
};
}
