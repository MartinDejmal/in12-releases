#pragma once
#include <stdint.h>

namespace in12 {
enum class OtaMode : uint8_t { off, checkOnly };
enum class OtaTransport : uint8_t { ok, networkError, tlsError };
enum class OtaCheckStatus : uint8_t {
    ready, disabled, clockInvalid, invalidLocalIdentity,
    networkError, tlsError, unauthorized, conflict, invalidRequest,
    rateLimited, serverUnavailable, httpError, malformedResponse,
    noAssignment, alreadyRunning, unavailable, incompatible, deferred,
    expired, untrustedUrl, insufficientSpace, downgrade, available
};

// Internal typed views of API v1 wire fields. All string pointers refer to decoded
// data owned by the caller and valid for the duration of evaluateOtaCheck().
struct OtaCompatibility {
    const char* product;
    const char* hardwareRevision;
    const char* chip;
    const char* otaLayout;
    const char* signingProfile;
};
struct OtaFirmware {
    uint32_t build;
    const char* version;
    const char* sha256;
};
struct OtaCheckRequest {
    OtaMode mode;
    bool clockValid;
    uint64_t nowUtc;
    const char* requestId;
    OtaFirmware running;
    OtaCompatibility compatibility;
    uint64_t otaSlotSize;
    // Local configuration only. Never infer this value from the offer.
    const char* trustedHost;
};
struct OtaManifest {
    const char* offerId;
    const char* deploymentId;
    const char* releaseId;
    OtaFirmware firmware;
    OtaCompatibility compatibility;
    uint64_t size;
    const char* url;
    uint64_t expiresUtc; // Parsed RFC 3339 to epoch seconds by the transport adapter.
};
struct OtaCheckResponse {
    OtaTransport transport;
    unsigned httpStatus;
    uint32_t retryAfterSeconds; // 0 if absent/invalid.
    bool jsonValid;
    const char* requestId;
    uint64_t serverUtc;
    const char* decision; // Exact API v1 decision string; no local status is sent to the server.
    const OtaManifest* ota; // Null corresponds to JSON null. Missing field is a decoder error.
};
struct OtaCheckResult {
    OtaCheckStatus status;
    uint32_t retryAfterSeconds;
};

OtaCheckStatus otaCheckGate(const OtaCheckRequest& request);
OtaCheckResult evaluateOtaCheck(const OtaCheckRequest& request, const OtaCheckResponse& response);
}
